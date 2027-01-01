# SPDX-License-Identifier: Apache-2.0
"""End-to-end tests for the shared executor. Run with make check-yolo-onnx."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import numpy as np
from onnx import helper, numpy_helper, TensorProto
from PIL import Image
from cnn_format import TENSOR, OP, read_graph, write_graph, zuf
from onnx_graph import compile_model, lower
from rtl_profile import replay_clock
from yolo_format import read as read_yolo
from yolov10n import network

ROOT = Path(__file__).resolve().parents[4]
PC = ROOT / 'build/yolo-pc'


class CnnTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # One stride-2 filter bank followed by a residual sum. The input
        # name, output count, identity and number of layers all differ from
        # YOLO. Compare the result to an independent oracle in cnn_check.
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        cls.path = folder/'PROBE.ZUF'
        weights = np.zeros((16, 3, 3, 3), np.float32)
        weights[:, 0, 1, 1] = 1
        w = numpy_helper.from_array(weights, 'w')
        b = numpy_helper.from_array(np.zeros(16, np.float32), 'b')
        conv = helper.make_node('Conv', ['rgb', 'w', 'b'], ['a'], group=1,
                                pads=[1]*4, strides=[2]*2, dilations=[1]*2)
        add = helper.make_node('Add', ['a', 'a'], ['out'])
        x = helper.make_tensor_value_info('rgb', TensorProto.FLOAT, [1, 3, 32, 32])
        y = helper.make_tensor_value_info('out', TensorProto.FLOAT, [1, 16, 16, 16])
        model = helper.make_model(helper.make_graph([conv, add], 'probe', [x], [y], [w, b]),
                                  opset_imports=[helper.make_opsetid('', 17)])
        frame = np.zeros((32, 32, 3), np.uint8)
        frame[16:, :, 0] = 255
        image = folder/'probe.png'
        Image.fromarray(frame).save(image)
        plan = list(lower(model.graph))
        graph = compile_model(model, 32, [image], plan, ['out'])
        write_graph(cls.path, 'Probe', 'features', *graph)
        cls.data, cls.keys = zuf.read(cls.path, 'Probe', 'features')

    def test_replay_clock(self):
        # The AXI rate can be overridden independently of the timer.
        banner = 'AXI 128-bit 125 MHz\n'
        log = 'RTL clock 100000000 Hz\n' + banner
        self.assertEqual(replay_clock(log), 100000000)
        self.assertEqual(replay_clock(banner, 62500000), 62500000)
        for text, hz in [(banner, None), (log, 125000000), (banner, 0)]:
            with self.assertRaises(ValueError):
                replay_clock(text, hz)

    def test_independent_graph(self):
        side, outputs, tensors, ops, _ = read_graph(self.data, self.keys)
        self.assertEqual((side, outputs, len(tensors), len(ops)), (32, [2], 3, 2))
        subprocess.run([PC/'cnn_check', self.path], check=True)

    def test_pc_override(self):
        # A valid PC file wins over a broken shared file. A broken PC file
        # must fail locally. Removing it allows the shared layout again.
        with tempfile.TemporaryDirectory() as tmp:
            shared = Path(tmp)/'BENCH.ZUF'
            pc = Path(tmp)/'BENCH_PC.ZUF'
            shared.write_bytes(b'invalid')
            pc.write_bytes(self.data)
            subprocess.run([PC/'cnn_check', shared], check=True)
            shared.write_bytes(self.data)
            pc.write_bytes(b'invalid')
            self.assertEqual(subprocess.run([PC/'cnn_check', shared], capture_output=True).returncode, 2)
            pc.unlink()
            subprocess.run([PC/'cnn_check', shared], check=True)

    def test_bad_inputs(self):
        # Change one field at a time. Exit 2 means failure during Create,
        # before either the accelerator or the reference can see the graph.
        for key, offset, value in [
                ('cnn.schema', 0, 999), ('cnn.outputs', 0, 3),
                ('graph.operations', 0, 7), ('graph.operations', 40, 0xfffffe00),
                ('graph.operations', OP.size+8, 2),
                ('graph.tensors', TENSOR.size+8, 0)]:
            with self.subTest(key=key, offset=offset):
                raw = bytearray(self.data)
                struct.pack_into('<I', raw, self.keys[key].offset + offset, value)
                wrong = self.path.with_name('WRONG.ZUF')
                wrong.write_bytes(raw)
                result = subprocess.run([PC/'cnn_check', wrong], capture_output=True)
                self.assertEqual(result.returncode, 2, result.stdout)
        with self.assertRaises(ValueError):
            read_yolo(self.path)
        with self.assertRaises(ValueError):
            network(self.path, 320)

        result = subprocess.run([PC/'yolo_check', self.path, ROOT/'SW/sim_pc/camera.bmp'],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 1)
        self.assertIn('Cannot load YOLOv10/detection', result.stdout)

    def test_unsupported_operator(self):
        node = helper.make_node('Relu', ['rgb'], ['out'])
        with self.assertRaisesRegex(ValueError, 'Unsupported ONNX Relu'):
            list(lower(helper.make_graph([node], 'unsupported', [], [])))

    def test_missing_detector(self):
        # Selecting an empty model directory must produce a load error even
        # if another directory on this machine contains a valid detector.
        with tempfile.TemporaryDirectory() as tmp:
            missing = Path(tmp)/'YOLOV10.ZUF'
            result = subprocess.run([PC/'yolo_check', missing, ROOT/'SW/sim_pc/camera.bmp'],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 1)
            self.assertIn('Cannot load YOLOv10/detection', result.stdout)

    def test_camera(self):
        size = int(os.environ.get('CNN_TEST_SIZE', 320))
        model = Path(os.environ.get('CNN_TEST_MODEL', ROOT/'SW/models/yolov10/generated/YOLOV10.ZUF'))
        self.assertEqual(read_yolo(model)[0], size)
        for image, count in [('camera.bmp', 1), ('camera2.bmp', 2)]:
            with self.subTest(model=model, image=image):
                result = subprocess.check_output(
                    [PC/'yolo_check', model, ROOT/'SW/sim_pc'/image], text=True)
                self.assertIn(f'YOLOv10n {size} ', result)
                self.assertIn('15 cat ', result)
                if size == 320:
                    self.assertIn(f'{count} detections', result)
                    self.assertEqual(result.count('15 cat '), count)


if __name__ == '__main__':
    unittest.main()
