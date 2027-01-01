# MobileNetV3-Small on Gen1

This is the 1.0 width, 224 × 224, ImageNet-1K classifier. The
[adapter](../tools/cnn/mobilenetv3.py) starts with the
[ONNX Model Zoo opset 17 export](https://huggingface.co/onnxmodelzoo/mobilenet_v3_small_Opset17/tree/9bf58cd4e8303aaf25c5e90e882d752d1cb83293).
The PC and the FPGA both read `MOBILENETV3.ZUF`. The file includes
1,000 class names. Only conversion and FP32 comparison need ONNX Runtime.

## Generate with ZTA Control

1. Open the repository root in VS Code. In **ZTA Control → Model** choose
   **mobilenetv3**. The extension calls `make -C SW/models list-models`.
   The [folder Makefile](Makefile) registers the model. To refresh the
   list after applying a patch, leave the Model tab and open it again.
2. For FPGA, check **Copy to TFTP** and select the folder served at
   `10.10.10.10`. In a VM, keep the checkout in `~/ztachip` and use the
   shared folder only as the server directory. PC Sim can leave the box
   unchecked.
3. Click **Generate**. The converter downloads the pinned ONNX and
   calibration set on first use. It writes one file for both platforms.
   Look for `ZTACHIP MODEL GENERATION COMPLETED SUCCESSFULLY` in Terminal.
4. Choose **Bare metal** and **FPGA**, rebuild the software once and run the
   default `SW/src/main.cpp` demo. Press and release a user button to advance.
   In the cycle, Multitask leads to YOLOv10n, then MobileNetV3 and then
   EdgeDetect. The classifier is a full-screen app. The four-panel Multitask
   view keeps the detector. On PC, use F1 to advance and F2 to change images.

The application does not need all three models to run the classifier.
A missing model in an earlier view produces a message that can be skipped
with the button. The shortcut below starts directly on classification.
Standalone `TEST_KERNEL=cnn` exercises primitives and runs without a server.
It is independent of the camera demo.

## Equivalent commands

Run these from the repository root. Replace the TFTP path with the
directory served by your host. Leave off `tftp` and `TFTP_DIR` for PC only.

```sh
make -C SW/models list-models
make -C SW/models build tftp MODEL=mobilenetv3 TFTP_DIR="/media/sf_VM/work"
python3 tools/zuf/zuf.py SW/models/mobilenetv3/generated/MOBILENETV3.ZUF --expect MobileNetV3 classification --list
ZTA_MOBILENET_FIRST=1 make run TARGET=pc-sim MODE=bare-metal
```

If only `smolVLM2` and `yolov10` appear, the active checkout is missing
`SW/models/mobilenetv3/Makefile`. Check `git rev-parse --show-toplevel`
in the same terminal as Make and reopen that folder in VS Code.
The panel reads the checkout each time. The FPGA bitstream cannot change
the list of model folders.

The [shared cache](../tools/cnn/assets.py) verifies both input hashes.
For offline generation, keep the CNN environment, the ONNX weights in
`build/onnx/mobilenet_v3_small.onnx` and `build/onnx/coco128.zip`.
`OUT_DIR` selects another local export directory. Set `ZTA_MODELS` to
its absolute path to use it on PC. Leave the Python environment on a
Linux filesystem. Even `venv --copies` can create a `lib64` symlink.

### Gen1 camera and UART

The existing Gen1 REMAP and SCATTER bitstream is required. No RTL change
is needed for TFTP. For a direct start, use the same flags on both commands.

```sh
make rebuild TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS="-DZTA_MOBILENET_FIRST"
make run TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS="-DZTA_MOBILENET_FIRST"
```

For per-layer timing append `-DZTA_CNN_PROFILE` inside both quoted flag
strings. Rebuild after changing flags. A new compatible ZUF alone only
requires a fresh download. Leave and re-enter the classifier to reload it.

`SW/src/main.cpp` initializes the board as `10.10.10.99`. The common
[ZUF reader](../../base/zuf.cpp) requests `MOBILENETV3.ZUF` from
`10.10.10.10` at view entry. The first request examines up to 256 bytes.
The second fetches the full file into page-aligned DDR. A short first
request in the server log is normal. The graph keeps the model resident
across frames. The generated file stays out of `SW/fs/models`. The
[TFTP_ONLY marker](TFTP_ONLY) also excludes a stale staged copy from the
firmware when other models are embedded. The separate Verilator replay
uses a private test fixture because that HAL has no Ethernet device.

Start a 115200 baud 8N1 serial console before loading the ELF. If the UART
is the second USB serial port, run this in a separate Linux terminal.

```sh
minicom -D /dev/ttyUSB1 -b 115200 -C mobilenetv3.log
```

Expect `Loading model file MOBILENETV3.ZUF`, the negotiated TFTP block
size and a first result beginning with `MobileNetV3 top 1`. The display
shows five classes and the last completed time. Live labels depend on the
camera. A stationary `Continuing.` in GDB is normal for this loop.
If loading fails, check the uppercase filename in the server root, the
server IP, and the UART diagnostic. Rebuild old firmware if it reports
`Loading embedded model file MOBILENETV3.ZUF`.

If a warm reload stalls while the camera was active, try reconfiguring
the same bitstream before reloading the ELF. A CPU reset can leave DMA
running, and a different ELF layout can overlap a previous frame buffer.
Use a cold run to isolate this possibility before attributing the stall
to a kernel or a TFTP error.

With a supported Gen1 crop, the horizontal resize also splits RGB.
The UART `Resize` row now includes the crop and split. Compare it with
the **sum** of the old `Color` and `Resize` rows. The direct display
path adds one capture interval to the preview. It displays the last result
over the previous image while the newest clean image is available for
classification. Add `-DZTA_CNN_COPY_DISPLAY` to the same build flags for
the original copy and CPU text path. This leaves the optimized classifier
and resize active. See the [optimized replay measurements](../../apps/cnn/OPTIMIZATION.md#earlier-camera-and-classifier-optimizations).

The original [Gen1 camera measurement](../../apps/cnn/OPTIMIZATION.md#gen1-camera-measurement)
records 70 ms on the opening frame and 76,191 µs in the second frame's
profile. The first completed frame prints the winning class. The
second prints `CNN PROFILE BEGIN`, operation totals, individual layers and
the previous frame time. Press `p` for another sample. Capture the complete
report including the image size and frame number. Rebuild without
`-DZTA_CNN_PROFILE` to measure normal camera operation. The display timer
includes servicing the live camera while the graph runs. Model loading and
the UART dump are outside that interval.

## Accelerator boundary

The exported ONNX ends at the final Gemm. Gen1 produces its 1,000
signed logits using PCORE, FPU, SPU and MCORE transfers. All 79
lowered graph operations run on the accelerator. The camera graph
also accelerates cropping, color splitting, resizing and RGB packing.

The demo adds top-five classification **after** that ONNX output.
`GraphNodeClassification::Decode` currently runs on RV32. It ranks
the signed codes and sums 1,000 table lookups for the probability
denominator. `Create` computes the 256 exponentials once. The earlier 125 MHz planar Gen1 RTL
profile assigns 93,996 cycles (0.752 ms) to Decode. Keep the raw logits
as the interface for checking any future change to this boundary.
RV32 also manages the model, graph, camera and display.

## What each comparison establishes

Run `make -C SW/models/mobilenetv3 check` for the host tests. The
[Ethernet fixture](test/tftp.cpp) exercises the board TFTP client and
ZUF reader with a server that ignores the block option and a server
that accepts 1,468 bytes. It checks the filename, short probe, complete
download, DDR alignment and every parameter byte. The first two attempts
test recovery from a missing file and a truncated download. Their error
messages are expected. Both full transfers must then pass. Run only this part
with `make -C SW/models/mobilenetv3 check-tftp`. The test replaces the
Ethernet device calls and leaves the board network untested.

See [the implementation notes](DEVELOPMENT.md) for the end-to-end
schedule, hardware hazards and the latest four-core checks.

| Check | Scope | Observed on the pinned inputs |
| --- | --- | --- |
| Original vs rewritten ONNX | Compare all FP32 logits on 64 held-out crops and two camera crops | All pass `rtol=atol=1e-4` |
| Original ONNX vs C++ INT8 | Compare class order on identical cropped RGB bytes | Same winner on 41/64, FP32 winner in INT8 top five on 57/64, 195/320 shared top-five entries |
| PC graph vs Gen1 RTL | Compare every signed logit twice, starting with a planar crop and then the interleaved frame | 1,000/1,000 identical in each replay, winner 282 (tiger cat) |
| Standalone CNN tests | Compare accelerated primitives against independent tiny fixtures | Includes odd channel tails, 5 × 5, gate endpoints, RGB packing and vector projections |

The first 64 sorted COCO128 images calibrate ranges. The other 64 serve
as a regression sample. These comparisons measure agreement with a model.
Measuring ImageNet accuracy requires a labeled ImageNet evaluation. The
first camera crop has the same winner in FP32 and INT8. On the second,
FP32 chooses tiger cat and INT8 chooses tabby. Keep the class IDs and
runner-up scores when investigating a change.

```sh
make -C SW/models/mobilenetv3 replay
make verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'
make -C SW/models/yolov10 check
```

`replay` builds a separate Verilator ELF with the ZUF, two versions of
the first camera frame and independent PC logits under `build/mobilenetv3-replay/`.
It runs both graphs in bounded slices and stops at `kernel_passed` or
`kernel_failed`. For a logit mismatch subtract 41000000 (planar) or
43000000 (interleaved) from the failure ID to get the class index.
The camera test independently compares the resized planar bytes with the
PC crop and resize. For a mismatch subtract 45000000 to obtain the byte
offset. Divide by 50176 for the plane and use the remainder for the
row and column at width 224. All validation is outside the timers.
`cnn_replay_cycles` measures pack through decode. `cnn_camera_cycles`
also includes cropping, color splitting and the camera graph's resize
filter. Convert with `cycles × 1000 / main_clock_c` for milliseconds.
At 100 MHz divide by 100,000. For the earlier 125 MHz results divide by 125,000.
The [simulator clock](../../../tools/verilator/README.md#main-clock) comes from the RTL configuration.
See the [100 MHz measurements](../../apps/cnn/OPTIMIZATION.md#four-core-replay-at-100-mhz)
for both timer scopes and the DP issue gaps.
The simulator's final `Cycles` line also counts boot, validation and the
test itself. The ordinary CNN suite needs no downloaded model.

### Attribute time to layers

The profiled replay runs the planar input once. It waits after each
accelerator submission so each layer includes the cost of completion.
GDB reads the counters at `kernel_passed`. This avoids sending the entire
report over the slow simulated UART. Keep this timing separate from the
ordinary two-input replay and the live board timer.

```sh
mkdir -p build
make -C SW/models/mobilenetv3 replay PROFILE=yes >build/mobilenetv3-profile.log 2>&1
python3 SW/models/tools/cnn/rtl_profile.py build/mobilenetv3-replay/model.zuf build/mobilenetv3-profile.log >build/mobilenetv3-profile.csv
```

The report uses the `RTL clock` line recorded at simulation time. For an
older log, supply the matching frequency, for example `--clock-hz 125000000`.
The IDs are zero-based indices in `graph.operations`. Each row sums
all slices of that operation. The [optimized profile](../../apps/cnn/gen1-224-fast-sim.csv)
includes logical convolution MACs, effective MACs per elapsed cycle and
a percentage of the 32 MAC/cycle Gen1 peak. See [how to aggregate these
measurements](../../apps/cnn/OPTIMIZATION.md#interpret-effective-mac-utilization).
`Other` includes graph scheduling and polling. The sum of the buckets
includes the short interval between the outer profiling marks and the two
cycle-counter reads. Small differences in these totals are expected.

### Eight-core hardware simulation

Use a separate export of the staged sources. Set the active
`NUM_PCORE` to 8 in both `HW/src/config.vhd` and `SW/base/config.h`.
Leave the FPU, clock, DDR and AXI settings unchanged. The host kernel
compiler reads the same C header. Regenerate the host compiler, kernel
images, firmware and RTL in that export. Changing one header in an
old build can leave the two sides using different core counts.

The following commands start at the patched repository root after
`git apply --index`. Only the exported files change. The config edits
assume the Gen1 defaults. Check the two active lines before the build.

```sh
set -e
mkdir -p build
sim8=$(mktemp -d "$PWD/build/pcore8.XXXXXXXX")
git archive "$(git write-tree)" | tar -xf - -C "$sim8"
cd "$sim8"
sed -i -e 's/^constant NUM_PCORE: integer:=4;/--&/' -e 's/^--constant NUM_PCORE: integer:=8;/constant NUM_PCORE: integer:=8;/' HW/src/config.vhd
sed -i -e 's|^#define NUM_PCORE 4|//&|' -e 's|^//#define NUM_PCORE 8|#define NUM_PCORE 8|' SW/base/config.h
grep -E '^(constant|#define) NUM_PCORE' HW/src/config.vhd SW/base/config.h
make -C SW/models/mobilenetv3 replay REPLAY_DDR='--profile gen1'
make -C SW/models/mobilenetv3 replay PROFILE=yes REPLAY_DDR='--profile gen1' > build/pcore8.log 2>&1
python3 SW/models/tools/cnn/rtl_profile.py --cores 8 build/mobilenetv3-replay/model.zuf build/pcore8.log >build/pcore8.csv
```

The Gen1 DDR profile fixes memory timing independently of array width.
The explicit override reports 4 KiB crossings as warnings. The default
replay still checks strict AXI. Keep the eight-core image in simulation.
The four-core bitstream requires four-core firmware. See the
[comparison and regression](../../apps/cnn/OPTIMIZATION.md#four-and-eight-pcores-at-125-mhz)
for the scratch limits and the gate-store hazard.

## Where to make changes

1. [The model adapter](../tools/cnn/mobilenetv3.py) locks the input
   contract, converts both fully connected layers and groups the first
   16 channels. A new checkpoint needs new calibration. Verify the FP32
   rewrite before investigating quantization.
2. [The common compiler](../tools/cnn/onnx_graph.py) fuses activations,
   recognizes global pooling and channel multiplication, and emits a
   [shared CNN graph](../tools/cnn/README.md). The generic kernels know
   shapes and memory layouts. They never inspect the model ID.
3. [GraphNodeClassification](../../apps/cnn/classification.cpp) validates the
   output and bounded label record. It selects five signed logits with a
   stable tie break and normalizes over all 1,000 classes. A difference of
   two INT8 logits spans at most 255, so the decoder builds a 256-entry
   exponential table once. The class count and label vocabulary stay here.
4. Read the [Gen1 scheduling notes](../../apps/cnn/OPTIMIZATION.md)
   before changing tile dimensions, core masks, transfer widths or SPU
   tables. Repeat both classifier and detector checks after any shared edit.

See [source and model attribution](../../apps/cnn/NOTICE.md).
