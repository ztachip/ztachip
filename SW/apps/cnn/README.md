# CNN execution on ztachip Gen1

[GraphNodeCNN](cnn.cpp) loads a named CNN graph, validates shapes and live
ranges, prepares SPU tables, packs a planar RGB frame and schedules slices.
It uses the C++ reference functions on PC and the same graph with accelerated
kernels on Gen1. The [YOLOv10n detector](yolo.cpp) and
[MobileNetV3-Small classifier](classification.cpp) use the same scheduler,
profiler and kernel dispatcher. Keep one source and header pair per graph
node. The base class lives in
[cnn.h](cnn.h) and [cnn.cpp](cnn.cpp). The detector, its partial self-attention
operator and box decoder live in [yolo.h](yolo.h) and [yolo.cpp](yolo.cpp).
The separate legacy NN application is unchanged.

To add another model, put its header and source alongside these pairs.
Both application builds pick up new top-level `.cpp` files automatically.
Derive the node from `GraphNodeCNN`. Its `Create` method passes the uppercase
model ID, expected model name and component to `Load`. The adapter
checks the live outputs in `Configure`, implements any custom operators in
`RunCustom`, and consumes those outputs in `Decode`. Keep specialized
kernels under `kernel_cnn_yolo_*` and reusable ones under `kernel_cnn_*`.
See [the independent two-layer check](test/pc/cnn_check.cpp) for a small
example that links without the detector or LLM implementation.

## MobileNetV3-Small camera demo

In **ZTA Control → Model** select **mobilenetv3**, check **Copy to TFTP**
for the FPGA and click **Generate**. The [classifier walkthrough](../../models/mobilenetv3/README.md)
covers the regular bare-metal demo and serial output. The
[implementation notes](../../models/mobilenetv3/DEVELOPMENT.md) trace
one frame from the converter through the paired kernel files. Run the
reference checks from the repository root.

```sh
make -C SW/models/mobilenetv3 check
ZTA_MOBILENET_FIRST=1 make run TARGET=pc-sim MODE=bare-metal
```

The full-screen C++ demo crops a 420 × 420 square from the center of a
640 × 480 frame and resizes it to 224 × 224. The graph packs three RGB
planes with separate SPU normalization maps. Its single live output is a
1 × 1 × 1000 INT8 tensor. The decoder reads labels from the same
`MOBILENETV3.ZUF` and shows five scores. To run directly on Gen1, use
`-DZTA_MOBILENET_FIRST` and optionally `-DZTA_CNN_PROFILE`. Both models
share [profile.cpp](profile.cpp). The old `-DZTA_YOLO_PROFILE` switch
also enables the shared profiler. The [VisionAI guide](../../../Documentation/visionai_programmer_guide.md#3102-build-the-camera-graph)
shows the fused and portable input paths. See the [Programmer's Guide](../../../Documentation/ztachip_programmer_guide.md#254-fpu-result-remapping)
for the difference between the three PCORE input maps and four FPU output maps.

At 100 MHz the [four-core replay](OPTIMIZATION.md#four-core-replay-at-100-mhz)
took 36.880 ms for a planar image and 40.091 ms including the crop,
channel split and resize. These timers stop after top-five decoding.

The original [Gen1 camera profile](gen1-224-board.csv) contains all 79 measured
operations, their shapes and corresponding planar simulation times.
See [timing scopes and totals](OPTIMIZATION.md#gen1-camera-measurement)
before comparing a layer, a classifier or the full camera loop.

The four-core [RGB and 16-input pointwise schedule](OPTIMIZATION.md#four-core-rgb-and-short-pointwise-convolutions)
reduced the camera-input HW-sim replay from 37.44 to 34.09 ms.
With [FPU maps](OPTIMIZATION.md#fpu-maps-on-gen1) the same frame took
[32.462 ms](../../models/mobilenetv3/DEVELOPMENT.md#four-core-regression-record)
at 125 MHz including the crop, resize and top-five decoding. Measure the initial
TFTP transfer, live capture and display separately.

The [earlier planar RTL profile](gen1-224-fast-sim.csv) and
[before and after timings](OPTIMIZATION.md#earlier-camera-and-classifier-optimizations)
use the same weights. The hardware preview exchanges detached RGB buffers,
which delays the displayed image by one capture interval. The
`-DZTA_CNN_COPY_DISPLAY` switch restores the original copy path.

The [eight-core simulation](OPTIMIZATION.md#four-and-eight-pcores-at-125-mhz)
uses the same ZUF and a separately built simulator. For each profile,
divide by the peak of the selected array and sum times before computing
the rate. Use [the DP measurements](OPTIMIZATION.md#keeping-the-dp-supplied-with-commands)
to distinguish software waits from an empty queue during a running task.

The [optimization notes](OPTIMIZATION.md) explain the change of thread
assignment on 1 × 1 maps, the four SPU tables for the first convolution
and the uneven HART regression. Keep shape rules in [cnn.h](kernels/cnn.h)
and the matching packer in [quant.py](../../models/tools/cnn/quant.py).
Model-specific channel order and calibration belong in the adapter.

## YOLOv10n camera demo

The single camera view and the top-left tile of the four-panel view use the
same detector. It returns up to four COCO detections above 25% confidence.
The demo starts in the chatbot. If the chatbot model fails to load,
the demo opens **Multitask** automatically. This four-panel view keeps a
fixed title. Use the commands below to start directly in full-screen
detection, where the last completed detection time in milliseconds stays
visible while the next frame runs. Timing starts just before graph preparation
and ends after decoding. It includes color conversion, resize, scheduling, camera updates and accelerator
waits. It excludes model setup and the subsequent display update.

## Pair the firmware and the model

Use a named `YOLOV10.ZUF` with identity `YOLOv10/detection`, variant `n` and
`cnn.schema = 1` or the original `yolo.schema = 3`. The released 320 × 320 model occupies 2,487,041 bytes.
Both the single view and the tiled view in C++ and MicroPython use this file.
An older `Y10N.ZTA` needs [one offline conversion](#upgrade-a-released-image-offline).
Keep the original firmware and model together for rollback.

Read [the model conversion guide](../../models/tools/cnn/README.md) for the file schema and
[the optimization notes](OPTIMIZATION.md) for measured tradeoffs, timing scope
and the invariants behind the kernel comments.

Both schemas use the same packed layout. It pairs both operands of all 41 dense 1×1 layers. The 28 dense
3×3 layers retain the v2 layout. The converter stores pointwise weights
as `[output_group][input_pair][output_lane][byte]`. MCORE reads eight
signed pairs per 16-byte vector. Each pair carries consecutive input
channels for a single output lane. Inputs need no repacking or workspace.
For YOLOv10n, the 1×1 kernel keeps the full filter through 256 input
channels in each PCORE across all pixels in a submission. The 384- and
512-input layers retain the first 192 channels and stream the rest
in 64-channel blocks. Other wide input counts that need a 32-channel
block use a streaming fallback. Each thread reads up to 96 activations
as 48 packed words. For the last 16 outputs of an 80-channel layer,
two pairs of cores share filters and cover 32 pixels per tile on Gen1.

At 320×320 each pointwise layer runs in one submission. Other resolutions
retain the six-million MAC budget rounded to complete tile groups. Maps
up to 10×10 stay together. The two harts alternate 32-channel groups
when possible. For uneven groups, they split the map at a 16-pixel
boundary, or 32 pixels for the 16-channel tail. Each hart sets up
its filter transfers before hart 0 starts the shared program.

The first resident MAC starts a new sum. Subsequent blocks keep it live.
Each MAC leaves a copy of its accumulator halves in x[0] and x[1].
Only the final copy goes to SCRATCH through PACK32. The FPU maps
the previous tile to signed bytes while PCORE starts the next one.
Store those bytes before reusing the result buffer.
The 32-channel streaming fallback clears the sum once per tile.

The activation buffer remains NHWC INT8. On little-endian Gen1 a 16-bit
read already supplies two adjacent channels. For a normal 3×3 filter the
new order is `[output_group][tap][input_pair][output_lane][byte]`, with
eight output lanes and two input bytes per lane. B0 selects the low
signed byte and B1 the high signed byte. Each input channel still takes
one MAC. Both bytes of a padding word carry the input zero point.

For the RGB input, two stride-two outputs share a row in a five-row strip.
One pair of RGB pixels occupies three INT16 words. The old three-word
transfer could straddle a 4 KiB AXI boundary. MCORE reads only words 1
and 2 of the previous pair as halfwords for the left tap, then groups
the current pairs into aligned spans for the center and right taps.
The PCORE addressing and the filter layout stay the same. Use strict AXI
checks on both standalone fixtures and the classifier replay.

Both harts prepare transfer templates before hart 0 loads the program and
SPU table. Each hart has private PCORE registers and half the scratch space.
Harts alternate 32-channel output groups when the groups divide evenly.
On 3×3 layers with uneven groups they split the rows at a tile boundary. After each MAC launch
the other hart queues its next transfer. On all 28 dense detector 3×3
layers, the FPU applies scale, bias and REMAP(0) while PCORE accumulates
the next tile. Store the mapped bytes directly from SCRATCH. The classifier
RGB stem keeps its four maps in one batch. The four packed depthwise
layers retain their PCORE path. See the [storage and scheduling notes](OPTIMIZATION.md#register-and-memory-lifetimes).

At 320×320, 40-wide maps pair two 4×4 tiles horizontally. The 20-wide maps
pair vertically and use four rows for the final submission. On 10×10 maps
three 3×10 tiles use 15 paired threads each. A separate 16-thread tile
writes the last row. The internal accumulator stride stays at 16 threads.
With 16 output channels, two pairs of cores cover different pixels. The RGB
and 16-channel inputs keep all nine filter taps resident per group. Wider
inputs stream blocks of up to 64 channels. The v3 model layout is unchanged.

The depthwise kernels load a tile including its halo once per channel
group and keep all taps in PCORE. On four cores both kernels issue FPU batches
of up to 1,024 INT32 sums and overlap that work with the next tile.
The same signed INT8 tensors, SPU tables and version 3 filters work for
both layouts without a second weight or activation buffer.

- On 3×3 layers with complete 64-channel groups and side 20 at the
  output, or side 10 with stride two, use the packed 4×4 path. B0/B1
  split each adjacent channel pair. In [cnn_dwp.m](kernels/cnn_dwp.m), the PCORE SPU maps the FPU results as they
  enter PCORE. Rejoin the bytes in PCORE for a full 128-bit store.
- Other layers assign eight channels per group. Use two pixels per
  thread except for 5×5 stride two, where one pixel keeps the halo
  within the shared register file. The default tile is 8×4 for pairs
  and 4×4 for singles. For 10×10 outputs from a 3×3 or 7×7 filter,
  two stacked 5×3 planes use 15 threads. The 16th repeats a pixel and
  the store skips it. [cnn_dw.m](kernels/cnn_dw.m) issues
  `REMAP(0) FPU.V.MAC` and stores the mapped bytes from SCRATCH.
- On four PCOREs the unpacked path alternates HARTs and uses spare cores
  for other rows on short channel groups. For 3×3 and 5×5 layers whose
  output width divides into sevens but leaves an eight-column tail,
  14 threads cover 7×4, 7×2 or 14×2 tiles. The MAC program exports
  its own accumulators. The previous tile stays in SCRATCH until
  the byte store. It must drain before the following mapped MAC writes
  that region. The input halo in [cnn_dw.p](kernels/cnn_dw.p) can be
  replaced after its last MAC. See the
  [four-core measurements](OPTIMIZATION.md#four-core-depthwise-scheduling)
  for the earlier PCORE writeback schedule.

Depthwise graph steps cover at most 40 output rows in camera mode. This
gives one call per layer at 320. The standalone suite also exercises
nonzero row starts and partial tiles against an independent sparse oracle.

The linker places the convolution programs on separate pages. It puts the
two-byte length field 14 bytes after a page boundary so the payload starts on
a 16-byte AXI beat. Both dense command loops use size optimization in TCM.
The packed filters still come directly from the same version 3 model.

## Board test

Run these commands at the repository root with the existing board and OpenOCD
setup. The standalone test uses local fixtures and needs no model server.

```sh
make run TARGET=fpga TEST_KERNEL=cnn
```

Expect `RUN cnn`, one line of attention timing and `PASS` on the UART.
A mismatch stops in `kernel_failed`. Read `yolo_attention_cycles` from GDB
for the raw cycle count. The UART converts it to microseconds with
`MAIN_CLOCK_HZ` from [config.h](../../base/config.h). The timer covers a single 10×10 two-head
attention operation, including key transposition and conversion back to INT8.

Build with both `-DZTA_YOLO_FIRST` and `-DZTA_YOLO_PROFILE` for the profiling
camera image. It reports frame two on UART at 115200 baud, then samples on
`p`. The display time and summary include camera service during detection.
Printing happens after the frame timers stop.

For the FPGA camera demo, [generate and copy the model](../../../Documentation/GettingStarted.md#model-tab) first. The board requests `YOLOV10.ZUF`.

Start the detector directly and watch for `Loading model file YOLOV10.ZUF` on UART.

```sh
make rebuild TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS=-DZTA_YOLO_FIRST
make run TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS=-DZTA_YOLO_FIRST
```

The standalone ELF is `tools/verilator/build/fpga/cnn/firmware/cnn.elf`.
The camera ELF is `build/fpga/bare-metal-release/ztachip.elf`. Rebuild
without `EXTRA_CFLAGS` to restore the normal startup order.
Standalone tests use their own fixtures.

## PC simulator and Verilator

The simulator finds `YOLOV10.ZUF` in `SW/models/yolov10/generated/`. Set `ZTA_MODELS` to an absolute directory
to override the search folder for all PC models.

```sh
ZTA_YOLO_FIRST=1 make run TARGET=pc-sim MODE=bare-metal
```

To check one 24-bit BMP without a display, use the simulator's CMake project.
The test uses the same detection node as the demo. The resize node stretches
the image to a square. Box coordinates are fractions of the source frame.

```sh
cmake -S SW/sim_pc -B build/yolo-pc -DCMAKE_BUILD_TYPE=Release
cmake --build build/yolo-pc --target yolo_check -j4
build/yolo-pc/yolo_check SW/models/yolov10/generated/YOLOV10.ZUF SW/sim_pc/camera.bmp
make verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'
```

The regular module now includes the full tensor dimensions in the
320×320 detector and 224×224 classifier, without downloading weights.
[Run both model replays](OPTIMIZATION.md#reproduce-the-tensor-checks)
to compare every layer with its own trained coefficients and input.
The regular module also has ten small convolution fixtures. It checks every requested output
byte and a guard region against a NumPy oracle in original filter order.
It covers RGB padding, a partial pixel tile, row continuation, dense 1×1
and 3×3, depthwise filters of size 3×3, 5×5 and 7×7, both strides, a 512-channel reduction, SiLU
and linear heads. An additional attention case covers all 100 queries of both
heads. It checks all 12,800 values exactly against an analytic result
and gives the final four keys a different score and value. An equal-score
case checks the maximum denominator and both INT8 saturation limits.
A sparse filter test exercises the 9+1 row schedule at width 10, including
the untouched suffix after the first submission. Two output groups exercise
both harts. Pointwise tests cover a six-pixel first slice, continuation,
64 outputs divided by channel, 80 outputs with a 16-channel tail and
the generic streaming reduction.
The standalone also checks signed packing, page boundaries, partial tiles,
split, concat, residuals, value extraction, upsampling, 5×5 max pooling,
class maxima and attention output conversion. A score block can span two
pixels. Test data includes negatives, clipped values and half-step ties.
The optional extended test below checks all 82 filters
with their full channel counts, 4×4 inputs and one output row per layer.

## Upgrade a released image offline

For the packed v3 image used by the last attention release, the standard
library is enough. The converter moves the graph metadata into named records
and preserves all packed filter, scale, bias and SPU bytes.

```sh
python3 SW/models/tools/cnn/yolo_format.py Y10N.ZTA YOLOV10.ZUF
python3 tools/zuf/zuf.py YOLOV10.ZUF --expect YOLOv10 detection
```

For an older released v1 or v2 image, use the [two-stage upgrade](../../models/tools/cnn/README.md#older-images)
first. Never point the new firmware at a renamed `.ZTA` file.

## Rebuild the packed model

Run `make` in `SW/models/yolov10` to prepare the model, or `make check` to
also build the PC reference, exercise the loader and compare the remaining
64 COCO128 frames against ONNX Runtime. The [model guide](../../models/tools/cnn/README.md)
explains how to change size and use your own calibration images. The
converter checks the exact export before selecting and fusing nodes.

The input ONNX SHA-256 is
`a77dd863933f184a19e84361c64b788228a7c7dacc2c78939239a96ad3efca3b`.
The calibration archive SHA-256 is
`61e5e3028863d8ffc3b81d6a514603954889f0edd5e4b44c4ce60b2da99aeb8e`.
The first 64 sorted images determine the activation ranges. The size
options are 256, 320 and 640. Each image file carries its own resolution.

To rerun the expanded hardware test, start with the 320-pixel YOLOV10.ZUF.
This temporarily replaces the generated fixture header. The last two
commands restore and retest the compact version.

```sh
make MODEL=yolov10
PY=build/cnn-py$(python3 -c 'import sys; print("%d.%d" % sys.version_info[:2])')/bin/python
OUT=SW/models/yolov10/generated/YOLOV10.ZUF
HEADER=SW/apps/cnn/test/fixtures.h
"$PY" SW/models/tools/cnn/fixtures.py build/onnx/y10n.onnx "$OUT" "$HEADER" --all
make verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'
"$PY" SW/models/tools/cnn/fixtures.py build/onnx/y10n.onnx "$OUT" "$HEADER"
make verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'
```

## Execution and storage

- The board loads the model into one 4 KiB-aligned buffer. The shared ZUF
  reader validates the file and points directly at the weights, scales, biases and
  stream tables. The activation arena is allocated separately.
- PCORE runs the signed INT8 dot products. PACK32 joins the two halves of
  each accumulator in scratch. The FPU applies per-channel scale and bias.
  The SPU maps the signed 12-bit result to INT8, using SiLU for 69 layers
  and linear conversion for the others. The CPU reference uses the same
  packed coefficients and stream interpolation.
- For input scale sx and zero point zx, filter scale sw and SPU input step
  d, the FPU multiplier is sx × sw / d. The bias is real_bias / d minus
  zx × sum(quantized_weights) × multiplier. Spatial padding uses zx.
- At 320×320 the two PSA heads run on the 10×10 map. Operation 055
  makes five submissions per head. Each submission processes two rows
  of ten queries, one per hart. Only one wait is needed for both rows.
  MCORE transposes the signed INT8 keys once per head. Q and V are read
  directly from the interleaved input. Each hart has 14,368 bytes of live
  data in its own 16 KiB SCRATCH bank. PCORE and FPU tasks can overlap.
- PCORE computes (Q − zx) × Kᵀ in INT32. Subtracting the maximum cancels
  the common key offset. PACK32 sends the scores to SCRATCH. The FPU uses
  sx² / √32 and the LLM exponential on the 100 real keys. It converts
  each exponential e to an unnormalized INT16 weight floor(32767 e + 0.5).
  Four zeros fill out the last weight vector.
- PCORE computes both A = Σ(w × V) and D = Σw from these rounded weights.
  D ranges from 32,767 to 3,276,700. The FPU computes one reciprocal of D
  per query for all 64 channels. It writes twice (A / D − zx) × sx / sy
  with truncation. PCORE rounds to the nearest integer with ties away
  from zero and adds the output zero point. The SPU saturates to INT8.
  Scale factors are computed at model load. During attention RISC-V
  issues commands, manages addresses and waits for completion.
- Attention uses just 4 KiB of DDR workspace at 320×320. The shared
  reservation remains 16,000 bytes before page alignment to accommodate
  max pooling and class maxima. At 256 and 640 the existing LLM BF16
  path uses 20 and 104 KiB respectively. No path materializes the entire
  attention matrix in DDR. At 320 the PC reference uses the integer
  algorithm with the host exponential. The change from BF16 can alter
  marginal detections. Use the same v3 model.
- MCORE moves RGB planes, slices channels, concatenates branches, extracts
  values and expands nearest-neighbor samples. For identical INT8 scales
  and zero points it stages the routing copies through SCRATCH. Gen1 can
  move 16 bytes per vector on that path. A transfer involving PCORE is
  limited to eight lanes. INT16 transfers use two bytes per lane.
- For different quantizations, two SPU maps on the PCORE transfers preserve
  the exact scalar result for all 256 codes. The first expands x to 16x.
  Even and odd codes then hit the start and midpoint of one SPU segment.
  The second stores the even result and twice the odd-minus-even difference.
  Tables are derived once from the resident tensor metadata at load time.
- PCORE adds two centered branches in one Q15 accumulation before rounding.
  SPU clips on the way out. The two separable passes of 5×5 max pooling use
  signed border padding and share the idle attention workspace. That same
  space holds the lane maxima for the class scan after the last layer.
- PCORE reduces each 64 logits to eight maxima. RISC-V ranks only surviving
  blocks in the original order, decodes up to four boxes with precomputed
  exponentials and draws the results. There is no second suppression pass.
  PC simulation keeps the scalar tensor operations as a reference.
- The [file schema](../../models/tools/cnn/README.md) separates the 132 tensor descriptors,
  131 operation descriptors and page-aligned parameters. A convolution
  offset starts at `graph.parameters`. Activation offsets start at the
  mutable workspace. The loader checks both ranges before inference.

See [NOTICE.md](NOTICE.md) for model and source attribution.
