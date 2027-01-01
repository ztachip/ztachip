# MobileNetV3-Small on Gen1

Use the [camera walkthrough](README.md) to generate and run the model.
This guide follows one frame and explains the constraints behind the
implementation. The [CNN measurements](../../apps/cnn/OPTIMIZATION.md)
retain the experiments, earlier timings and eight-core comparison.

## What changed in this update

The starting point is `fdeb80971f1cb24971703de72b63d8de93a4ae92` plus
`ztachip-gen1-mobilenetv3-full-fdeb8097.patch`. That patch already supplies
the classifier, the regular demo view, ONNX adapter, generic CNN kernels,
lane SPUs and the SCATTER fix. This increment preserves the RTL and the
executable kernel instructions. Rebuild the software so source line
numbers in the generated code and debugger match the new comments.

* The converter checks the serialized graph, four stem maps and complete
  label record before replacing its output. The Model tab discovers the
  folder through Make. It can copy the same ZUF used by PC Sim to TFTP.
* The [deployment tool](../tools/deploy.py) respects [TFTP_ONLY](TFTP_ONLY).
  An explicit embed request explains the TFTP command. An all-model embed
  skips this model and still processes eligible models. The [file table
  generator](../../fs/embed.py) ignores an older staged copy without deleting
  it. This matters because a built-in file otherwise wins over TFTP.
* The [panel tests](../../../tools/vscode/test/models.test.js) check discovery,
  selection, deployment and stale files. The [TFTP test](test/tftp.cpp)
  drives the board reader at the EthernetLite boundary. A missing file
  and a transfer short by one byte must both fail. Opening the model
  again must issue a fresh request. The normal demo keeps its existing
  entry point and view order.
* The introductions in eight pairs of kernel files describe ownership,
  arithmetic and transfer order. Read the opening comments first, then
  follow the local notes beside each command. The depthwise introduction
  now describes the current SCRATCH writeback path.

## What the converter must preserve

The [adapter](../tools/cnn/mobilenetv3.py) verifies the ONNX digest before
reading the graph. After global pooling the image is 1×1. The final two
Gemm layers can then use 1×1 convolution with the original channel order.
Check the Gemm transpose and multiplier attributes before doing this to
another export. Eliminate Flatten only when it cannot change the order.

The [lowering pass](../tools/cnn/onnx_graph.py) fuses a private activation,
recognizes global averages and channel multiplication, and emits 79
operations including 54 convolutions. The output is a single 1×1×1000
signed byte tensor. The [memory planner](../tools/cnn/cnn_format.py)
keeps each tensor live through its last consumer. Keep both inputs of
an addition live and round their rescaled sum only once. The pinned
graph uses 352,256 activation bytes and 2,709,504 parameter bytes. The
latter include packed weights, FP32 coefficients, maps and alignment.

The [quantizer](../tools/cnn/quant.py) uses one filter scale per output
channel. Let x and w be signed byte codes and z the activation zero point.
PCORE forms the sum of x times w. For a channel with multiplier m, the
stored bias includes the correction `-z * m * sum(w)`. This lets padding
use z and keeps the dot product free of per-tap zero-point subtraction.
Zero-filled padded **weights** discard spare lanes. Padding an **input**
halo with numerical byte zero would generally introduce a border error.

The first layer has channels with very different response ranges. A single
step large enough for the peaks erases small responses needed by the next
depthwise filter. The adapter permutes weights along all affected axes
and groups the 16 outputs by range. The four positive limits are 0.43,
5, 7.2 and 95 with a common zero point of −64. The next depthwise
convolution absorbs the four real scales into its channel coefficients.
This works because each output consumes one channel and the edge has
one consumer. A new branch, checkpoint or preprocessing rule requires a
new calibration and a review of the permutation.

The signed 12-bit SPU argument selects one of 128 segments of 32 codes
using its two's-complement bits. For a segment remainder r the interpolator
adds `(slope*r + 16) >> 5` to its intercept. Fit and check all 4,096 codes.
A value one above 127 becomes −128 when the low byte is stored. Check the
zero input and both ends of the hard sigmoid as well. A half-open gate at
zero is easy to lose to a wrong offset.

## Follow one frame

[main.cpp](../../src/main.cpp) initializes the board. [vision_ai.cpp](../../src/vision_ai.cpp)
selects classification in the same loop as YOLO, edge detection and the
other views. The [classifier](../../apps/cnn/classification.cpp) validates
the variant, output shape and all 1,000 terminated labels. ID 0 is tench.
The old background entry has been removed. Label pointers borrow the model
storage and expire on teardown.

| Stage | Where to read first | Invariant |
| --- | --- | --- |
| Camera and preview | [color.m](../../apps/color/kernels/color.m) and [color.p](../../apps/color/kernels/color.p) | Classify a clean capture. Overlay the last completed labels on the previous frame. The glyph gather uses SCRATCH and fences each batch. |
| Resize | [resize.m](../../apps/resize/kernels/resize.m) and [resize.p](../../apps/resize/kernels/resize.p) | Crop 420×420 at (110,30) in the 640×480 frame. Fuse the split only for supported margins and taps. Preserve the byte intermediate between Q8 passes. |
| Pack | [channel.m](../../apps/cnn/kernels/channel.m) and [channel.p](../../apps/cnn/kernels/channel.p) | Load the three unsigned planes through three different PCORE normalization maps. The resulting signed bytes are contiguous in NHWC order. |
| Program | [main.m](../../apps/main/kernels/main.m) and [main.p](../../apps/main/kernels/main.p) | HART 0 loads the shared program and required maps. A cached program does not imply a cached map. The dummy PCORE entry performs no setup. |
| RGB and dispatch | [cnn.m](../../apps/cnn/kernels/cnn.m) and [cnn.p](../../apps/cnn/kernels/cnn.p) | A pair of stride-two output rows shares the middle row of five input rows. Exactly four output maps operate on four channels each. |
| Pointwise | [point.m](../../apps/cnn/kernels/point.m) and [point.p](../../apps/cnn/kernels/point.p) | Flatten spatial positions within the slice. Pair two adjacent pixels only with 16 real inputs. Broadcast short output groups across different pixels. |
| Depthwise | [cnn_dw.m](../../apps/cnn/kernels/cnn_dw.m) and [cnn_dw.p](../../apps/cnn/kernels/cnn_dw.p) | Reuse a halo across positions. Match the active thread count in every descriptor, including compact 14-thread tiles. The final store needs its own drain iteration. |
| Packed depthwise | [cnn_dwp.m](../../apps/cnn/kernels/cnn_dwp.m) and [cnn_dwp.p](../../apps/cnn/kernels/cnn_dwp.p) | This existing detector path uses two independent channels in each lane. Clip each through its PCORE map before joining the bytes. Keep the dispatch predicate narrow. |
| Squeeze, excitation and head | [channel.m](../../apps/cnn/kernels/channel.m) and [channel.p](../../apps/cnn/kernels/channel.p) | Merge partial sums before rounding. Center gate codes in INT16. On 1×1 projections assign output channels to threads and broadcast the input strip. |

The [graph](../../apps/cnn/cnn.cpp) submits bounded slices so the application
can service the camera. A synchronous unsliced test can miss a clipped
last tile or a missing drain. The final accelerator output is the signed
logit array. RV32 ranks these codes, breaks ties by lower class ID and
normalizes against all 1,000 classes using 256 precomputed exponentials.
A top-five-only denominator would exaggerate confidence.

## FPU issue and completion

On Gen1 each HART has 16 KiB of SCRATCH. A four-core, two-pixel tile has
4 × 16 × 2 × 8 = 1,024 results. Dot, scale, bias and reserved result space
take 4 + 4 + 4 + 2 bytes each, for 14,336 bytes. An implicit transfer
buffer can overlap live data. Borrow the dead result region at entry for
the four 512-byte maps. Keep the two-byte bundle count outside the upload.

1. Use the PCORE table layout from `ztaBuildSpuBundle`. In
   `ztaInitFpuStream` transfer the coefficient payload to word-aligned
   SCRATCH. A scalar reader broadcasts the same words to the two
   dedicated lane SPUs. Each has four independently selectable maps.
2. [fpu.vhd](../../../HW/src/fpu/fpu.vhd) waits for earlier results and
   registered writes before programming. The last configuration word
   must reach RAM before the barrier releases. Waiting on commands behind
   the program operation would deadlock the queue.
3. In `mapRgbTile` use `N=4` and `R=rows-1`. Adjacent rows start 32 bytes
   apart in the three 32-bit input arrays and 8 bytes apart in the result.
   For `g=rows*8`, the element offsets 0, 4, g and g+4 select four ranges.
   Commas continue the batch. Its final terminator launches all four FPU
   commands with one DP instruction. Each upload is a separate command.
4. The [compiler](../../compiler/mcore2.cpp) accepts literal map IDs 0 to
   3 for a vector MAC. The command field uses 4 through 7. Inside
   [falu_vector.vhd](../../../HW/src/fpu/falu_vector.vhd) the corresponding
   result tags are 1, 3, 5 and 7. All four mean one output byte. The
   ordinary 2- and 4-byte tags retain their widths. There is no separate
   `REMAP_BITS` parameter or wider DP FIFO.
5. Delay the ordinary bypass and mapped results equally for four clocks.
   Advance data, address, tag, job, last and byte enables together across
   bubbles. Taking the map from the next queued command would corrupt the
   tail of the previous vector. Recompute the byte mask at each repeated
   row. An odd length must preserve the following byte.

## Why a color failure depended on the previous kernel

A successful arithmetic test does not prove that a register write has
retired. In the failing sequence a depthwise job changed the scheduling
of a later color transfer. The final SCATTER write could reach the register
file 15 clocks after acceptance. The first X1 read could occur at clock
14, or see old data on the write edge. Which thread received the first
grant determined which byte was stale. The first incorrect color byte
could therefore change when a test was reordered or run under GDB.

The fix in [dp_fetch.vhd](../../../HW/src/dp/dp_fetch.vhd) tracks a pending
SCATTER separately per VM, including through overlapping ordinary writes.
It holds off EXEC for two additional clocks on that path so the first
read can occur at clock 16. Plain transfers keep their earlier timing.
Color does not need a lane-map reset. Keep cache flushes around CPU
checks, but they cannot order a PCORE read against a pending PCORE write.
Run `bash tools/gdb/tests/run.sh` to exercise both VMs and both latencies.
Keep CNN before color in the combined runner. A correct functional test
cannot establish FPGA timing closure.

For a focused Gen1 regression, run the seven `testDepth` calls before
`testCnnMove`, followed by `testStrip()` and the 16 modes of `test_color`
for width and height 34 with no crop, without resetting the accelerator.
A temporary copy of the runner used these bounds. The checked-in tests
keep their original ranges. The normal Gen1 run passed. An independent
decode of the byte enables and AXI write data matched all 46,240 output
bytes. In mode 5 the BGR input at row 15, column 1 is (221,222,223).
The Q9 weighted sum rounds to 222 at output offset 511. All 1,156
monochrome bytes matched.

Check the bus separately. The same focused run counted 44 bursts across
4 KiB boundaries. Strict AXI checking stopped on the planar read in
mode 0. A separate run restricted to mode 5 stopped on a monochrome
write. Both use the existing linear path in
[color.m](../../apps/color/kernels/color.m) for equal dimensions.
A permissive memory model can return correct pixels for those bursts.
This increment preserves that path. Both full MobileNetV3 replays below
passed with strict checking enabled.

## How to evaluate a change

Use the two [replay inputs](README.md#what-each-comparison-establishes).
Compare the camera resize against the separate PC color and box nodes.
The PIL crop uses a different filter and needs its own logits. Check
the FP32 rewrite before measuring quantization. Agreement on the 64
held-out COCO128 images is a regression metric. ImageNet accuracy
requires a labeled evaluation set.

Profile one layer at a time to find a candidate, then repeat the unprofiled
graph. Profiling drains each operation and changes overlap. The original
live camera took around 70 ms initially and reached about 36 ms before
the lane-map work. The replay excludes live capture, display and model
download. Report these scopes separately. A useful measure of PCORE
activity sums active core clocks over the whole interval before dividing
by four times elapsed clocks. This counts vector issue, including work on
padded lanes. It differs from useful MACs divided by peak MACs.

Depthwise layers have few products per output and little opportunity
to hide the halo, PACK32 and store. Check the physical thread count and
filter reuse before adding arithmetic. For short 1×1 layers, amortize
dispatch with exact input pairs and replicated tails. Changing the
active core count underneath the other HART caused missing lanes on
88-output projections. A yield can overlap two issuers but cannot
protect an output from register reuse. The earlier eight-core gate
case needed a drain between groups. A resident 48-input pointwise
experiment reduced traffic yet slowed the complete job. See the
[discarded variants](../../apps/cnn/OPTIMIZATION.md#experiments-that-did-not-improve-the-full-graph).
This update makes no ALU or 4×4 scheduling changes.

## Four-core regression record

For the default 100 MHz configuration, see the
[Gen1 replay results](../../apps/cnn/OPTIMIZATION.md#four-core-replay-at-100-mhz).
The [Programmer’s Guide](../../../Documentation/ztachip_programmer_guide.md#254-fpu-result-remapping)
shows the four commands in the RGB batch. The
[VisionAI example](../../../Documentation/visionai_programmer_guide.md#3142-build-the-camera-graph)
uses the same 420×420 crop as the camera test.

### Earlier 125 MHz run

A VS Code task harness ran the ZTA Control generation command under
Python 3.10 and 3.12. Each rebuilt a
2,729,985-byte ZUF from the pinned ONNX model and calibration inputs.
Both outputs matched the saved fast model and the TFTP copy byte for
byte. The SHA-256 for this build is recorded below.

```text
00478bced7b49a1005e29bf37f0fe9c704dfc0a17d0c4b736156bc34429c6501
```

The C++ reference selected class 282, tiger cat, on both inputs derived
from `SW/sim_pc/camera.bmp`. The PC demo using its normal application
entry point also selected 282. On the second bundled image the FP32 and
INT8 winners differ. Keep the [comparison table](README.md#what-each-comparison-establishes)
with any accuracy claims.

The following results use the actual Gen1 SoC in GHDL and Verilator with
four PCOREs, two FPU lanes, 125 MHz and strict AXI checks. The same
simulator ran the prior patch and this increment. Their two submission
traces were byte-identical. The timers start after setup and stop before
validation. Divide clocks by 125,000 for milliseconds.

| Input | Clocks through top five | Time | Checked against PC |
| --- | ---: | ---: | --- |
| 224×224 planar RGB | 3,736,236 | 29.890 ms | 1,000 signed logits and winner |
| 640×480 interleaved RGB | 4,057,748 | 32.462 ms | 150,528 resize bytes, 1,000 signed logits and winner |

Together the replays completed 167 jobs and matched 4,252,304 enabled AXI
write bytes and their strobes. Each frame submitted 228 four-command
batches for the RGB stem and three separate program commands. In each
frame the three RGB submissions and the two early 1×1 submissions used
2,855 DP pushes and had zero dry or quiet clocks inside their bodies.

An empty primary FIFO can coexist with valid issue slots or an active
operation. In [the trace checker](../../../tools/verilator/fpu_check.svh),
a dry clock has no pending issue. A quiet clock additionally has no
monitored work in flight. Empty pops are fatal. Measure idle time between
pushes inside a job separately from setup and the interval between jobs.

| Job body | Planar quiet clocks | Camera quiet clocks |
| --- | ---: | ---: |
| Fused crop and resize | Not run | 1,331 |
| Input RGB pack | 853 | 883 |
| All 79 graph operations after pack | 45 | 192 |

All graph-body quiet clocks occurred just before the first padded input
of operation 015, a stride-two 5×5 depthwise layer. The trace points to
LOG_ID 9225, the first halo transfer to `$xd` in `cnn_dw.m`. There were
464 dry clocks on the planar path and 569 on the camera path over the
graph bodies. No empty pop occurred. Avoid describing the full graph as
free of dispatch gaps. Use the [trace commands](../../apps/cnn/OPTIMIZATION.md#reproduce-the-checks)
to compare the same scopes after any scheduling change.

The standard CNN test independently checks all 36 ordered pairs formed
by four maps, ordinary INT16 and FP32 across lengths 1 through 16 and
two bundles. It also covers both issuers, odd tails, dependent commands and replacement
of a live table. The GHDL test checks the additional SCATTER delay on
each VM. Neither test needs a ZUF or a server.

### Build and debugging notes

* Inspect the 16 KiB TCM link report after changing hot loops. In this
  build the default FPGA demo used 16,148 bytes and the combined test
  ELF used 16,196. The per-function 1,920-byte stack check in
  [SW/makefile](../../makefile) leaves space for context switches.
  Audit nested calls separately because this check is per function.
* Use the trace ID to find the matching generated macro. Header comments
  move source lines. Rebuild the compiler outputs and ELF together.
  Edit the original `.m` and `.p` files. The exported PCORE images were
  unchanged after documenting these kernels.
* A 4 KiB aligned allocation can contain a misaligned tile. Check base,
  row pitch, plane offset, start and step before widening an inner range.
  The camera crop starts 330 bytes into each source row and advances
  90 interleaved bytes per horizontal tile. The aligned load includes
  a prefix and needs a valid right margin.
* Use `node --test tools/vscode/test/models.test.js` for the Model tab
  and `make -C SW/models/mobilenetv3 check` for the converter, board
  client with a simulated peer, and PC reference. No physical Ethernet
  connection, live camera or FPGA synthesis is part of the RTL replay.
