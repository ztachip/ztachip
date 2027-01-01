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


# Conv arg 0/1 are already in shipped files. New forms are offline only:
# the board and the PC both interpolate the resulting 12-bit -> INT8 map.
LINEAR, SILU, RELU, HARD_SWISH, HARD_SIGMOID = range(5)


def spu_table(step, sy, zero, activation):
    """Fit base and slope to all 32 *integer* codes of each SPU segment.

    Model the RTL, including rounding of negative slopes. Constrain the
    result to INT8 before it leaves PCORE. The hardware takes the low byte.
    """
    lo = np.arange(128) * 32
    lo = np.where(lo >= 2048, lo - 4096, lo)[:, None]
    r = np.arange(32)
    x = (lo + r) * step
    if activation == SILU:
        y = x / (1.0 + np.exp(-np.clip(x, -100, 100)))
    elif activation == RELU:
        y = np.maximum(x, 0.)
    elif activation in (HARD_SWISH, HARD_SIGMOID):
        y = np.clip(x/6 + .5, 0., 1.)
        if activation == HARD_SWISH:
            y *= x
    elif activation == LINEAR:
        y = x
    else:
        raise ValueError('Unknown fused activation')
    return fit_table(y, sy, zero)


def fit_table(y, sy, zero):
    # Fit all 4096 codes, including the discontinuity between 2047 and
    # -2048. No saturation follows REMAP, so a one-code overflow wraps.
    r = np.arange(32)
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
            # HardSigmoid(0) is 1/2. Forcing this segment to real zero
            # closes a half-open gate. The same rule covers RGB offsets.
            use[0] &= base[0] == target[0, 0]
            pairs[use, 0], pairs[use, 1] = slope[use], base[use]
            best[use] = score[use]
    if best.max() >= 1 << 30:
        raise ValueError("SPU cannot represent output")
    return np.r_[np.int16(1), pairs.ravel()].astype('<i2')


def pointwise_packed(ci, stride):
    """Keep the Python filter predicate identical to the MCORE dispatcher."""
    # Match cnnUsePointwise. The short 16-channel fallback stays plain.
    return stride == 1 and (ci in (48, 80) or (ci >= 32 and ci % 32 == 0))


def dense_pairs(raw, ci, stride, extended=False):
    """[group, tap, input, lane] -> [group, tap, pair, lane, low/high]."""
    groups, taps, pitch, lanes = raw.shape
    if lanes != 8 or pitch != ((ci+15) & ~15) or groups < 1:
        raise ValueError('invalid dense filter layout')
    if taps == 9:
        if (groups != 2 and groups % 4) or (ci % 16 and (ci != 3 or stride != 2)):
            raise ValueError('unsupported dense 3x3 shape')
    elif taps != 1 or not (extended or pointwise_packed(ci, stride)):
        raise ValueError('unsupported packed pointwise filter')
    return raw.reshape(groups, taps, pitch//2, 2, 8).swapaxes(-1, -2).copy()


def pack(w, bias, sx, zx, sy, zy, dw, activation, sw=None, *, stride=1, extended=False, vector=False):
    """OIHW -> target direct-read layout, coefficients and SPU bundle.

    A prequantized weight array can supply per-channel filter scales as sw.
    Bias is in real units. Fold -zx * sum(Wq) before shipping the model.
    """
    co, ci, k, kw = w.shape
    if co % 8 or k != kw or k not in (1, 3, 5, 7) or (dw and ci != 1):
        raise ValueError("unsupported filter shape")
    if sw is None:
        sw = np.maximum(np.max(np.abs(w), axis=(1, 2, 3)), 1.e-12) / 127
        w = np.rint(w / sw[:, None, None, None]).clip(-127, 127).astype(np.int8)
    elif w.dtype != np.int8:
        raise ValueError("prequantized filter must be int8")
    # Positive SiLU is almost linear at the clipping point. Cover the
    # negative branch at least to -8 to avoid clamping it near the minimum.
    limit = max(128+zy, 127-zy)*sy
    if activation == SILU:
        limit = max(8., (127 - zy)*sy + .05)
    elif activation == HARD_SWISH:
        # Below -3 the true output returns to zero. Clamping the SPU
        # argument at e.g. -1.5 instead would keep a negative constant.
        limit = max(3., limit)
    elif activation == HARD_SIGMOID:
        limit = 3.
    step = limit / 2047.
    mult = affine_channels(sx, sw, step, co)
    bias = (bias.astype(np.float64)/step - zx*w.sum(axis=(1, 2, 3))*mult).astype('<f4')
    table = spu_table(step, sy, zy, activation)
    pitch = 1 if dw else (ci + 15) & ~15
    padded = np.zeros((co, pitch, k, k), np.int8)
    padded[:, :ci] = w
    packed = padded.reshape(co//8, 8, pitch, k*k).transpose(0, 3, 2, 1).copy()
    if not dw and (k == 3 or (k == 1 and (extended or pointwise_packed(ci, stride)))):
        packed = dense_pairs(packed, ci, stride, extended)
        if vector:
            # With only one pixel, parallelize outputs across threads.
            # A 16-input strip for ALL outputs is contiguous in DDR.
            # One record is 8 pairs x 8 output lanes x 2 bytes = 128 B.
            packed = packed.reshape(co//8, pitch//16, 8, 8, 2).swapaxes(0, 1).copy()
    return packed, mult, bias, table, w
