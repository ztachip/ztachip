#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare a loaded ZUF with the unmodified FP32 classifier on identical RGB bytes."""
import argparse
from pathlib import Path
import shutil
import struct
import os
import subprocess
import tempfile

import numpy as np
import onnxruntime as ort
from PIL import Image

from assets import ROOT, calibration_images, fetch
from cnn_format import CONV, GATE, OP, TENSOR, read_graph, zuf
from mobilenetv3 import COMPONENT, FILE, MEAN, NAME, STD, URL, SHA256, crop, network
from quant import HARD_SIGMOID


def check_file(path, checker, bmp):
    """Check interpolated codes and the fail-closed path before inference."""
    data, entries = zuf.read(path, NAME, COMPONENT)
    _, heads, tensors, ops, payload = read_graph(data, entries)
    if heads != [len(ops)] or tensors[-1][:2] != (1, 1000):
        raise ValueError('Invalid classifier head')

    def remap(offset, count):
        x = np.arange(4096)
        lut = np.frombuffer(payload, '<i2', 256*count, offset+2).reshape(count,128,2)
        values = lut[:, x//32, 1] + ((lut[:, x//32, 0]*(x%32)+16) >> 5)
        if values.min() < -128 or values.max() > 127:
            raise ValueError('SPU low byte would wrap')
        return values

    # Exercise every reachable RGB byte, all segments of every convolution
    # and the exact half-open gate at x=0. A missing sigmoid offset can
    # leave an entire block closed for every input.
    rgb = remap(0,3)[:,:256]
    _, _, _, zero, scale = tensors[0]
    expected = np.rint(((np.arange(256)/255.-MEAN[:,None])/STD[:,None])/scale)+zero
    if np.abs(rgb-expected.clip(-128,127)).max()>1:
        raise ValueError('Unexpected RGB normalization error')
    maps = 0
    for op in ops:
        if op[0] != CONV:
            continue
        count, = struct.unpack_from('<H',payload,op[13])
        table = remap(op[13],count)
        maps += count
        if op[9]==HARD_SIGMOID and (abs(table[0,0])>1 or table[0,2047]!=127 or table[0,2048]!=-128):
            raise ValueError('Unexpected HardSigmoid endpoint or midpoint')
    print(f'Checked 3 RGB maps and {maps} convolution maps')

    # Exit 2 means Create failed before inference. Keep the model ID in
    # the temporary directory independent of the installed good file.
    gate = next(i for i,o in enumerate(ops) if o[0]==GATE)
    with tempfile.TemporaryDirectory() as tmp:
        bad = Path(tmp)/'BAD.ZUF'
        for key, offset, fmt, value in [
                ('cnn.schema',0,'I',1), ('graph.parameters',0,'H',1),
                ('graph.parameters',ops[0][13],'H',5),
                ('graph.operations',OP.size+32,'I',0),
                ('graph.operations',gate*OP.size+12,'I',ops[gate][2]),
                ('graph.tensors',TENSOR.size+8,'I',0),
                ('classification.labels',0,'B',0),
                ('classification.labels',entries['classification.labels'].count-1,'B',65)]:
            raw = bytearray(data)
            struct.pack_into('<'+fmt,raw,entries[key].offset+offset,value)
            bad.write_bytes(raw)
            result = subprocess.run([checker,bad,bmp],capture_output=True)
            if result.returncode!=2:
                raise ValueError(f'Loader accepted malformed {key} at {offset}')


def compare(model, checker, replay=None):
    # Check the pinned file before running it. Use original Gemm weights
    # and the original channel order to catch mistakes in either rewrite.
    onnx = fetch(FILE, URL, SHA256)
    opt = ort.SessionOptions()
    opt.intra_op_num_threads = 2
    ref = ort.InferenceSession(str(onnx), opt, providers=['CPUExecutionProvider'])
    lowered = ort.InferenceSession(network(onnx).SerializeToString(), opt,
                                   providers=['CPUExecutionProvider'])
    paths = sorted(calibration_images().glob('*.jpg'))[64:]
    paths.extend([ROOT/'SW/sim_pc/camera.bmp', ROOT/'SW/sim_pc/camera2.bmp'])
    with tempfile.TemporaryDirectory() as tmp:
        frames, expected = [], []
        for i,path in enumerate(paths):
            with Image.open(path) as im:
                rgb = crop(im)
            frame = Path(tmp)/f'{i}.bmp'
            rgb.save(frame)
            frames.append(frame)
            if i==64 and replay is not None:
                # Use exactly the same 224x224 pixels on both machines.
                # The target needs planar RGB, not the BMP header or BGR.
                replay.mkdir(parents=True,exist_ok=True)
                np.asarray(rgb).transpose(2,0,1).copy().tofile(replay/'camera.rgb')
                shutil.copyfile(model,replay/'model.zuf')
                with Image.open(path) as original:
                    if original.size != (640,480):
                        raise ValueError('Expected the bundled 640x480 camera frame')
                    np.asarray(original.convert('RGB')).tofile(replay/'frame.rgb')
                # Two independent inputs. Run the actual CPU color and
                # resize kernels for the full camera frame. Reusing the
                # PIL reference would confound filter and CNN errors.
                for source, flag, dest in [(frame,'--logits','logits.bin'),
                        (replay/'frame.rgb','--camera-logits','frame.bin')]:
                    args = [checker,model.resolve(),source,flag,replay/dest]
                    if flag == '--camera-logits':
                        args.append(replay/'resized.rgb')
                    snapshots = 'frame-tensors.bin' if flag == '--camera-logits' else 'tensors.bin'
                    subprocess.run(args,check=True,env=dict(os.environ,
                        CNN_TENSORS=str((replay/snapshots).resolve())))
                    if flag == '--camera-logits' and args[-1].stat().st_size != 3*224*224:
                        raise ValueError('Invalid planar camera reference')
                    if (replay/dest).stat().st_size!=1000:
                        raise ValueError('Invalid replay reference')
            x = (np.asarray(rgb, np.float32)/255.-MEAN)/STD
            feed = {'x':x.transpose(2,0,1)[None]}
            logits = ref.run(None, feed)[0][0]
            if i==0:
                check_file(model, checker, frame)
            # Changes in FP reduction order are expected. A wrong channel
            # permutation or transposed Gemm will exceed this by orders of magnitude.
            np.testing.assert_allclose(lowered.run(None, feed)[0].reshape(-1), logits,
                                       rtol=1.e-4, atol=1.e-4)
            expected.append(np.argsort(-logits, kind='stable')[:5])
        result = subprocess.check_output([checker, model.resolve(), *frames], text=True)
        rows = [line.split(maxsplit=4) for line in result.splitlines() if line.startswith('TOP ')]
        if len(rows)!=5*len(paths):
            raise ValueError('Incomplete classifier output')
        same, included, overlap = 0, 0, 0
        for i,want in enumerate(expected):
            top = rows[5*i:5*i+5]
            got = [int(r[2]) for r in top]
            prob = [float(r[3]) for r in top]
            if (len(set(got))!=5 or min(got)<0 or max(got)>=1000 or prob!=sorted(prob, reverse=True)
                    or not 0 < sum(prob) <= 1.0001):
                raise ValueError(f'Invalid top five for {paths[i]}')
            if i>=64:
                print(paths[i].name, 'FP32', want[0], 'INT8', top[0][2:])
                if not {281,282,285}.issubset(got):
                    raise ValueError('Expected cat classes among the camera predictions')
                continue
            same += int(want[0]==got[0])
            included += int(want[0] in got)
            overlap += len(set(want).intersection(got))
        print(f'64 held-out images: top-1 agreement {same}/64, FP32 winner in INT8 '
              f'top five {included}/64, shared top-five entries {overlap}/320')
        # Smoke thresholds on this fixed split, not ImageNet accuracy.
        if same<40 or included<54:
            raise ValueError('Classifier agreement regression')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('model',type=Path)
    parser.add_argument('checker',type=Path)
    parser.add_argument('--replay', type=Path, help='Create inputs for the Gen1 RTL test')
    args=parser.parse_args()
    compare(args.model,args.checker,args.replay)
