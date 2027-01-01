# ONNX to CNN ZUF

The [installer](../../../../install-toolchain.sh) prepares the converter. Both CNNs use the same host environment, model manager and graph loader.
Each has one ZUF for the PC and the FPGA. The classifier demo uses C++.
YOLOv10n also has a MicroPython binding.

## Build and compare MobileNetV3-Small

```sh
make -C SW/models MODEL=mobilenetv3
make -C SW/models/mobilenetv3 check
```

See [the classifier walkthrough](../../mobilenetv3/README.md) for the
pinned ONNX input, cache, TFTP, camera and RTL commands. The
[converter](mobilenetv3.py) uses the actual ONNX graph and constants.
[The comparison](check_classification.py) executes the original two Gemm
operators as a reference before comparing the quantized classifier.

## Build and compare YOLOv10n

From the repository root, enter the [YOLOv10 directory](../../yolov10/Makefile)
and build the detector.

```sh
cd SW/models/yolov10
make
```

| Command in this directory | Result |
| --- | --- |
| `make` | Write one 320 × 320 `generated/YOLOV10.ZUF` for both targets |
| `make SIZE=256 OUT_DIR=generated/256` | Keep a second, smaller detector |
| `make SIZE=640` | Replace the default detector with a 640 × 640 one |
| `make check` | Build, test the shared loader and compare PC inference to FP32 ONNX Runtime |

The default output is `SW/models/yolov10/generated/YOLOV10.ZUF`. The board and
the PC read the same bytes. `TARGET=pc-sim`, `TARGET=fpga` and `TARGET=both`
all write that file. `OUT_DIR` names the final directory. From the repository
root you can also use `make MODEL=yolov10`, `make yolo-onnx` or
`make check-yolo-onnx`.

Use `PYTHON=python3.10` to select another interpreter. The converter downloads the pinned
[YOLOv10n ONNX export](https://huggingface.co/onnx-community/yolov10n/tree/57657320425ee34056408a57ad9d29c4d4815bd8)
and [COCO128](https://github.com/ultralytics/assets/releases/download/v0.0.0/coco128.zip).
[assets.py](assets.py) checks both SHA-256 digests on each use. To work
offline after installing dependencies, put the verified files in
`build/onnx/y10n.onnx` and `build/onnx/coco128.zip`. The generated ZUF
is replaced only after conversion and SPU checks succeed.

PC-sim finds the generated detector automatically. For a custom folder,
set `ZTA_MODELS` to its absolute path. From the detector directory, return
to the repository root before running the camera example.

```sh
cd ../../..
ZTA_YOLO_FIRST=1 make run TARGET=pc-sim MODE=bare-metal
```

To copy the detector to your TFTP folder, run the following command from the repository root. Use the directory served at `10.10.10.10`.

```sh
make -C SW/models tftp MODEL=yolov10 TFTP_DIR="/path/to/tftp"
```

The first 64 sorted frames calibrate activations. [compare.py](compare.py)
runs the remaining 64 with identical RGB pixels through the C++ graph and
the ONNX model's own DFL decoder and TopK. At 640 the export is unmodified.
At 256 and 320 the input dimensions, attention reshapes, anchor grid and
stride constants follow the selected side. Keep up to four detections over
25% confidence. Match once per class and box at IoU ≥ 0.5. On the reference
320 run there were 149 FP32 and 133 INT8 detections, with 127 matches and
mean matched IoU 0.9824. This measures agreement. COCO mAP would require
ground-truth annotations.

## Use local calibration images

The low-level converter accepts the same pinned ONNX file. Supply your own
JPEG, PNG or BMP images. Keep the selected files and their order to reproduce
the calibration. Choose a fresh output path.

```sh
P=build/cnn-py$(python3 -c 'import sys; print("%d.%d" % sys.version_info[:2])')/bin/python
mkdir -p SW/models/yolov10/generated/local
OUT=SW/models/yolov10/generated/local/YOLOV10.ZUF
"$P" SW/models/tools/cnn/convert.py y10n.onnx calibration --size 320 --count 64 -o "$OUT"
"$P" SW/models/tools/cnn/check_quant.py "$OUT"
python3 tools/zuf/zuf.py "$OUT" --expect YOLOv10 detection --list
```

## Shared graph and model adapters

[yolov10n.py](yolov10n.py) checks the export digest before applying
index-specific fusions. [mobilenetv3.py](mobilenetv3.py) checks its own
digest before changing the channel order. Use a separate adapter per export.

For another model, use `lower()` from [onnx_graph.py](onnx_graph.py) on
each supported ONNX region. A host adapter can replace a region with a
specialized operation. Pass the combined list in execution order and the
names of all live outputs to `compile_model()`. The default input is a square RGB NCHW
image divided by 255. A schema 2 adapter supplies its own preprocessing
function, input quantizer and three SPU maps through `rgb`. Calibrate
and compare using exactly the same crop, color order and normalization. It measures activation ranges after fusion and calls
[quant.py](quant.py) for per-channel signed weight packing, bias correction
and SPU tables. [cnn_format.py](cnn_format.py) plans the activation arena
and writes [ZUF records](../../../../tools/zuf/README.md). Bind the same identity
in a [GraphNodeCNN](../../../apps/cnn/cnn.h) subclass. A small, independent
Conv and Add example is in [test_cnn.py](test_cnn.py).

The runtime currently supports signed NHWC tensors, dense 1×1 and 3×3,
depthwise 3×3, 5×5 and 7×7, global average, channel multiplication,
equal channel splits, concatenation of up to four
inputs, residual addition, 5×5 max pooling with 128 channels and 2× nearest
upsampling. Only supported strides and tile layouts can be issued. Check
[the kernel predicates](../../../apps/cnn/kernels/cnn.h) and
[loader validation](../../../apps/cnn/cnn.cpp) before adding another shape.
The YOLO adapter owns its QKV attention, value extraction and six-head
decode. Keep the CPU oracle and accelerator checks together when adding an
operator.

## Shared CNN records

| Key | Type and meaning |
| --- | --- |
| `model.name`, `model.component` | Required identity strings, e.g. `YOLOv10` and `detection` |
| `cnn.schema` | U32 value 1 for YOLOv10n or 2 for MobileNetV3-Small |
| `cnn.input_size` | Square planar RGB UINT8 input side, a multiple of 16 up to 640 |
| `cnn.outputs` | U32 indices kept live through decoding. YOLO has alternating box and class heads at strides 8, 16 and 32 |
| `yolo.variant` | The YOLO adapter requires the string `n` |
| `graph.workspace` | U32 activation arena length in bytes |
| `graph.tensors` | Input followed by one 20-byte descriptor per operation. Each holds side, channels, byte offset, signed zero point and FP32 scale |
| `graph.operations` | Up to 188 little-endian 56-byte descriptors. Each holds kind, result, four inputs, filter side, stride, depthwise flag, argument and four parameter offsets. Unused inputs are `0xffffffff` |
| `graph.parameters` | Read-only byte array aligned to 4096 bytes. Conv offsets for weight, scale, bias and SPU are relative to this record |

A 4096-byte page holds the pack and clip tables plus 188 coefficient slots.
The number of operations comes from the table length. YOLOv10n uses 131.
The loader checks the lifetime plan before scheduling DMA. No part of the
packed weight array is copied or reordered during inference.

### Schema 2 channel operations and packing

The ZUF container stays at version 1. Both graph versions have the same
descriptor sizes. The classifier requires `model.name=MobileNetV3`,
`model.component=classification`, `mobilenet.variant=small-1.0`, one
output and a `classification.labels` byte array with exactly 1,000 nonempty
NUL-terminated names in logit order. The first name is tench at index 0.
The reference ZUF is 2,729,985 bytes. Its 80 tensors use 352,256 bytes of
mutable activation storage. The 2,709,504 parameter bytes stay in the file.

| Record or field | Schema 2 interpretation |
| --- | --- |
| Parameter prefix | A little-endian INT16 count of 3 followed by 3 × 256 INT16 SPU words for R, G, B in the existing 2,048-byte reserve |
| Conv argument | 0 linear, 1 SiLU, 2 ReLU, 3 HardSwish, 4 HardSigmoid |
| Conv SPU offset | One 514-byte map or a page-aligned 2,050-byte bundle with four maps for a private 16-channel RGB stem feeding depthwise |
| Spatial pointwise | Pack adjacent inputs in pairs and round weight pitch up to 16 channels. Only the filter has physical padding. |
| One-pixel pointwise | Move the input strip outside the output group, giving `[ceil(Ci/16)][Co/8][8 pairs][8 lanes][2 bytes]` |
| 9 Average | H × W × C to 1 × 1 × C. Divide by the actual pixel count. |
| 10 Gate | H × W × C times 1 × 1 × C. Gate codes −128 through 127 represent [0, 1] in steps of 1/255. |

Operation numbers 7 and 8 remain private to YOLO. The classifier uses 54
convolutions (including 20 one-pixel projections), ten averages, nine gates
and six additions. Schema 1 keeps the existing pointwise layout and
RGB-128 input. Regenerating the 320 detector should give identical bytes.

## Older images

The old named `YOLOV10.ZUF` loads directly. To migrate a released packed v3
image, use only the standard library.

```sh
python3 SW/models/tools/cnn/yolo_format.py Y10N.ZTA YOLOV10.ZUF
```

For released v1 and v2 images, first run the following with NumPy installed.
The intermediate v3 image lets the pairing check reconstruct the original
filter bytes, including padding.

```sh
python3 SW/models/tools/cnn/repack.py original.ZTA packed-v3.ZTA
python3 SW/models/tools/cnn/check_pairs.py original.ZTA packed-v3.ZTA
python3 SW/models/tools/cnn/yolo_format.py packed-v3.ZTA YOLOV10.ZUF
python3 SW/models/tools/cnn/check_quant.py YOLOV10.ZUF
```

Keep the [model license and attribution](../../../apps/cnn/NOTICE.md) with distributed files.
