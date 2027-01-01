# Sources and changes

## ztachip and ZTA-Q

This implementation targets [ztachip](https://github.com/ztachip/ztachip/tree/fdeb80971f1cb24971703de72b63d8de93a4ae92).
The files in this directory marked Apache-2.0 use the license in the repository root.

The offline affine filter metadata handling and per-output-channel scaling in
`SW/models/tools/cnn/quant.py` adapt the convolution quantization logic from
[ZTA-Q tf.cpp](https://github.com/kevinli-hw/ZTA-Q/blob/0cf63d54c34a187728077b0f5ee357fd329b6eda/SW/apps/nn/tf.cpp)
and [tf_util.cpp](https://github.com/kevinli-hw/ZTA-Q/blob/0cf63d54c34a187728077b0f5ee357fd329b6eda/SW/apps/nn/tf_util.cpp).

Copyright [2014] [Ztachip Technologies Inc]. Author Vuong Nguyen.
Those source files carry Apache License 2.0 headers. The ZTA-Q repository
also includes an MIT notice, reproduced in the distribution. Changes on
2026-12-27 moved filter processing to Python, preserved independent channel
scales, folded activation zero-point correction into bias, and generated
floating-point coefficients and Gen1 stream tables. No ZTA-Q RTL is used.

## MobileNetV3-Small

`MOBILENETV3.ZUF` derives from the [ONNX Model Zoo MobileNetV3-Small
opset 17 export](https://huggingface.co/onnxmodelzoo/mobilenet_v3_small_Opset17/tree/9bf58cd4e8303aaf25c5e90e882d752d1cb83293).
The model card identifies Apache-2.0. See the repository license and
[conversion instructions](../../models/mobilenetv3/README.md).
The converter changes the layout of the two Gemm layers, permutes the
first block's channels, fuses activations, quantizes and packs weights,
and adds SPU tables and class names. The input file SHA-256 is
`9152343d120cf7b03b6b775a5fccd53813cc21891e376060a8edd2dfc0c35193`.

Names come from [the bundled label list](../../fs/labels_mobilenet_quant_v1_224.txt)
with the background entry removed and duplicate names disambiguated.
The calibration split uses the first 64 sorted images in
[COCO128](https://github.com/ultralytics/assets/releases/download/v0.0.0/coco128.zip).
No calibration or camera images are in the ZUF.

## YOLOv10n model and test data

The generated `YOLOV10.ZUF` and filter-derived arrays in `test/fixtures.h`
derive from [YOLOv10](https://github.com/THU-MIG/yolov10) and the
[onnx-community YOLOv10n export](https://huggingface.co/onnx-community/yolov10n/tree/57657320425ee34056408a57ad9d29c4d4815bd8).
The export identifies Ultralytics, version 8.1.34, and the
[AGPL-3.0 license](https://www.gnu.org/licenses/agpl-3.0.html).
The [model license](AGPL-3.0.txt) covers the model data. The code's Apache-2.0 headers do
not relicense the model data. Keep these notices with the data.

Changes on 2026-12-27 specialized the graph to square RGB inputs, retained
the six one-to-one heads, calibrated it with the first 64 sorted COCO128
images, quantized the weights, and converted them into ztachip tile order.
The standalone fixtures combine selected filters with generated test inputs.
See README.md for the exact input, conversion and reproduction commands.
No calibration photographs are included.

On 2026-12-28 the v2 converter paired input channels in the 28 dense
3×3 filters and updated the filter-derived test arrays. The released
v2 image retains the v1 quantization, calibration and lookup tables.

The v3 converter on 2026-12-28 also paired the 41 dense 1×1 filters
and their filter-derived fixtures. Weights retain their INT8 values.
The v2 scales, biases, lookup tables and all other filters are unchanged.

The named ZUF conversion replaces the legacy file header with typed graph
and model records. The packed parameter bytes and calibration are retained.
