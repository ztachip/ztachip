# YOLOv10n model preparation

Run commands from the repository root. Use a fresh output path for each size.
The [application guide](../README.md#rebuild-the-packed-model) provides the
pinned ONNX download, calibration image example and build instructions.
The [shared ZUF tools](../../../../tools/zuf/README.md) define the container.

## Choose a starting point

| Input | Procedure |
| --- | --- |
| A named `Y10N.ZUF` | Inspect the model, then serve it to either application. |
| The released v3 `Y10N.ZTA` | `python3 SW/apps/yolo/models/yolo_format.py Y10N.ZTA Y10N.ZUF` |
| A released v1 or v2 `.ZTA` | Run the [older image procedure](#older-images). |
| The pinned YOLOv10n ONNX file | Calibrate and export as described below. |

## Convert and validate

Use Python 3.12 in a virtual environment. The example expects `y10n.onnx` and
a directory of representative images. The converter sorts the input paths,
takes the first 64 PNG, JPEG or BMP images, resizes them to the exported side
and runs ONNX Runtime on the host. Preserve the exact list to reproduce a calibration.

```sh
D=SW/apps/yolo/models
python3 -m pip install -r "$D/requirements.txt"
mkdir -p models/320
python3 "$D/convert.py" y10n.onnx calibration --size 320 --count 64 -o models/320/Y10N.ZUF
python3 tools/zuf/zuf.py models/320/Y10N.ZUF --expect YOLOv10 detection --list
python3 "$D/check_quant.py" models/320/Y10N.ZUF
```

Choose 256, 320 or 640. Each file describes one fixed square image size.
For the FPGA demo, replace `SW/fs/Y10N.ZUF` and rebuild the application.
The application reads the side before building its resize node.

| Tool | Purpose and limits |
| --- | --- |
| `convert.py` | Check the ONNX digest, select the one-to-one heads, fuse the graph, calibrate activations and plan reusable live ranges. The compiler is tied to this export. |
| `quant.py` | Quantize an output channel at a time. Fold the activation zero point into the bias, interleave the selected filters, then fit 128 SPU segments. The affine filter reader also accepts per-channel TFLite scales. |
| `yolo_format.py` | Own graph schema 3 and adapt v3 files. It delegates the container to `tools/zuf/zuf.py`. |
| `check_quant.py` | Exhaust the 4,096 signed SPU input codes for each SiLU table. Optional TFLite arguments check affine filter metadata. |
| `compare.py` | Compare PC detections with floating-point ONNX for the same images using class and IoU. Reserve images outside calibration. This tests agreement with ONNX. It does not measure COCO mAP. |
| `fixtures.py` | Generate C++ fixtures with an independent OIHW oracle for standalone tests. Use a temporary output file when reviewing a new conversion. |
| `pc.cpp` | Entry point for the CMake `yolo_check` executable. It runs the C++ resize and inference graph. |
| `repack.py` and `check_pairs.py` | Repack an older released image and invert the channel pairing to check the original bytes. |

```sh
cmake -S SW/sim_pc -B build/yolo-pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/yolo-pc --target yolo_check -j4
build/yolo-pc/yolo_check models/320/Y10N.ZUF SW/sim_pc/camera.bmp
python3 "$D/compare.py" y10n.onnx models/320/Y10N.ZUF build/yolo-pc/yolo_check calibration --skip 64
python3 "$D/fixtures.py" y10n.onnx models/320/Y10N.ZUF build/yolo-pc/fixtures.h
```

For the comparison, supply more than 64 images or use a separate evaluation
directory and set `--skip 0`. Re-run the standalone tests after updating fixtures.

## Graph schema 3

| Key | Type and meaning |
| --- | --- |
| `model.name`, `model.component` | Required strings `YOLOv10` and `detection` |
| `yolo.variant`, `yolo.schema` | String `n` and U32 value 3 |
| `yolo.input_size` | U32 side of the square planar RGB UINT8 input |
| `yolo.heads` | Six U32 tensor indices for alternating box and class heads at strides 8, 16 and 32 |
| `graph.workspace` | Number of activation bytes needed for the lifetime plan |
| `graph.tensors` | 132 little-endian 20-byte descriptors. Each holds side, channels, arena offset, signed zero point and FP32 scale. |
| `graph.operations` | 131 little-endian 56-byte descriptors. Each holds kind, result, four inputs, filter side, stride, depthwise flag, argument and four parameter offsets. Unused inputs are `0xffffffff`. |
| `graph.parameters` | Byte array on a 4 KiB boundary. Convolution offsets are relative to this array. The order of the offset fields is weight, scale, bias, SPU. |

Allocate the activation arena separately. The first parameter starts at offset
2048 within the aligned byte array. The old v3 origin was at file offset 8192.
Rebasing by whole pages preserves the transfer alignment of the packed model.
Dense filter bytes are ordered by output group, tap, input pair, output lane
and byte. Keep the packing predicates in [quant.py](quant.py) and
[the kernel header](../kernels/yolo.h) synchronized. A layout change needs
a new schema and a negative test against the older reader.

## Older images

Use the following only for the published v1 and v2 images. NumPy is required.
The intermediate v3 file lets the pairing check reconstruct the original
image including padding before replacing its directory.

```sh
D=SW/apps/yolo/models
python3 "$D/repack.py" original.ZTA packed-v3.ZTA
python3 "$D/check_pairs.py" original.ZTA packed-v3.ZTA
python3 "$D/yolo_format.py" packed-v3.ZTA Y10N.ZUF
python3 "$D/check_quant.py" Y10N.ZUF
```

Keep the [model license and attribution](../NOTICE.md) with distributed files.
