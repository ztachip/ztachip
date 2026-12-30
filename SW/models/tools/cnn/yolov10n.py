# SPDX-License-Identifier: Apache-2.0
"""Pinned YOLOv10n ONNX adapter. No graph parsing runs on the target."""
import hashlib
import numpy as np
import onnx
from onnx import numpy_helper as nh
from onnx_graph import compile_model, lower

ATTENTION, VALUE = 7, 8
REVISION = "57657320425ee34056408a57ad9d29c4d4815bd8"
URL = f"https://huggingface.co/onnx-community/yolov10n/resolve/{REVISION}/onnx/model.onnx"
# This is a compiler for this export, not an arbitrary ONNX interpreter.
# Pin the graph so the fused attention block and head indices cannot drift.
SHA256 = "a77dd863933f184a19e84361c64b788228a7c7dacc2c78939239a96ad3efca3b"
HEADS = (214, 227, 235, 248, 256, 269)    # boxes then classes, stride 8/16/32


def network(path, size, *, full=False):
    """Check the pinned graph before pruning it and replacing fixed spatial shapes.

    Use the six one-to-one heads directly. Pruning the training and postprocessing
    branches removes work that the on-board top-four decoder would discard."""
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != SHA256:
        raise ValueError("Expected the pinned onnx-community/yolov10n export (see README)")
    model = onnx.load_from_string(raw)
    g = model.graph
    # Keep the box and class logits separate for each scale. Decode DFL and
    # select the highest scores on the CPU, without a second NMS pass.
    # Verification retains the export's own box decoder and TopK.
    # At its native 640 resolution the reference runs completely unmodified.
    if full and size == 640:
        return model
    if not full:
        del g.node[271:]
        del g.output[:]
    del g.value_info[:]
    for axis in (2, 3):
        g.input[0].type.tensor_type.shape.dim[axis].dim_value = size
    grid = size // 32
    shapes = {g.node[106].input[1]: [1, 2, -1, grid*grid],
              g.node[114].input[1]: [1, -1, grid, grid]}
    if full:
        # The export stores precomputed centers for 640 pixels. Rebuild
        # only constants that depend on H and W. Its DFL, score, and TopK
        # subgraphs remain independent of the C++ implementation.
        centers, strides = [], []
        for stride in (8, 16, 32):
            n = size // stride
            yy, xx = np.indices((n, n), dtype=np.float32)
            centers.append(np.stack((xx, yy)).reshape(2, -1) + .5)
            strides.append(np.full(n*n, stride, np.float32))
        points = sum(len(s) for s in strides)
        shapes[g.node[276].input[1]] = [1, 4, 16, points]
        shapes[g.node[280].input[1]] = [1, 4, points]
        shapes[g.node[282].input[0]] = np.concatenate(centers, axis=1)[None]
        shapes[g.node[285].input[1]] = np.concatenate(strides)[None]
    used = {x for n in g.node for x in n.input}
    for t in list(g.initializer):
        if t.name in shapes:
            t.CopyFrom(nh.from_array(np.asarray(shapes[t.name], dtype=nh.to_array(t).dtype), t.name))
        elif t.name not in used:
            g.initializer.remove(t)
    return model


def plan(graph):
    """Yield (kind, output, inputs, node index, stride-independent argument)."""
    # Common ONNX operators are independent of node numbering. Only the
    # PSA region and terminal concatenations depend on this export digest.
    yield from lower(graph, 0, 106)
    for op, index in ((ATTENTION, 114), (VALUE, 115)):
        yield op, graph.node[index].output[0], [graph.node[106].input[0]], index, 0
    # Keep logits separate so the board can scan classes without box reads.
    for start, stop in ((116, 228), (229, 249), (250, 270)):
        yield from lower(graph, start, stop)


def compile_onnx(path, size, images):
    """Select only the six one-to-one heads for the ztachip decoder."""
    model = network(path, size)
    heads = [model.graph.node[i].output[0] for i in HEADS]
    return compile_model(model, size, images, list(plan(model.graph)), heads)
