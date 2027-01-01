#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""MobileNetV3-Small 1.0, TorchVision ImageNet-1K V1, opset 17.

This adapter owns preprocessing and the classifier head. The shared compiler
owns convolution, residuals, channel gates, layouts, SPU maps and lifetimes.
Comparisons must use the unmodified ONNX file, including the original Gemms.
"""
import argparse
import hashlib
import struct
from pathlib import Path
import tempfile

import numpy as np
import onnx
from onnx import helper, numpy_helper
from PIL import Image
from cnn_format import EXTENDED, write_graph, read_graph, zuf
from onnx_graph import lower, compile_model
from assets import ROOT, calibration_images, fetch
from quant import fit_table

REVISION = '9bf58cd4e8303aaf25c5e90e882d752d1cb83293'
URL = ('https://huggingface.co/onnxmodelzoo/mobilenet_v3_small_Opset17/resolve/'
       + REVISION + '/mobilenet_v3_small_Opset17.onnx')
SHA256 = '9152343d120cf7b03b6b775a5fccd53813cc21891e376060a8edd2dfc0c35193'
FILE = 'mobilenet_v3_small.onnx'
NAME, COMPONENT = 'MobileNetV3', 'classification'
MEAN = np.array([.485, .456, .406], np.float32)
STD = np.array([.229, .224, .225], np.float32)
SIDE = 224


def crop(image):
    """Use the training recipe on the host. Stretching to a square changes
    the winning class on both bundled camera frames. The live 640x480 graph
    uses the equivalent field of view (center 420 pixels) before resampling.
    """
    w, h = image.size
    size = (256*w//min(w,h), 256*h//min(w,h))
    im = image.convert('RGB').resize(size, Image.Resampling.BILINEAR)
    x, y = (round((n-SIDE)/2) for n in size)
    return im.crop((x, y, x+SIDE, y+SIDE))


def preprocess(image):
    a = (np.asarray(crop(image), np.float32)/255. - MEAN)/STD
    return a.transpose(2, 0, 1)[None]


def input_maps():
    # Normalized RGB spans [-2.118, 2.640]. One affine range lets all
    # three channels share a dot product and one exact real-zero pad code.
    # Folding the means into a constant first-layer bias instead makes
    # border pixels wrong where the 3x3 window contains fewer RGB samples.
    zero, scale = -14, 4.8/255.
    u = np.arange(4096).reshape(128,32).clip(0,255)
    tables = [fit_table((u/255.-m)/s, scale, zero)[1:] for m,s in zip(MEAN,STD)]
    return preprocess, zero, scale, np.concatenate([[3], *tables]).astype('<i2')


def network(path):
    raw = Path(path).read_bytes()
    if hashlib.sha256(raw).hexdigest() != SHA256:
        raise ValueError('Expected the pinned MobileNetV3-Small opset 17 export')
    model = onnx.load_from_string(raw)
    g = model.graph
    # Only Flatten after a 1x1 pool preserves the channel order. Map the
    # two transB=1 affine projections to 1x1 Conv so all calibration taps
    # stay NCHW. No physical transpose, flatten or copy runs on the board.
    flat, fc, act, last = g.node[-4:]
    if [n.op_type for n in (flat,fc,act,last)] != ['Flatten','Gemm','HardSwish','Gemm']:
        raise ValueError('Unexpected classification head')
    params = {v.name:v for v in g.initializer}
    for node, src in ((fc,flat.input[0]), (last,act.output[0])):
        a = {v.name:helper.get_attribute_value(v) for v in node.attribute}
        if (a.get('transB') != 1 or a.get('transA',0) or
                a.get('alpha',1) != 1 or a.get('beta',1) != 1):
            raise ValueError('Unsupported Gemm')
        w = params[node.input[1]]
        w.dims.extend([1,1])
        node.CopyFrom(helper.make_node('Conv',[src,*node.input[1:]],list(node.output)))
    # The largest stem response reaches 94.5, while
    # five channels stay below 1 on calibration frames. Put channels of
    # similar range together for four SPU maps. Permute all 16 channels
    # and follow every edge through the first block. Depthwise and the
    # gate preserve order. Both mixing layers consume it.
    #   Group        0       1       2       3
    #   Minimum   -0.141  -0.375  -0.301  -0.375
    #   Maximum    0.409   4.972   7.038  94.524
    # A single step of about 0.37 collapses several nearly constant
    # channels whose next DW filter magnifies an error by up to 24.57.
    # This order belongs to the pinned export, never to MCORE code.
    order = [7,6,12,13,14,3,15,9,10,2,4,0,8,5,1,11]
    for i, axis in ((0,0), (2,0), (5,1), (7,0), (10,1)):
        n = g.node[i]
        for key in n.input[1:2 if axis else 3]:
            value = params[key]
            value.CopyFrom(numpy_helper.from_array(
                np.take(numpy_helper.to_array(value),order,axis=axis),key))
    del g.node[-4]
    del g.value_info[:]
    g.output[0].CopyFrom(helper.make_tensor_value_info(
        last.output[0], onnx.TensorProto.FLOAT, [1,1000,1,1]))
    onnx.checker.check_model(model)
    return model


def build(out_dir):
    images = sorted(calibration_images().glob('*.jpg'))
    model = network(fetch(FILE, URL, SHA256))
    graph = model.graph
    plan = list(lower(graph))
    # Measured extrema of the permuted stem in the first 64 sorted
    # COCO128 crops. The negative trough needs 64 codes in group 0.
    # Round the four positive maxima outwards, retaining 191 codes for
    # each. Clipping the top 0.1% improved top-five overlap but reduced
    # first-choice agreement. Keep the full range for this checkpoint.
    # Recalibrate these constants and the permutation together if the
    # weights or preprocessing change. No model-specific scales in RTL.
    ranges = np.array([.43,5.,7.2,95.])
    args = compile_model(model, SIDE, images[:64], plan, [graph.output[0].name],
                         rgb=input_maps(), stem_scales=(-64, ranges/191.))
    # The older TFLite model has a background class at 0. ImageNet-1K
    # starts at tench and ends at toilet tissue. Keep labels with weights.
    labels = (ROOT/'SW/fs/labels_mobilenet_quant_v1_224.txt').read_text().splitlines()
    if len(labels) != 1001 or labels[:2] != ['background','tench']:
        raise ValueError('Unexpected legacy label order')
    labels = labels[1:]
    labels[134], labels[639] = 'crane bird', 'maillot tank suit'
    out_dir.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=out_dir) as tmp:
        path = Path(tmp)/'MOBILENETV3.ZUF'
        write_graph(path, NAME, COMPONENT, *args, schema=EXTENDED, labels=labels,
                    metadata={'mobilenet.variant':'small-1.0'})
        # Validate the serialized file before the panel can publish it.
        # The first DW filter consumes four independently scaled channel
        # groups. A single stem map would still have the right output shape.
        data, entries = zuf.read(path, NAME, COMPONENT)
        side, heads, tensors, ops, params = read_graph(data, entries)
        if (side != SIDE or len(ops) != 79 or heads != [len(ops)] or
                tensors[-1][:2] != (1, 1000) or
                struct.unpack_from('<H', params, ops[0][13])[0] != 4):
            raise ValueError('Invalid MobileNetV3-Small graph or stem maps')
        names = bytes(entries['classification.labels'].payload(data)).split(b'\0')
        if len(names) != 1001 or names[-1] or names[:-1] != [s.encode() for s in labels]:
            raise ValueError('Invalid ImageNet label order or terminator')
        path.replace(out_dir/path.name)
        print('Generated', out_dir/path.name, f'({len(data)} bytes, {len(labels)} classes)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out-dir', type=Path, default=ROOT/'SW/models/mobilenetv3/generated')
    build(parser.parse_args().out_dir)
