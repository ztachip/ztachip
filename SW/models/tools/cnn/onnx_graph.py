# SPDX-License-Identifier: Apache-2.0
"""Calibrate a lowered ONNX graph, pack kernels and compute tensor lifetimes.

The adapter supplies a topological op list and the names of all outputs that
must survive to decoding. Each op is (kind, result, inputs, node index, arg).
For Conv, the index identifies the original ONNX weights even if the result
names a fused activation. Only signed NHWC activations enter the ZUF.
"""
import numpy as np
import onnx
from onnx import numpy_helper as nh
import onnxruntime as ort
from PIL import Image
from quant import pack, RELU, HARD_SWISH, HARD_SIGMOID
from cnn_format import AVERAGE, GATE
from cnn_format import CONV, SLICE, CONCAT, ADD, POOL, UP, PARAM_START, align, workspace


def lower(graph, start=0, stop=None):
    """Lower a consecutive ONNX region. A model adapter may replace whole
    regions with specialized operators, e.g. the two YOLO attention outputs.
    Refuse unsupported attributes rather than approximating ONNX semantics.
    """
    nodes = graph.node
    stop = len(nodes) if stop is None else stop
    constants = {t.name: t for t in graph.initializer}
    # Only fuse an activation when the raw linear result is private.
    uses = {}
    for node in nodes:
        for key in node.input:
            uses[key] = uses.get(key, 0) + 1
    for value in graph.output:
        uses[value.name] = uses.get(value.name, 0) + 1
    activations = {'Relu': RELU, 'HardSwish': HARD_SWISH, 'HardSigmoid': HARD_SIGMOID}
    i = start
    while i < stop:
        n = nodes[i]
        attrs = {a.name: onnx.helper.get_attribute_value(a) for a in n.attribute}
        error = f'Unsupported ONNX {n.op_type} at node {i} ({n.name})'
        if n.domain not in ('', 'ai.onnx'):
            raise ValueError(error)
        if n.op_type == 'Conv':
            # Fuse only x * sigmoid(x). Any other sigmoid is unsupported.
            silu = i+2 < stop and nodes[i+1].op_type == 'Sigmoid'
            end = i + (2 if silu else 0)
            if silu:
                sig, mul = nodes[i+1], nodes[i+2]
                if (sig.domain not in ('', 'ai.onnx') or mul.domain not in ('', 'ai.onnx') or
                        sig.input[0] != n.output[0] or mul.op_type != 'Mul' or
                        uses[n.output[0]] != 2 or uses[sig.output[0]] != 1 or
                        set(mul.input) != {n.output[0], sig.output[0]}):
                    raise ValueError(f'Invalid SiLU at node {i}')
            act = int(silu)
            if i+1 < stop and nodes[i+1].op_type in activations:
                f = nodes[i+1]
                if (f.domain not in ('', 'ai.onnx') or list(f.input) != [n.output[0]] or
                        uses[n.output[0]] != 1):
                    raise ValueError(f'Activation is not a private Conv output at {i}')
                act = activations[f.op_type]
                if act == HARD_SIGMOID:
                    # ONNX defaults to 0.2. The fused SPU table uses 1/6.
                    p = {a.name: a.f for a in f.attribute}
                    if not (abs(p.get('alpha', .2)-1/6) < 1e-7 and p.get('beta', .5) == .5):
                        raise ValueError(f'Unsupported HardSigmoid at {i+1}')
                end += 1
            yield CONV, nodes[end].output[0], [n.input[0]], i, act
            i = end
        elif n.op_type == 'GlobalAveragePool':
            yield AVERAGE, n.output[0], [n.input[0]], i, 0
        elif n.op_type == 'Mul':
            # Resolve operand order after shape inference. Only a single
            # per-channel vector broadcast over a square map is legal.
            yield GATE, n.output[0], list(n.input), i, 0
        elif n.op_type == 'Split':
            if len(n.output) != 2 or attrs.get('axis', 0) != 1:
                raise ValueError(error)
            for part, out in enumerate(n.output):
                yield SLICE, out, [n.input[0]], i, part
        elif n.op_type == 'Concat' and attrs.get('axis') == 1 and 2 <= len(n.input) <= 4:
            yield CONCAT, n.output[0], list(n.input), i, 0
        elif n.op_type == 'Add':
            yield ADD, n.output[0], list(n.input), i, 0
        elif n.op_type == 'MaxPool':
            if (attrs.get('kernel_shape') != [5,5] or attrs.get('pads') != [2]*4 or
                    attrs.get('strides', [1,1]) != [1,1] or
                    attrs.get('dilations', [1,1]) != [1,1] or len(n.output) != 1):
                raise ValueError(error)
            yield POOL, n.output[0], [n.input[0]], i, 0
        elif n.op_type == 'Resize':
            if (len(n.input) < 3 or n.input[2] not in constants or
                    attrs.get('mode', b'nearest') != b'nearest' or
                    attrs.get('coordinate_transformation_mode') != b'asymmetric' or
                    attrs.get('nearest_mode') != b'floor' or
                    nh.to_array(constants[n.input[2]]).tolist() != [1,1,2,2]):
                raise ValueError(error)
            yield UP, n.output[0], [n.input[0]], i, 0
        else:
            raise ValueError(error)
        i += 1


def resize_rgb(image, size):
    """Match the reference calibration on older and newer Pillow wheels.

    A bilinear pass rounds back to bytes before the other axis runs. Pillow
    versions choose a different first axis for some portrait frames. Make
    the order explicit for both calibration and FP32 comparison, matching
    the Pillow 13 build used for reference calibration. Reduce the height first
    when that removes more than twice as many pixels as reducing the width.
    """
    rgb = image.convert('RGB')
    dx, dy = rgb.width - size, rgb.height - size
    if dx and dy:
        intermediate = (rgb.width, size) if dy > max(0, 2*dx) else (size, rgb.height)
        rgb = rgb.resize(intermediate, Image.Resampling.BILINEAR)
    return rgb.resize((size, size), Image.Resampling.BILINEAR)


def calibrate(model, names, images, size, preprocess=None):
    """Collect min/max on fused outputs so every stored tensor has one INT8 scale.

    Include real zero in each range. The padding code must describe real zero
    even for activations that never go negative in the calibration set."""
    if len(model.graph.input)!=1 or not images:
        raise ValueError('Expected a single RGB input and at least one calibration image')
    image = model.graph.input[0]
    tensor = image.type.tensor_type
    if (tensor.elem_type != onnx.TensorProto.FLOAT or
            [d.dim_value for d in tensor.shape.dim] != [1, 3, size, size]):
        raise ValueError('Expected one fixed FP32 NCHW RGB image of the selected size')
    input_name = image.name
    del model.graph.output[:]
    for name in names:
        model.graph.output.append(onnx.helper.make_tensor_value_info(
            name, onnx.TensorProto.FLOAT, [1, None, None, None]))
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    session = ort.InferenceSession(model.SerializeToString(), options,
                                   providers=['CPUExecutionProvider'])
    ranges = {}
    for path in images:
        with Image.open(path) as img:
            if preprocess is None:
                rgb = resize_rgb(img, size)
                x = np.asarray(rgb, np.float32).transpose(2, 0, 1)[None] / 255.
            else:
                x = preprocess(img)
        for key, a in zip(names, session.run(None, {input_name: x})):
            low, high = ranges.get(key, (0., 0.))
            ranges[key] = min(low, float(a.min())), max(high, float(a.max()))
    meta = {input_name: [size, 3, 0, -128, 1/255.]}
    for o in session.get_outputs():
        batch, c, h, w = o.shape
        if not (batch == 1 and isinstance(h, int) and h == w and 0 < h <= size and
                isinstance(c, int) and 0 < c <= 1024):
            raise ValueError(f'Expected fixed square NCHW activation {o.name}')
        low, high = ranges[o.name]
        scale = max((high - low) / 255., 1.e-8)
        meta[o.name] = [h, c, 0, round(-low / scale)-128, scale]
    return meta


def compile_model(model, size, images, instructions, outputs, *, rgb=None, stem_scales=None):
    """Freeze all packing, offsets, activation tables and tensor lifetimes offline.

    Return arguments for the CNN graph writer. A change to the field order must
    be coordinated with the C++ schema and the reference checker."""
    g = model.graph
    names = [op[1] for op in instructions]
    params = {v.name: nh.to_array(v) for v in g.initializer}
    if len(set(names)) != len(names):
        raise ValueError('Each lowered operation must produce a unique tensor')
    extended = rgb is not None
    meta = calibrate(model, names, images, size, rgb[0] if extended else None)
    if extended:
        # The channel maps produce signed codes in a common real range.
        # Spatial padding must use its zero point, even at the RGB border.
        meta[g.input[0].name][3:] = rgb[1:3]
        for kind, out, inputs, index, arg in instructions:
            if kind == CONV and arg == HARD_SIGMOID:
                # HardSigmoid represents the full closed interval [0,1].
                # Rounding near 1 must preserve an exact identity gate.
                meta[out][3:] = [-128, 1/255.]
    if stem_scales is not None:
        # A common zero code keeps DW padding exact. Scale differences
        # disappear into the next per-channel multiplier without a DDR pass.
        # The scalar descriptor describes the largest group.
        stem = names[0]
        if (not extended or len(instructions)<2 or stem in outputs or
                instructions[0][0]!=CONV or instructions[1][0]!=CONV or
                meta[stem][:2] != [size//2,16] or
                instructions[1][2]!=[stem] or sum(stem in x[2] for x in instructions)!=1):
            raise ValueError('Expected a private 16-channel stem')
        zero, group_scales = stem_scales
        group_scales = np.asarray(group_scales, dtype=np.float64)
        if (not -128 <= zero <= 127 or group_scales.shape != (4,) or
                not np.isfinite(group_scales).all() or not (group_scales > 0).all()):
            raise ValueError('Expected four finite positive stem scales and one INT8 zero')
        meta[stem][3:] = [zero, float(group_scales.max())]
    ts = list(meta.values())
    ids = {key: i for i, key in enumerate(meta)}
    heads = [ids[name] for name in outputs]
    payload = bytearray(PARAM_START)

    if extended:
        maps = rgb[3].tobytes()
        if len(maps) != 1538:
            raise ValueError('Expected three input streams')
        payload[:len(maps)] = maps

    def store(data, boundary):
        """Align the parameter relative to its page-aligned record before appending."""
        pos = align(len(payload), boundary)
        payload.extend(bytes(pos-len(payload)))
        payload.extend(data.tobytes())
        return pos

    ops = []
    for kind, out, inputs, index, arg in instructions:
        n = g.node[index]
        if not 1 <= len(inputs) <= 4 or any(ids.get(x, len(ops)+1) > len(ops) for x in inputs):
            raise ValueError(f'Invalid fan-in or unordered graph at {out}')
        src = [ids[x] for x in inputs]
        h, c = meta[out][:2]
        shapes = [meta[x][:2] for x in inputs]
        if kind == GATE and shapes == [[1,c],[h,c]]:
            shapes.reverse()
            src.reverse()
        if ((kind == AVERAGE and (not extended or h != 1 or c%8 or shapes[0][1] != c)) or
                (kind == GATE and (not extended or c%8 or shapes != [[h,c],[1,c]])) or
                (kind == SLICE and (c%8 or shapes != [[h, 2*c]])) or
                (kind == ADD and (h*h*c%8 or shapes != [[h,c], [h,c]])) or
                (kind == POOL and (c != 128 or shapes != [[h,c]])) or
                (kind == CONCAT and (any(a != h or b%8 for a, b in shapes) or
                                     sum(b for _, b in shapes) != c)) or
                (kind == UP and (h%2 or c%8 or shapes != [[h//2,c]]))):
            raise ValueError(f'Unsupported activation shapes at {out}')
        # opcode, destination, inputs[4], kernel, stride, depthwise, argument, four offsets
        op = [kind, ids[out], *src, *([0xffffffff]*(4-len(src))), 0, 0, 0, arg, 0, 0, 0, 0]
        if kind == CONV:
            if len(n.input) not in (2,3) or any(x not in params for x in n.input[1:]):
                raise ValueError(f'Expected constant convolution parameters at {out}')
            w = params[n.input[1]]
            b = params[n.input[2]] if len(n.input)==3 else np.zeros(w.shape[0], np.float32)
            a = {v.name: onnx.helper.get_attribute_value(v) for v in n.attribute}
            k, st, groups = w.shape[2], a.get('strides', [1,1])[0], a.get('group', 1)
            _, ci, _, zx, sx = meta[inputs[0]]
            _, co, _, zy, sy = meta[out]
            if not ((groups == 1 or groups == ci == co) and
                    a.get('pads', [0]*4) == [k//2]*4 and a.get('strides', [1,1]) == [st]*2 and
                    h*st == shapes[0][0] and st in (1,2) and
                    ((groups == 1 and (k == 3 or (k == 1 and st == 1 and ci%(8 if extended else 16) == 0))) or
                     (groups > 1 and (k in (3,5) or (k == 7 and st == 1)))) and
                    a.get('dilations', [1,1]) == [1,1] and w.shape == (co, ci//groups, k, k)):
                raise ValueError(f'Unsupported Conv geometry at {out}')
            op[6:9] = [k, st, int(groups > 1)]
            values = pack(w, b, sx, zx, sy, zy, groups > 1, arg, stride=st,
                          extended=extended, vector=extended and k == 1 and h == 1)
            if stem_scales is not None and not ops:
                # A four-stream bundle still fits wholly in a 4 KiB page.
                # Each quarter of the output uses its own FPU input step.
                bundle = [np.array([4], dtype='<i2')]
                for j, step in enumerate(group_scales):
                    block = slice(j*4,j*4+4)
                    part = pack(w, b, sx, zx, step, zy, False, arg, stride=st)
                    values[1][block] = part[1][block]
                    values[2][block] = part[2][block]
                    bundle.append(part[3][1:])
                values = (*values[:3],np.concatenate(bundle),values[4])
            if stem_scales is not None and inputs == [stem]:
                if groups != ci or ci != co:
                    raise ValueError('Grouped activation must feed depthwise')
                # Fold the real input scale into the per-channel filter
                # scale before subtracting the quantized zero-point bias.
                sw = np.maximum(np.abs(w).max(axis=(1,2,3)),1.e-12)/127.
                sw = sw*np.repeat(group_scales,4)/sx
                values = pack(values[4], b, sx, zx, sy, zy, True, arg, sw=sw, stride=st)
            # Keep the 514-byte stream table together. A core group
            # loads up to 128 bytes of scale or bias on Gen1.
            op[13] = store(values[3], 4096 if values[3][0]>1 else 1024)
            op[11] = store(values[1], 128)
            op[12] = store(values[2], 128)
            op[10] = store(values[0], 512)
        ops.append(op)
    arena = workspace(ts, ops, heads)
    print(f'{sum(x[0]==CONV for x in ops)} convolutions, {len(ops)} ops, '
          f'{len(payload)} parameter bytes, {arena} activation bytes')
    return size, arena, heads, ts, ops, payload
