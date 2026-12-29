# SPDX-License-Identifier: Apache-2.0
# Adapted for offline use from kevinli-hw/ZTA-Q, feature/ZTA-Q, commit
# 0cf63d54c34a187728077b0f5ee357fd329b6eda, SW/apps/nn/{tf,tf_util}.cpp.
# Copyright [2014] [Ztachip Technologies Inc]. See NOTICE.md.
"""Per-tensor activation and per-output-channel filter quantization."""
import numpy as np


def affine_channels(sx, sw, sy, channels):
    """ZTA-Q PopulateConvolutionQuantizationParams, up to the FP multiplier.

    The FPU consumes the actual multiplier. Do not reduce it to Q15, cap
    multipliers at one, or emit QUANT_MUL and SHRA_V for Gen1.
    """
    sw = np.asarray(sw, np.float64).reshape(-1)
    if sw.size not in (1, channels) or min(sx, sy) <= 0:
        raise ValueError("incompatible activation/filter scales")
    m = np.broadcast_to(float(sx) * sw / float(sy), (channels,)).astype('<f4')
    if not np.isfinite(m).all() or (m <= 0).any():
        raise ValueError("invalid per-channel multiplier")
    return m


def tflite_filter(tensor, depthwise=False):
    """Read affine INT8 filter metadata from a TFLite FlatBuffer Tensor.

    Conv2D uses OHWI, depth multiplier 1 depthwise uses 1HWO. Unlike
    reading only scale[0], preserve every quantization channel.
    """
    q = tensor.Quantization()
    axis = 3 if depthwise else 0
    if tensor.Type() != 9 or tensor.ShapeLength() != 4 or not q or not q.ScaleLength():
        raise ValueError("expected affine INT8 filter")
    c = tensor.Shape(axis)
    sc = np.array([q.Scale(i) for i in range(q.ScaleLength())], dtype=np.float32)
    if (sc.size not in (1, c) or (sc.size > 1 and q.QuantizedDimension() != axis)
            or q.ZeroPointLength() not in (0, 1, sc.size)
            or any(q.ZeroPoint(i) for i in range(q.ZeroPointLength()))
            or not np.isfinite(sc).all() or (sc <= 0).any()):
        raise ValueError("expected symmetric per-tensor or per-output-channel filter")
    return sc


def spu_table(step, sy, zero, silu):
    """Fit base and slope to all 32 *integer* codes of each SPU segment.

    Model the RTL, including rounding of negative slopes. Constrain the
    result to INT8 before it leaves PCORE. The hardware takes the low byte.
    """
    lo = np.arange(128) * 32
    lo = np.where(lo >= 2048, lo - 4096, lo)[:, None]
    r = np.arange(32)
    x = (lo + r) * step
    y = x / (1.0 + np.exp(-np.clip(x, -100, 100))) if silu else x
    target = np.clip(np.floor(y / sy + .5) + zero, -128, 127).astype(int)
    a, b = target[:, 0], target[:, -1]
    delta = np.rint((b - a) * 32 / 31).astype(int)
    best = np.full(128, 1 << 30)
    pairs = np.zeros((128, 2), '<i2')
    for offset in (0, -1, 1):
        for ds in (0, -1, 1, -2, 2, -3, 3):
            base, slope = a + offset, delta + ds
            actual = base[:, None] + ((slope[:, None]*r + 16) >> 5)
            error = np.abs(target - actual)
            score = 10000 * error.max(axis=1) + error.sum(axis=1)
            use = ((actual.min(axis=1) >= -128) & (actual.max(axis=1) <= 127)
                   & (score < best))
            use[0] &= base[0] == zero
            pairs[use, 0], pairs[use, 1] = slope[use], base[use]
            best[use] = score[use]
    if best.max() >= 1 << 30:
        raise ValueError("SPU cannot represent output")
    return np.r_[np.int16(1), pairs.ravel()].astype('<i2')


def pointwise_packed(ci, stride):
    """Keep the Python filter predicate identical to the MCORE dispatcher."""
    # Match yoloUsePointwise. The short 16-channel fallback stays plain.
    return stride == 1 and (ci in (48, 80) or (ci >= 32 and ci % 32 == 0))


def dense_pairs(raw, ci, stride):
    """[group, tap, input, lane] -> [group, tap, pair, lane, low/high]."""
    groups, taps, pitch, lanes = raw.shape
    if lanes != 8 or pitch != ((ci+15) & ~15) or groups < 1:
        raise ValueError('invalid dense filter layout')
    if taps == 9:
        if (groups != 2 and groups % 4) or (ci % 16 and (ci != 3 or stride != 2)):
            raise ValueError('unsupported dense 3x3 shape')
    elif taps != 1 or not pointwise_packed(ci, stride):
        raise ValueError('unsupported packed pointwise filter')
    return raw.reshape(groups, taps, pitch//2, 2, 8).swapaxes(-1, -2).copy()


def pack(w, bias, sx, zx, sy, zy, dw, silu, sw=None, *, stride=1):
    """OIHW -> target direct-read layout, coefficients and SPU bundle.

    A prequantized weight array can supply its TFLite filter scales as sw.
    Bias is in real units. Fold -zx * sum(Wq) before shipping the model.
    """
    co, ci, k, kw = w.shape
    if co % 8 or k != kw or k not in (1, 3, 7) or (dw and ci != 1):
        raise ValueError("unsupported filter shape")
    if sw is None:
        sw = np.maximum(np.max(np.abs(w), axis=(1, 2, 3)), 1.e-12) / 127
        w = np.rint(w / sw[:, None, None, None]).clip(-127, 127).astype(np.int8)
    elif w.dtype != np.int8:
        raise ValueError("prequantized filter must be int8")
    # Positive SiLU is almost linear at the clipping point. Cover the
    # negative branch at least to -8 to avoid clamping it near the minimum.
    limit = max(8., (127 - zy) * sy + .05) if silu else max(128+zy, 127-zy)*sy
    step = limit / 2047.
    mult = affine_channels(sx, sw, step, co)
    bias = (bias.astype(np.float64)/step - zx*w.sum(axis=(1, 2, 3))*mult).astype('<f4')
    table = spu_table(step, sy, zy, silu)
    pitch = 1 if dw else (ci + 15) & ~15
    padded = np.zeros((co, pitch, k, k), np.int8)
    padded[:, :ci] = w
    packed = padded.reshape(co//8, 8, pitch, k*k).transpose(0, 3, 2, 1).copy()
    if not dw and (k == 3 or (k == 1 and pointwise_packed(ci, stride))):
        packed = dense_pairs(packed, ci, stride)
    return packed, mult, bias, table, w
