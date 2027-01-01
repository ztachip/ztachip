# How to read and tune the Gen1 CNN kernels

For detection start with [the measured YOLOv10n layer list](gen1-320.csv). Match a layer ID to its
shape, then follow `GraphNodeCNN::Execute` into the dispatcher in
[kernels/cnn.m](kernels/cnn.m). The `.m` source schedules transfers and
arithmetic. The matching `.p` source defines work within one PCORE thread.
Never edit generated `.m.c`, `.m.h` or `.p.img` files.

For the current four-core configuration, see the [100 MHz replay](#four-core-replay-at-100-mhz).
The earlier 125 MHz measurements record the clock used for each experiment.

## Packed dense 3×3 on the Gen1 FPU

The 320×320 YOLOv10n graph contains 28 dense 3×3 convolutions. All of
them now issue `REMAP(0) FPU.V.MAC`. This includes the RGB input, grouped
output channels, streamed filters, both strides and the 9+1 row split at
width 10. The kernel selects the path by filter layout, stride and shape.
It has no model names or layer numbers in its dispatch. The four packed
depthwise convolutions still use their original PCORE path. The
convolution weight format, ALU, spatial tile selection and RTL are
unchanged. A Gen1 board with the lane-SPU and SCATTER fixes only needs
the rebuilt firmware.

### Register and memory lifetimes

1. Both HARTs prepare transfer descriptors. HART 0 uploads the existing
   table bundle on every invocation through `ztaInitFpuStream`. A repeated
   program address or even a repeated bundle address does not prove that
   the table is current. The 2,048-byte result area is free at entry.
   It holds up to four 512-byte maps before any output is live.
2. Each HART has 16 KiB of SCRATCH. The largest tile has 1,024 INT32
   sums, 1,024 FP32 scales and 1,024 FP32 biases. Those 12 KiB never
   overlap the map staging area. Load scale and bias directly once per
   output group, outside the TCM loop body. Reserve reusable transfer
   descriptors for weights, inputs and the byte store. The CNN test ELF
   uses 16,100 of 16,384 TCM bytes, down from 16,196 in the baseline.
3. [cnn.p](kernels/cnn.p) keeps full signed sums across taps and emits
   low and high halves. [cnn.m](kernels/cnn.m) uses PACK32 in the same
   order as the coefficient expansion. For a narrow 3×10 tile use 15
   active paired threads and retain the physical pitch of 16. The store
   skips the unused pair. Changing the pitch would shift the next core.
4. The FPU applies scale, bias and one map, then writes signed bytes.
   Start the next accumulation while the previous result remains in
   SCRATCH. The same-VM dependency orders the read of the sums. Issue
   the previous byte store before the next mapped MAC can reuse those
   bytes. The final pass only stores. Bound it by the exclusive row end
   for this HART and this submission. There is no INT16 reload or second
   mapping in the PCORE store.
5. The three RGB input maps belong to the separate classifier pack
   kernel. The detector stem has one output map. The classifier stem
   still issues four commands in one DP launch. Both use two vertically
   adjacent outputs, so the row loop precedes the replica and thread
   loops. Other paired filters gather adjacent spatial samples. In
   both cases the last two loops concatenate eight lanes per group into
   a contiguous NHWC pixel.

### Gen1 detector measurements

Both firmware builds used the same four-PCORE, two-lane RTL, Gen1 DDR
model and 125 MHz timer. The baseline is the full MobileNetV3 TFTP
update on fdeb8097. This is a single profiled replay per build. The
timer starts with the same already resized planar RGB input. It covers
pack, 131 operators and decode, including profile drains. It excludes
TFTP, capture, resize, display and the subsequent CPU checks. The
detector took 32,128,976 clocks before and 31,832,274 after, or
257.032 and 254.658 ms. The saving was 2.374 ms (0.92%).

These timings group the 28 dense convolutions by tensor shape. Each
row sums the intervals ending at the hardware indications of all its
slices, starting at the preceding indication. They include the CPU
submission gap. The GDB profile samples at software boundaries, so
individual profile slots can differ slightly. Summing the 28 GDB slots
gives 18,395,325 and 18,134,195 clocks (147.163 and 145.074 ms).
Each side in the table stands for both spatial dimensions. Counts refer to FPU commands,
not individual products.

| ZUF operations | Side × input channels → side × output channels | Stride | Slices | Mapped MACs | Before, µs | After, µs |
|---|---|---:|---:|---:|---:|---:|
| 000 | 320×3 → 160×16 | 2 | 4 | 400 | 4,721.448 | 3,875.936 |
| 001 | 160×16 → 80×32 | 2 | 2 | 200 | 8,460.224 | 8,252.264 |
| 005, 006 | 80×16 → 80×16 | 1 | 4 | 200 | 8,694.456 | 8,482.280 |
| 010 | 80×32 → 40×64 | 2 | 2 | 100 | 8,095.912 | 7,994.200 |
| 014, 015, 017, 018, 080, 081 | 40×32 → 40×32 | 1 | 6 | 300 | 24,254.048 | 23,940.056 |
| 027, 028, 030, 031, 071, 072, 089, 090, 116 | 20×64 → 20×64 | 1 | 18 | 270 | 36,040.152 | 35,853.408 |
| 040, 041 | 10×128 → 10×128 | 1 | 4 | 32 | 8,767.200 | 8,764.128 |
| 084 | 40×64 → 20×64 | 2 | 2 | 30 | 4,022.424 | 4,005.512 |
| 107, 108 | 40×64 → 40×64 | 1 | 6 | 200 | 31,257.432 | 31,059.584 |
| 115 | 20×128 → 20×64 | 1 | 2 | 30 | 7,717.304 | 7,693.616 |
| 123 | 10×256 → 10×64 | 1 | 2 | 8 | 4,342.832 | 4,341.560 |
| 124 | 10×64 → 10×64 | 1 | 2 | 8 | 1,211.192 | 1,215.264 |
| **All 28** | | | **54** | **1,778** | **147,584.624** | **145,477.808** |

The 28 layers saved 263,352 clocks (1.43%). Removing the reload helped
the RGB stem most, with a 17.91% reduction. In the large reductions
the map was already mostly hidden by PCORE work. Operation 124 took
509 extra clocks (4.072 µs). Stream startup still matters on a small
tensor with only eight tiles.

- The 54 dense submissions issued 46,153 DP pushes, down from 47,877.
  Each of the 1,778 mapped MACs saved a reload. Each submission added
  one table launch. The four-map classifier batches still end in tag
  7 and use one DP entry each.
- Within those 54 submissions, after the first module transfer and
  before completion, the DP had 48,843 dry clocks. There were 11,662
  quiet clocks (93.296 µs), all through the first RGB or tap MAC push
  in each submission. After that first MAC there were 7,413 dry clocks
  but zero quiet clocks over 45,170 pushes. The trace counts a dry
  issue queue even while an engine is working. The quiet count also
  requires idle engines. The baseline had zero quiet clocks in those
  dense intervals. Do not extend the steady-state result to setup,
  between-job gaps or the rest of the graph.
- All 8,041,992 enabled DDR write bytes and strobes matched the baseline
  over 170 detector jobs. The independent packed input and layer
  comparison covered 7,974,400 bytes, including 1,753,600 bytes from
  the 28 dense layers. The target compared all 302,400 signed head
  bytes. The pre-existing mathematical-reference difference first
  reaches head 0 at byte 62,250 (PC −67, Gen1 −66) on both builds.
- Both MobileNetV3-Small inputs matched all 79 operator outputs. The
  checker compared 1,909,768 bytes including pack per input. Both sets
  of 1,000 logits and all 150,528 camera resize bytes matched. The AXI
  comparison covered 4,252,304 bytes in 167 jobs. The planar time was
  3,736,216 clocks (29.890 ms), and the camera input took 4,057,293
  clocks (32.458 ms). These differ by just 20 and 455 clocks from the
  previous firmware.

### Four-core replay at 100 MHz

The Gen1 run used four PCOREs, two FPU lanes, DDR3-800 ×32, strict AXI
checks and the FPU pipeline assertions. The [simulator](../../../tools/verilator/README.md#main-clock)
read `main_clock_c` from VHDL. For comparison, the simulator at `c6667a2`
needed `--soc-mhz 100` to set the same memory timing ratio. Both builds
ran the same generated ZUFs and inputs.

| Timed interval | Cycles | ms at 100 MHz |
| --- | ---: | ---: |
| MobileNetV3-Small, 224×224 planar input through top five | 3,688,002 | 36.880 |
| MobileNetV3-Small, 640×480 frame with crop, split and resize through top five | 4,009,093 | 40.091 |
| YOLOv10n, 320×320 planar input through decode, profiled | 31,773,558 | 317.736 |

Use the target timer around the graph. Boot, TFTP, live capture, display
and output comparisons are outside the interval. Profiling drains each
detector slice. The 28 dense 3×3 layers accounted for 18,111,208 profile
cycles across 54 submissions and issued 1,778 mapped MACs. Use the
[Gen1 attention reference](#cross-checking-the-detector) for the six
head comparisons. It reproduces the intermediate precision of this
target. The mathematical reference retains higher precision.

The [trace monitor](../../../tools/verilator/fpu_check.svh) counts a dry
cycle when the DP has no pending issue. A quiet cycle also requires
the monitored engines to be idle. Count between pushes inside each
submission and exclude its completion command.

- On MobileNetV3, all 228 RGB groups per frame issued four FPU commands
  through one DP entry each. The five submissions for operators 000,
  006 and 007 used 2,855 pushes per frame with zero dry or quiet cycles
  in their bodies. Across all 79 operators after packing, the planar
  run had 440 dry cycles, including 32 quiet cycles before a padded
  depthwise input transfer (`cnn_dw.m`, tag 9225). The camera run had
  322 dry and zero quiet cycles in the same interval. Packing and
  resizing had separate gaps.
- On YOLOv10n, the 54 dense submissions used 46,153 DP pushes. After
  the first module transfer, their bodies had 48,188 dry cycles,
  including 11,553 quiet cycles. All the quiet cycles occurred by the
  first RGB or tap MAC push of each submission. The following 45,170
  pushes had 7,491 dry and zero quiet cycles. Work was still in flight
  during those dry cycles.

### Reproduce the tensor checks

Use the two default model exports. The standalone test uses a small
[table of dimensions](test/shapes.inc) without embedding either ZUF.
`check-shapes` compares it to both generated files. The last column of
each entry lists every zero-based operation that uses it. Repeated
shapes share a standalone test only when the kernel, input widths,
output shape, stride, filter, branch offset and map count agree. All
repeated operations run separately in the model replays.

From the repository root, using the simulator and converter prerequisites
in the [classifier guide](../../models/mobilenetv3/README.md), run

```sh
make -C SW/models build MODEL=yolov10 SIZE=320
make -C SW/models build MODEL=mobilenetv3
make -C SW/models/yolov10 check-shapes
make -C tools/verilator clean
export VERILATOR='verilator -DZTA_CHECK_FPU -DZTA_CNN_TRACE'
make verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'

py=build/cnn-py$(python3 -c 'import sys; print("%d.%d" % sys.version_info[:2])')/bin/python
for model in yolov10 mobilenetv3
do
    dir=build/$model-replay
    make -C SW/models/$model replay >"build/$model.log" 2>&1 || exit 1
    cp tools/verilator/build/cnn.trace "$dir/cnn.trace"
    "$py" SW/models/tools/cnn/check_rtl_tensors.py "$dir" "$dir/cnn.trace" || exit 1
    python3 tools/verilator/cnn_trace.py "$dir/cnn.trace" >"$dir/jobs.csv"
done
"$py" SW/models/tools/cnn/rtl_profile.py build/yolov10-replay/model.zuf \
    build/yolov10.log >build/yolov10-replay/profile.csv
```

The optional simulator ELFs read local binary fixtures through the
test-only file provider. They leave the normal TFTP and embedded
filesystems untouched. For a changed model review the new graph before
regenerating the dimension list with `kernel_shapes.py YOLO.ZUF MOBILE.ZUF --write`.
The checker deliberately pins the two graph sizes. A different resolution
or operator count needs a separate review of buffer sizes and dispatch.

The [PC probe](test/pc/tensors.h) records each tensor before its arena
space is recycled. The [trace checker](../../models/tools/cnn/check_rtl_tensors.py)
gets the arena base from the input pack, uses ZUF offsets for every
subsequent output and checks enabled write bytes at actual hardware
completions. It rejects holes, repeated output writes, a partial trace
and unexpected map commands in any dense detector slice. It also checks
the three class scans and the classifier's resized camera frame. Enable
both Verilator defines before rebuilding the simulator. Save each trace
before launching the next test.

The two detector builds and the classifier passed the strict AXI replay.
The offline checks used the same traces as those successful runs. To
separate software-test runtime from model timing, the standalone checks
were run in groups. The 155 dimension-sweep submissions and the five
full-size pack and class scan submissions passed with output guards.
The 132 submissions in the signed-data group also passed, including
the ordered FPU mode transitions, 12 depthwise cases, 9+1 split and
10×10 attention fixture. The standalone total is 292 submissions.
A normal `TEST_KERNEL=cnn` build runs the groups together.

The convolution oracle is [ref_cnn_conv](reference/cnn_ref.cpp).
Other operators use `cnn::Model::cpu`, the PC adapter or independent
scalar checks. A test-only attention calculation in
[yolo_check.cpp](test/pc/yolo_check.cpp) reproduces Gen1's FP32
polynomial, truncation, reciprocal seed and three refinements. This
runs only with `--replay`. The ordinary PC detector retains the
mathematical exponential and division. The known one-code difference
at attention offset 10,906 occurs on both firmware versions and
propagates into the heads. See [the original precision analysis](#cross-checking-the-detector).
No tolerance or saved hardware output is used for the tensor comparison.

## MobileNetV3-Small and the shared kernels

Start with [the two replay inputs](../../models/mobilenetv3/README.md).
A planar 224 × 224 image isolates the classifier. A 640 × 480 interleaved
frame also exercises the centered crop, color split and two-pass box
resize. Each has a separate PC reference. The filters used by PIL and
the camera graph can change probabilities even when the winner agrees.

The [implementation notes](../../models/mobilenetv3/DEVELOPMENT.md)
connect the schedule below to the current TFTP deployment, SCATTER fix
and four-core replay. The original measurements below retain their
input, build and timing scope for comparison.

### FPU maps on Gen1

These measurements use the GHDL and Verilator SoC simulation, Gen1 DDR,
four PCOREs at 125 MHz and two FPU lanes. The comparison starts from the
four-core RGB schedule below, on top of `fdeb80971f1cb24971703de72b63d8de93a4ae92`.
The archived source tree was `1791f0085355e3a4598db283bd26164820e91cbf`.
The private replay fixture used a MobileNetV3-Small ZUF with SHA-256
`00478bced7b49a1005e29bf37f0fe9c704dfc0a17d0c4b736156bc34429c6501`.
Both columns use the same input and weights. The timers include top-five
decoding and exclude boot, validation, live capture and display. The camera
replay includes the crop, color split and resize. The individual layer
rows use this second replay and the hardware completion indications.

| Scope | PCORE maps, clocks | FPU maps, clocks | PCORE maps, ms | FPU maps, ms |
| --- | ---: | ---: | ---: | ---: |
| 000 RGB 3×3, all three submissions | 351,030 | 270,821 | 2.808 | 2.167 |
| 006 pointwise 16 → 16 | 45,503 | 44,280 | 0.364 | 0.354 |
| 007 pointwise 16 → 72 | 187,623 | 185,090 | 1.501 | 1.481 |
| All pointwise jobs in point.m | 1,995,260 | 1,938,036 | 15.962 | 15.504 |
| All depthwise jobs in cnn_dw.m | 629,768 | 569,587 | 5.038 | 4.557 |
| Model operations after pack | 3,771,165 | 3,573,765 | 30.169 | 28.590 |
| Planar image through decode | 3,938,088 | 3,735,467 | 31.505 | 29.884 |
| Camera frame through decode | 4,261,440 | 4,056,719 | 34.092 | 32.454 |

The model executes the same 9,839,696 nonzero PCORE vector ALU core-cycles
in both versions. Occupancy goes from 65.23% to 68.83%. The RGB command
count is 228 groups of four MACs per frame. Each group takes one DP entry.
The three RGB submissions also issue three separate program commands.
Restarting the operand readers on every four-word row cost more than the
PCORE round trip. Stream consecutive aligned rows only when all input
ranges are below the destination and their pitches match. Overlapping
or short inputs still use ordinary repeat handling.

The five submissions for 000, 006 and 007 went from 4,034 to 2,855 DP
pushes. Their camera replay had 9,556 primary-empty clocks between
pushes and zero dry or quiet clocks. Across all model operations after
pack the planar replay had 338 dry and zero quiet clocks. The camera
replay had 520 dry and 101 quiet clocks, all 101 before the first padded
input of operation 015. A further 30 quiet clocks in each replay belonged
to program setup before the first kernel transfer. Keep the last gap
before completion and the time between submissions separate. The
input stages have their own gaps. Planar pack had 855 quiet clocks,
camera pack had 902 and the camera crop and resize job had 1,349.
These intervals are outside the 79 model operations.

#### Programming the lane SPUs

Pair new firmware with the new RTL. Existing programs using ordinary
FPU instructions can also run on the new hardware. Each lane has its
own copy of the four piecewise-linear maps. The PCORE tables remain
independent. On HART 0, call `ztaInitFpuStream(bundle,stage)` before
the first consumer on either HART. Build the bundle with
`ztaBuildSpuBundle`. Its header counts maps and the payload contains
128 signed slope/intercept pairs per map, in their existing order.
Lend the loader a word-aligned, unused SCRATCH range of 512 bytes per
map. The CNN loops borrow their dead result tile and keep scale, bias
and accumulator storage disjoint. The queued program operation uses
the scalar X reader. Its last registered RAM write must complete before
the next batch consumes the new coefficients.

Write `REMAP(0) FPU.V.MAC(N=n,y=(int8 *)q,x1=(int32 *)x)` with a
literal map ID from 0 through 3. The two-lane byte destination and any
row pitch must be even. N counts elements and R counts additional rows.
The optional stride following an operand is in bytes. An odd last
element uses the write mask to protect the following byte. Each command
retains its own tag through the pipeline. Commas continue the batch and
the final semicolon issues a single DP launch. Ordinary commands bypass
the SPU after the same delay. Use the unmodified PCORE path for kernels
that still need the INT16 result in local registers.

#### Reproduce the checks

When installing the original FPU extension, rebuild hardware, host
compiler and kernels together. The normal CNN
suite includes 36 ordered transitions among four maps, INT16 and FP32,
two different bundles, lengths 1 through 16, repeated tails, guards,
both HARTs, dependent commands and a reload beside queued work.
The optional probes check the four-clock result path on every valid
beat, including bubbles, map changes and ordinary operations. They also
reject a DP pop without a queued instruction and reject SPU programming
while any result or registered SCRATCH write is outstanding.

From a clean checkout with the [model prerequisites](../../models/mobilenetv3/README.md)
installed, run the following from the repository root. When changing
Verilator defines, rebuild its generated files first. The additional
trace flag writes `tools/verilator/build/cnn.trace` on each run.

```sh
make -C tools/verilator clean
export VERILATOR='verilator -DZTA_CHECK_FPU -DZTA_CNN_TRACE'
make -C tools/verilator verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'
make -C SW/models/mobilenetv3 replay REPLAY_DDR='--profile gen1 --strict-axi'
python3 tools/verilator/cnn_trace.py tools/verilator/build/cnn.trace >build/dispatch.csv
```

For the recorded comparison we extracted the archived ZUF and generated
independent PC references for both inputs from `SW/sim_pc/camera.bmp`.
The same RTL ran the original and updated replay ELFs. The original
also ran on the pre-change RTL with identical timers. To check a saved
reference trace, append `--compare path/to/previous.trace` to the Python
command before redirecting the CSV. This compares enabled bytes, strobe
masks, relative beat addresses and write counts within each contiguous
region of each job. The ELF layout can relocate buffers. All 4,252,304
enabled bytes matched over 167 jobs. The functional replay also compares
both sets of 1,000 logits, both winners and all 150,528 resized bytes.

Each CSV row uses DP completion commands to delimit submissions and
hardware indications to delimit elapsed time and DDR writes. Their
positions differ when multiple jobs are queued. Sum `quiet` between
the first kernel transfer and the last push before completion. It
requires an empty FIFO, no staged or outstanding commands and no work
in the execution, transfer or FPU stages. A push clock is excluded.
`setup_quiet`, `final_quiet` and `between_submissions_quiet` report
the other intervals separately. The trace's M records give the clock,
VM, batch size and final three-bit EXE tag. Tag 7 selects map 3 and
tag 0 is an ordinary command.

#### Cross-checking the detector

The 320×320 YOLOv10n regression used the same planar pixels and embedded
weights on both sides. The original and updated firmware produced
identical class, confidence (0.559413791) and normalized corners. The
write traces matched on 8,041,992 enabled bytes and their strobes
over 144 jobs. On the updated simulator the detector took 32,653,763
clocks with the earlier firmware and 32,562,614 clocks with this change.
These runs exclude the camera and resize.

One existing precision difference matters for this image. At offset
10,906 of attention layer 055, the PC reference
uses the system exponential and obtains 26.500021 before rounding and
adding the zero point of 15. The Gen1 FPU obtains 26.499981. Its
`FLOOR` operation clears fractional bits toward zero, including for the
negative arguments in `kernel_llm_exp100`. The polynomial and rounded
weights give a denominator of 780,508 and a numerator of 30,717,980.
The resulting INT8 code is 41 on the original RTL and the new RTL.
The mathematical PC reference gives 42. This single difference changes
the final cat score from 0.5000 on the PC to 0.5594 on the accelerator.

For a separate scalar check, evaluate the polynomial in the order of
`exponent` in llm.m, with separate FP32 multiplies and adds, and use
the three reciprocal refinement steps. All 7,974,400 bytes across
input packing and the 131 layer outputs then match. The ordinary PC
reference remains independent. For a hardware regression compare with
the previous hardware output on the same model and image.

### Four-core RGB and short pointwise convolutions

This earlier comparison predates the dedicated FPU maps.
Use the same Gen1 bitstream, four PCOREs at 125 MHz, two FPU lanes and the
same embedded 224 × 224 ZUF. The FPGA reading before this change was about
40 ms with display enabled. The table uses unprofiled HW-sim replays, with
live capture and display excluded. Each entry through decode includes the
top-five selection. The three layer rows use the camera-input replay.

| Scope | Previous clocks | New clocks | Previous ms | New ms | Previous ALU busy | New ALU busy |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 000, stride-two RGB 3×3 | 598,213 | 351,030 | 4.786 | 2.808 | 36.7% | 62.6% |
| 006, 56×56, 16 → 16 | 68,537 | 45,503 | 0.548 | 0.364 | 43.7% | 67.1% |
| 007, 56×56, 16 → 72 | 320,452 | 187,623 | 2.564 | 1.501 | 42.1% | 72.2% |
| These three layers | 987,202 | 584,156 | 7.898 | 4.673 | 38.9% | 66.0% |
| Other 20 spatial 1×1 layers | 1,789,635 | 1,762,134 | 14.317 | 14.097 | 84.5% | 85.8% |
| All 79 model operations | 4,196,627 | 3,771,165 | 33.573 | 30.169 | 58.6% | 65.2% |
| Planar input through decode | 4,358,071 | 3,938,088 | 34.865 | 31.505 | 56.5% | 62.6% |
| Camera input through decode | 4,680,404 | 4,261,440 | 37.443 | 34.092 | 55.1% | 60.6% |

A 2 ms gain needs 250,000 clocks. The three layers saved 403,046 clocks.
Their all-ALU-idle time fell from 602,882 to 198,620 clocks. Count each
nonzero vector ALU input opcode once per core per clock. Include the
padded lanes and accumulator exports. See [the counter definition](#measure-work-at-the-arithmetic-input).
The paired schedule executes 4,864 more nonzero core-cycles in short
tails. This is a good reason to check elapsed clocks and ALU activity
together. A change in padding can raise the busy percentage by itself.

#### RGB output ordering

In [cnn.p](kernels/cnn.p), each RGB thread already owns everything needed
for two vertically adjacent windows. Clear the sums, process the five-row
strip and export both signed halves in one PCORE launch. On this graph
228 tiles across three slices no longer need separate clear and finish
calls. Other 3×3 convolutions still preserve their sums across tap loads.
The 8,250-byte image now exceeds the old two-page budget. It fits the
same 16 KiB bound used by the other CNN kernels.

In [cnn.m](kernels/cnn.m), yield just after the RGB MAC. Pack the current
tile from x[0..3] while the old scaled result still lives in SCRATCH.
The DP waits for same-VM FPU access to finish before touching SCRATCH.
This earlier experiment reloaded the old INT16 result into x[5..6]
and used LATEST on the store. The current packed path reads the mapped
bytes directly from SCRATCH. See [the current order](#register-and-memory-lifetimes).
The drain pass has a store and no new input, MAC, pack or FPU command.

An isolated three-slice run with the same packed filters and random input
took 413,617 clocks with a second yield after FPU submission and 358,256
without it. Moving the only yield to after the FPU took 572,180. A yield
switches HARTs. It provides no memory fence. Preserve the existing
two-yield policy on streamed non-RGB filters.

#### Pair only a complete 16-input reduction

In [point.p](kernels/point.p), pair16 reduces two consecutive pixels
with the same filter bank. Inputs occupy x[0] and x[1]. After the final
read, x[0..3] hold both signed sums in low/high order. Store the previous
tile from x[5..6]. For a single pixel, store from x[6] so even a 96-input
refill in x[0..5] cannot overwrite it. Pair only when the actual input
channel count is 16 on four cores. A tile of eight packed words can also
describe an incomplete or streamed reduction. The layout of the source
pixels and the rounded filter pitch are independent.

In [point.m](kernels/point.m), the four cores now produce up to 1,024
outputs per tile. Each HART needs 4,096 bytes for sums, 8,192 for FP32
coefficients and 2,048 for INT16 results. This leaves 2,048 bytes per
HART. An eight-core tile already fills the same space with one pixel per
thread. Keep any implicit CONCURRENT workspace away from the coefficients.

Duplicate each core's 256-halfword strip once per pixel slot for both
scale and bias. In PACK32 order the same channel vector repeats for all
threads and both pixels of that core. Expanding twice inside the PCORE
would require eight private vectors alongside the 128 shared weights
and compiler temporaries. That version exceeded register capacity.
Doubling only the PACK32 source length silently corrupted channels 8–15
of 006 and the upper two cores of full groups in 007. Size both sides
of the transfer and the FPU from the same physical result count.

The two layers now issue 50 and 222 MAC launches, down from 98 and 442.
Retarget the scale descriptors for the recurring reload after the
coefficient gather and barrier. This schedules two descriptor writes
while the gather finishes. On a cold standalone test with an explicit
wait after every call, six quiet clocks elapsed before the first input
of 006. Moving the setup ahead of the gather removed those six clocks
but cost 227 quiet clocks before the first coefficient gather of 007 in
a profiled camera frame. Both versions kept the command queue supplied
through the target layers of ordinary frames. Prefer the order that also
avoids the profiled-frame pause. These differences are below 0.002 ms.
Keep the final store and the per-HART pixel bound. The 13×13 test
leaves 156 pixels after the short first row. The two HARTs then have
96 and 60 pixels, exercising both overlap and an unequal drain.

#### Check dispatch and correctness

Measure from each slice's first CNN data transfer through the last command
before the completion indication. Sum intervals between pushes. Check for
invalid pops independently. A primary FIFO empty signal is compatible
with work in either lookahead slot or the registered instruction stages.
For a stricter check, require the push-minus-pop balance, primary occupancy
and staged-valid bits all to be zero on a clock without a push before
calling the queue dry. A quiet clock also requires no pending transfer,
PCORE, FPU or backpressure. See [queue monitoring](#keeping-the-dp-supplied-with-commands).

| Five submissions, 000 × 3, 006 and 007 | Previous | New |
| --- | ---: | ---: |
| DP pushes, including setup and completion | 6,858 | 4,034 |
| Planar clocks without queued or staged work inside the five streams | 173,386 | 0 |
| Camera-input clocks without queued or staged work inside the five streams | 169,182 | 0 |
| Camera-input quiet clocks inside the five streams | 361 | 0 |
| Camera-input raw empty clocks inside the five streams | 324,762 | 13,403 |
| Video clocks without queued or staged work inside the five streams | 169,851 | 0 |
| Video quiet clocks inside the five streams | 394 | 0 |

The scope excludes the gaps between jobs, program and stream uploads,
and the final drain. Other stages such as resize and pack can still
have quiet intervals. Keep profiled frames separate because they
deliberately wait for each operation before proceeding.

To reproduce the accuracy checks, follow the [classifier replay](../../models/mobilenetv3/README.md).
The strict AXI replays compared all 1,000 logits per input and the 150,528
resized camera bytes. A separate four-core run with deterministic signed
input compared all 476,672 output bytes of 000, 006 and 007 against the
previous schedule, including the odd RGB slice boundary. The standalone
[tests](test/test.cpp) also exercise the unpacked fallback, uneven HARTs,
partially active cores and a sentinel past the last output.

The board ELF also ran under simulated video. Its first ordinary
frame printed 34 ms, compared with 38 ms for the previous ELF in the
same harness. With the deliberate per-operation waits, the second
frame took 38.455 ms after the change and 41.569 ms before it. One
camera update occurred in each profiled frame. The five revised
streams still had zero quiet clocks under profiling, though pending
engines ran for 7,794 clocks without another command queued. Startup
and setup gaps are outside that count. The separate video test allowed
the known 4 KiB burst warnings and matched all 1,000 reference logits.
These timings do not establish the new physical-board latency.

A 320 × 320 detector replay exercised the shared code with a single
map in the RGB stem and wider pointwise inputs. The class-15 detection,
score and box matched the previous result. The timed interval fell
from 33,005,906 to 32,102,179 clocks on the same Gen1 HW-sim input.
The model conversion, ZUF data, hardware and FPU lane count are unchanged.

### Four-core depthwise scheduling

#### Exporting depthwise results inside the MAC loop

On Gen1 with four PCOREs, export both halves of the current accumulators in
the same PCORE program that computes them. Keep the previous tile's scaled
INT16 values in shared vectors high in `dw::w`. The old schedule used the
private `x` vectors for both jobs, so the next accumulator export needed a
second PCORE launch. The new schedule removes 513 launches in twelve
submissions. All eleven depthwise layers still execute exactly 1,180,288
nonzero ALU core-cycles on the planar replay. Saving elapsed cycles while
keeping this work fixed explains the increase in ALU busy time.

| Gen1 HW-sim, 125 MHz | Before | After |
| --- | ---: | ---: |
| Planar depthwise cycles | 754,240 | 625,387 |
| Planar clocks with all four ALUs idle in depthwise | 459,168 | 330,315 |
| Depthwise DP commands | 4,443 | 3,930 |
| Planar RGB through top five | 35.898 ms | 34.865 ms |
| Camera RGB through top five, including crop and resize | 38.487 ms | 37.443 ms |
| Depthwise on camera input | 6.038 ms | 4.998 ms |
| Average vector ALU busy in depthwise on camera input | 39.09% | 47.23% |

These are ordinary replays with the same embedded ZUF, two FPU lanes,
and the Gen1 DDR3 timing model. Both passed all 1,000 signed logit checks.
The camera replay also passed all 150,528 resized byte checks. Neither
timer includes hardware capture or HDMI display. Run
`make -C SW/models/mobilenetv3 replay` to repeat the comparison.
The changes apply to [unpacked depthwise](kernels/cnn_dw.m).
The packed depthwise kernel, DSP operations, SPU map and converter are unchanged.

#### What happens to each result

1. The model contains one FP32 scale and one FP32 bias per output channel.
   [The converter](../../models/tools/cnn/quant.py) folds the input zero
   point into the bias. In MobileNetV3 layer 022 a channel uses the same
   pair for 14 × 14 pixels. All 240 channel pairs differ. At group setup,
   `dw::scale` and `dw::bias` expand each group in core, thread, pixel
   and lane order. The two halves of a coefficient travel as INT16 words.
   Retain those bits exactly. The tile loop reuses the expanded SCRATCH
   arrays. It issues no per-pixel coefficient fetch from DDR.
2. The [PCORE program](kernels/cnn_dw.p) writes low and high halves to
   `x[0:1]` and, for a pair, `x[2:3]`. The stride-two 5×5 entries use
   only the first pair. `PACK32` sends complete sums to SCRATCH.
   `FPU.V.MAC` reads INT32 sums and the two coefficient streams, writing
   INT16 arguments for the SPU. The SPU performs the mapped INT8 store.
   Different channels require different pairs even when they share a map.
3. Read the plane calculation in the .m file before changing a tile.
   On 5×5, keep the output plane completely above the taps and halo.
   Pack the new sums before reloading the previous tile. The next DDR
   refill can then proceed while the store reads a different part of w.
   On 3×3 and 7×7, pack after the store. An input footprint can reach the
   output plane. Access to PCORE in the same VM is held during execution
   by `pcore_read_busy` and `pcore_write_busy` in `HW/src/top/ztachip.vhd`.
   `LATEST` on the mapped source waits for the scaled reload. On the
   following late `PACK32`, it waits for the prior register read before
   the next input can overwrite the plane. This second use depends on
   `dp_condition_register_flush_c` covering both reads and writes in
   `HW/src/dp/dp_fetch.vhd`. Recheck it if the hardware changes.
4. Yield after the MAC and, for 3×3 only, after submitting the FPU.
   Keep the extra drain iteration and final job barrier. On both ordinary
   replays, the new depthwise loops had zero clocks without queued or
   staged work and without a new push, between the first transfer and
   the final command before completion. The raw primary FIFO still showed
   11,923 empty clocks on planar input and 11,949 on camera input. Count
   staged work before attributing time to RISC-V. Launch gaps are separate.

#### How much work repeats

For a computed result, SCRATCH sees a 4-byte sum write, 4-byte sum read,
8 bytes of coefficient reads, a 2-byte scaled write and a 2-byte scaled
read. That is 20 logical bytes excluding setup and padding. It is a
traffic count. The buses can operate concurrently. A packed INT8
intermediate would reduce the last two terms by two bytes in total.
The final NHWC store would still be needed.

On an isolated test with all 11 shapes, per-channel signs and bias,
and a wait after every submission, this schedule took 637,564 clocks.
The old schedule took 765,158. All 410,816 output bytes matched. A
temporary timing experiment replacing coefficient reads with scalar
constants, retaining setup, took 620,663 clocks. Simulating a packed
SCRATCH read in place of the PCORE reload and mapped store took 626,501
clocks, with the existing INT16 FPU write still present. These two
experiments deliberately break the arithmetic and belong only in a
private timing build. They do not measure a new FPU. Overlap changes
when either transfer moves, so do not add those savings.

#### Previous schedule with a separate finish launch

The following historical results describe the revision immediately before the output change. It uses
the same ONNX-derived ZUF and Gen1 hardware simulation with four PCOREs,
two FPU lanes, a 125 MHz SoC clock and the Gen1 DDR3 profile. Only the
unpacked [depthwise schedule](kernels/cnn_dw.m) and its [PCORE programs](kernels/cnn_dw.p)
changed. The [packed kernel](kernels/cnn_dwp.m) still handles its original
3 × 3 shapes. All times in this section are simulations.

| Ordinary replay | Earlier cycles | New cycles | Earlier ms | New ms |
| --- | ---: | ---: | ---: | ---: |
| Planar RGB through top five | 4,835,270 | 4,487,244 | 38.682 | 35.898 |
| Interleaved frame through top five | 5,172,221 | 4,810,919 | 41.378 | 38.487 |
| Planar, three DW3×3 layers | 363,291 | 255,989 | 2.906 | 2.048 |
| Planar, eight DW5×5 layers | 739,554 | 498,251 | 5.916 | 3.986 |
| Planar, all eleven depthwise layers | 1,102,845 | 754,240 | 8.823 | 6.034 |

Build with `make -C SW/models/mobilenetv3 replay` for the ordinary
timers. Both inputs passed every one of the 1,000 logit comparisons.
The camera-input test also matched all 150,528 resized bytes. The
timers exclude live capture, display and the comparisons. Do not add
the profiled slice times to reproduce an ordinary frame. Profiling
waits after each submission and changes the overlap.

The embedded four-core firmware also ran with simulated capture and
display. The first ordinary frame displayed 39 ms compared with 41 ms
before. The next profiled frame took 5,334,972 cycles (42.680 ms) compared
with 5,655,214 (45.242 ms), both with one camera update. The new firmware
matched all 1,000 output bytes and retained distinct camera and display
buffers. Only this video test used warning mode for existing 4 KiB
crossings. Both ordinary replays used strict AXI checks.

#### Measure work at the arithmetic input

For a passive Verilator trace sample the registered `mu_opcode_in` of
each of the four vector ALUs immediately before each main rising edge.
Count one busy core-cycle for each nonzero opcode and divide by four
times the number of clocks in the interval. Execution state can stay
busy during control instructions, pipeline fill and drain. This counter
includes ALU setup, copies, accumulation, extraction and padded execution.
It measures instruction issue, without credit for how many lanes were useful.
Use elapsed time and byte-level checks as the acceptance criteria.

Use consecutive DP job completions to divide the unprofiled graph. Map
them in graph order using the calls column in the [earlier profile](gen1-224-fast-sim.csv).
Sum both slices of 001 and keep inter-job gaps in the following interval.
Decode is outside the depthwise windows. This is a wall-clock attribution.
Commands for a following job may already be in the queue.

| Planar trace | Earlier | New |
| --- | ---: | ---: |
| Mean vector ALU busy, DW3×3 | 20.19% | 27.24% |
| Mean vector ALU busy, DW5×5 | 38.12% | 45.23% |
| Mean vector ALU busy, combined | 32.22% | 39.12% |
| Nonzero ALU core-cycles | 1,421,184 | 1,180,288 |
| Clocks with all four ALUs idle | 704,957 | 459,168 |
| Of those, FPU busy or SCRATCH read/write active | 518,099 | 365,378 |
| DP commands in the twelve depthwise submissions | 5,727 | 4,443 |
| Clocks with an accepted AXI read or write beat | 14.68% | 22.77% |

The largest old wait was a scaled-output reload or fence held by
an FPU dependency. In 295,244 clocks with all four ALUs idle the selected DP command
had an FPU wait asserted. This fell to 32,313. A separate 147,388
clocks, now 122,427, had an FPU command waiting on the SCRATCH
transfer condition. Classify simultaneous conditions once, checking
the FPU dependency first. An asserted condition can hide other work.
The counts cannot be converted directly into a speedup. The remaining
short 9- and 25-tap reductions still have to pay for a halo load,
INT32 export, scale and bias, an INT16 reload and a mapped INT8 store.

Observe both staged slots as well as the primary FIFO. In the new planar
run the primary FIFO was empty for 13,793 clocks inside depthwise
submissions. Only 39 had no staged or queued work and no new push.
They occurred between channel groups of 008 with work pending.
The camera-input run had zero such clocks. Neither run had a fully
quiet cycle from just after the first depthwise transfer command
through the last command before the completion indication. Count
handoffs and setup separately. These contributed 5,635 and 5,751
quiet cycles respectively. Keep the [queue checks](#keeping-the-dp-supplied-with-commands)
when moving descriptor construction or changing HART yield points.

#### Separate external DDR delay from internal movement

AXI activity alone cannot rule out latency stalls. A separate synthetic
test submitted the same 11 shapes, including the two slices of 001,
waiting once per job. All 410,816 signed output bytes matched a direct
integer convolution with per-channel sign, bias and clipping. For a
sensitivity check, make the testbench's queued read and write responses
eligible on the next cycle. Preserve the 128-bit AXI interface, valid/ready
handshakes, burst rules, response order, PCOREs, FPU and SCRATCH timing.
Keep this experiment in a private simulator build.

| Fixed shape test | Gen1 DDR cycles | Immediate responses | Time saved |
| --- | ---: | ---: | ---: |
| Earlier depthwise path | 1,100,033 | 1,081,392 | 1.7% |
| Updated depthwise path | 765,158 | 746,173 | 2.5% |
| Updated 008 alone, 56×56×72 to 28×28×72 | 94,676 | 83,694 | 11.6% |

DDR response time matters most on 008. Its 72-byte pixel pitch leaves
8-byte aligned spans and its stride-two halo has little reuse. The
whole workload has more to gain from overlapping the internal path.
The new planar trace actually accepted 137,057 read beats compared with
127,220 earlier. Extra halo reads can be a good trade when they remove
padded results or keep independent rows in flight. Measure again with
competing video traffic before extrapolating to a different board.

#### Keep these scheduling constraints

1. Each HART uses at most 14,336 bytes in its own half of 32 KiB
   SCRATCH. The eight-core fallback still uses one HART. Prepare both
   sets of transfer descriptors before the shared program upload.
   Alternate groups of 32 channels, or partition one group into row bands.
   The previous schedule yielded after both calculations. Follow the updated yield placement above for the current kernel.
2. Broadcast short groups over independent bands. For the 24-channel
   remainder keep the execution width constant while two HARTs interleave.
   Export exactly three cores. Using different execution widths produced
   wrong bytes even though each transfer looked in bounds.
3. Use 14 active threads for complete seven-column planes, or two rows
   of 14 columns for the 5×5 stride-one case. Carry the same thread
   count through both coefficients, the two halves of every sum and
   the FPU vector. Keep the old 5×6 and 8×4 layouts for other shapes.
4. The previous schedule preserved both accumulators while storing the prior tile from private vectors. The current store uses a shared plane.
   Put `LATEST` on the PCORE source of the mapped
   store. It waits for the reload in this VM without a global barrier
   per tile. Keep the final job barrier in [cnn.m](kernels/cnn.m).
   Splitting scale work into many repeated eight-element FPU commands
   took about 1.97 million cycles in the focused test. One contiguous
   FPU command per tile worked better.
5. Run the [depthwise tests](test/test.cpp) with nonzero padding,
   a six-row cut, short channel tails and untouched-output guards.
   Then run both complete inputs. A stable top label can conceal
   errors in the intermediate tensors.

### Earlier camera and classifier optimizations

The remaining four- and eight-core tables in this section describe the
release before the four-core depthwise update. Retain them when comparing
the earlier changes to the original model.

Use the same 224 × 224 model for both columns. All 56,510,400 logical
convolution MACs remain. Gen1 runs four eight-lane cores at 125 MHz.
These measurements use the Gen1 Verilator DDR model. The physical
[board sample](#gen1-camera-measurement) below predates these changes.

| Unprofiled replay | Previous cycles | Current cycles | Previous ms | Current ms | Time saved |
| --- | ---: | ---: | ---: | ---: | ---: |
| Planar RGB through top five | 5,887,605 | 4,835,270 | 47.10 | 38.68 | 17.9% |
| Interleaved RGB through top five | 7,370,152 | 5,172,221 | 58.96 | 41.38 | 29.8% |
| Difference between the two runs | 1,482,547 | 336,951 | 11.86 | 2.70 | 77.3% |

The last row estimates preprocessing. The replays have distinct images
and DDR histories. Both timers exclude live camera service, HDMI, startup,
UART and the comparison loops. [The replay](test/replay.cpp) checks all
150,528 output bytes of the fused resize against the two PC nodes, then
checks 1,000 logits per input against the corresponding PC reference.
Both sets of logits matched. Retain the pixel test even when the winners
agree. A bad byte can disappear after the following quantization.

Use the [previous](gen1-224-sim.csv) and [current](gen1-224-fast-sim.csv)
planar profiles for layer attribution. Join on the numeric operation ID.
Profiling drains each slice, so the sums differ from the ordinary replay.

| Profile scope | Previous cycles | Current cycles | Previous effective MAC rate | Current effective MAC rate |
| --- | ---: | ---: | ---: | ---: |
| 54 convolutions including vector projections | 4,664,641 | 4,365,950 | 37.9% | 40.4% |
| 79 model operations | 5,619,246 | 5,015,865 | 31.4% | 35.2% |
| All slots including pack, decode and graph overhead | 5,975,909 | 5,240,147 | 29.6% | 33.7% |

The [definition of effective MAC rate](#interpret-effective-mac-utilization)
uses the same numerator for each row. Eliminating a copy can improve this
rate even when the number of instructions issued to a MAC unit is unchanged.
After tuning, the 22 spatial 1 × 1 layers still take 2,307,053 cycles
(18.46 ms). The 11 depthwise layers take 1,146,129 cycles (9.17 ms).

| Planar profile | Previous cycles | Current cycles | Time saved |
| --- | ---: | ---: | ---: |
| RGB normalization and packing | 185,128 | 65,446 | 64.6% |
| 000, 3 × 3 RGB stem | 852,241 | 617,644 | 27.5% |
| 002, 56 × 56 × 16 average | 164,725 | 14,381 | 91.3% |
| 005, 56 × 56 × 16 gate | 126,828 | 64,005 | 49.5% |
| All ten averages including 002 | 306,075 | 153,955 | 49.7% |
| All nine gates including 005 | 574,128 | 426,159 | 25.8% |

#### Where the time went

1. [RGB crop and resize](../resize/kernels/resize.m) reads the interleaved
   crop directly in the horizontal Q8 filter. Removing the 420 × 420 × 3
   split image saves a 529,200-byte intermediate and its write and reread.
   The byte intermediate for the vertical pass is 420 × 224 × 3. Preserve
   both rounding points. The 30-pixel step changes the byte offset within
   a 16-byte beat. The 112-byte load includes a prefix and up to three
   taps. [CreateCropRGB](../resize/resize.cpp) checks the guard margins,
   tile divisibility and scale. Unsupported layouts use the two-node path.
   A horizontal step of 32 is unsafe even if the last coefficient is zero
   because the worker still reads the third sample. Give every core and
   thread its private skip argument. Testing only the first pixel missed
   bad broadcasts. The coefficient arrays and SPU table share an aligned
   page so the graph no longer depends on the allocator's page offset.
2. [RGB pack](kernels/channel.m) maps each plane during the direct
   SCATTER read. The PCORE worker rearranges normalized vectors in local
   memory. CONCURRENT drains adjacent triplets. Applying CONCURRENT to
   the ingress staged it through scratch and lost the mapping. A ramp
   exposed 0 where the signed value should have been −128.
3. [The stem](kernels/cnn.m) splits the 16 filters over two cores and
   replicates across the other two. Four 32-pixel tiles cover 112
   columns. Clip the last half tile. Apply the four calibration curves
   to four-lane groups during scratch reload. Write one full 16-byte
   output pixel to DDR. Retain the single-map path for the detector.
4. [Narrow averaging](kernels/channel.p) splits pixels over 16 threads
   for 8 to 32 channels and 128 to 4,096 pixels. Sum raw bytes padded
   with zero. At the upper bound each partial fits in INT16, including
   256 copies of −128. Merge in INT32, subtract the input zero point
   times the real pixel count, scale and round once. Both scratch fences
   matter. The 129 × 8 negative fixture caught a missing fence even
   when the complete image passed.
5. [Broadcast gates](kernels/channel.m) give spare cores distinct pixels
   when the factors fit evenly. Preserve the replica order on the way out.
   The SPU clips to INT8 after the sign-aware rounding step. A masked
   rounding experiment returned 15 instead of 14 on the 9 × 16 fixture.
   Keep half-tie, saturation and zero-point tests when moving a clip.

#### Keeping the DP supplied with commands

The software cost of each graph boundary is easy to hide in a layer
profile. An instrumented call waits for completion to charge each slice
to its owner. The ordinary graph needs no such attribution. Measure both
builds, including an ordinary frame with profiling compiled in but inactive.

[GraphNodeCNN::Execute](cnn.cpp) prepares the next accelerator-only job
as soon as the previous job has submitted its commands. The callback at
the end of each built-in job uses `DP_CONDITION_ALL_FLUSH`. The DP cannot
bypass that indication. It orders the previous stores before a subsequent
consumer or arena reuse. Preserve the callback even when no CPU code
needs the result. The graph still polls responses after bounded steps.
Keep the software drain and cache maintenance at CPU handoffs, including
top-five decoding, and at custom operators. The legacy detector retains
its previous scheduling. Never extend the rule to a CPU tensor reader.

The comparison below holds the optimized kernels and image inputs fixed.
Both ordinary runs submitted exactly 31,441 commands on the planar input
and 33,351 on the camera graph. Times include pack and decode. The
previous column here uses the intermediate build with software waits.

| Four-core ordinary run | Wait at each slice | Queued | Reduction in quiet cycles |
| --- | ---: | ---: | ---: |
| Planar | 42.04 ms, 405,661 quiet cycles | 38.68 ms, 10,763 quiet cycles | 97.3% |
| Camera graph | 44.60 ms, 407,539 quiet cycles | 41.38 ms, 14,320 quiet cycles | 96.5% |

The simulator observes pushes, pops, both lookahead slots, registered
valid bits, the primary FIFO, execution, FPU and pending transfers.
A pop without a valid instruction fails the run. Empty primary storage
alone is common during productive work. A quiet cycle has no push, no
unissued work, no monitored engine activity or pending operation and no
queue backpressure. Count from the first command through submission of
the final callback. This omits boot, input validation between graphs and
the final drain. A gap before the first push of the next job counts as
between jobs. Other gaps count inside the job, including setup and fences.

In the ordinary camera graph 501,750 cycles saw raw empty on a cycle
without a push. Only 9,869 between-job and 4,451 within-job cycles passed
all the quiet tests. Together these are 114.56 µs, 0.28% of the graph.
The remaining gaps occur during resize, RGB pack and layers 006–008.
In the video harness the ordinary frame included 22,274 quiet cycles
(178.19 µs). The profiled frame had 438,338, mostly from intentional
measurement waits. The monitor observed no invalid reads. Quiet time can
include deliberate synchronization and video service. The count cannot
identify lost overlap when one engine still runs, or prove zero CPU stalls.

#### Ownership during live display

[DisplayTakeCapture](../../src/soc.cpp) exchanges two detached addresses.
The capture ring has four slots, the display has two and one camera
spare remains. Keep all seven addresses distinct. Hold the newest raw
RGB24 frame on the back canvas. Drain the graph node that consumes it
before drawing. On the next camera event draw the previous results,
present that canvas, then adopt the newly detached frame. The preview
therefore lags by one camera interval. The classifier can start on the
newest clean image without reading text or waiting for another exposure.
Build with `-DZTA_CNN_COPY_DISPLAY` to use the previous display path.
The PC and detection demos retain their original display paths.

The direct path uses [GDI](../gdi/gdi.cpp) to submit glyph addresses and
[a generic tile gather](../color/kernels/color.m) to move RGB24 pixels.
MCORE collects up to 16 tiles into scratch, then writes a strip with
the real row pitch. The display graph queue is available because no
display copy is pending. Fence both sides of scratch access and wait
before presenting the buffer. The CPU still formats the labels and
runs top-five decoding. [The color test](../color/test/test.cpp)
checks the partial strip, margins and two pitches at a page boundary.

#### Four and eight PCOREs at 125 MHz

The [four-core](gen1-224-fast-sim.csv) and [eight-core](pcore8-224-sim.csv)
runs use the same ZUF, clock, DDR3 timing, 128-bit AXI data port and
two-lane FPU. Only the array width changes. Both are RTL simulations.
The eight-core run uses warning mode for AXI 4 KiB crossings. The
four-core graph replay uses strict checking. Compare timings on the
same scope. Never treat the instrumented sum as an ordinary frame.
[Run the two simulations](../../models/mobilenetv3/README.md#eight-core-hardware-simulation).

| Ordinary replay | Four cores | Eight cores | Speedup |
| --- | ---: | ---: | ---: |
| Planar input to top five | 4,835,270 cycles, 38.682 ms | 4,024,384 cycles, 32.195 ms | 1.201× |
| Camera buffer to top five | 5,172,221 cycles, 41.378 ms | 4,340,196 cycles, 34.722 ms | 1.192× |

The camera graph therefore supports 24.17 and 28.80 inferences per second
if its input is always ready. Live camera service, display and inter-frame
gaps are outside those timers. On eight cores the camera replay submitted
21,055 DP commands. The monitor found 5,586 quiet cycles (44.69 µs) in
resize and pack, including the handoff. No further quiet cycles occurred
during submissions 000–078. The four-core replay had 14,320 quiet cycles
over 33,351 commands. This excludes the deliberate per-slice waits in
the profile below. The eight-core graph ran with the same 4 KiB warning
handling throughout. The two ordinary replays together reported 32 such
crossings. Do not infer AXI compliance from the numerical checks.

Both builds reproduced all 150,528 resized bytes and the two sets of
1,000 signed logits. To diagnose the eight-core gate, capture the arena
at each **completed** indication, before any later tensor reuse. The
first 83 submissions are pack, three stem slices, two depthwise slices
and one submission per remaining operation. The camera run adds a resize
submission first. Compare each complete tensor to a dump from the PC
graph on the corresponding input. Use each descriptor's offset relative
to that run's own arena base. The eight-core check matched all 1,759,240
output bytes across the 79 operations on each input after the fence fix.

| Profiled planar interval | Four cores | Eight cores | Four-core effective MAC rate | Eight-core effective MAC rate |
| --- | ---: | ---: | ---: | ---: |
| 54 convolutions and projections | 34.928 ms | 29.426 ms | 40.4% | 24.0% |
| All 79 model operations | 40.127 ms | 33.622 ms | 35.2% | 21.0% |
| Pack through decode, including profiling | 41.921 ms | 35.174 ms | 33.7% | 20.1% |

The peak increases from 32 to 64 MACs per cycle. The 22 spatial 1 × 1
layers fall from 18.46 to 14.31 ms and the eight depthwise 5 × 5 layers
from 6.17 to 4.83 ms. The 16-output RGB stem uses four physical cores
on both builds. It takes 4.94 and 4.93 ms. The last two projections
increase from 0.934 to 1.129 ms together. At four cores their 1,024
and 1,000 outputs split across two 512-output HART tiles. With eight
cores each fits in one 1,024-output tile and the second HART has no
work. The same weights still have to cross the same bus. Measure this
tradeoff before choosing a larger output tile in another GEMV.

Keep three constraints visible when changing the tiling.

1. One spatial result occupies 14 bytes of scratch while the FPU
   reads dot, scale and bias and writes an INT16 value. With two HARTs
   use at most 1,024 live results per HART, either four cores with two
   sums or eight cores with one. Compute the channel step and the
   active mask from the same group size. The eight-core depthwise
   workers use one HART and can use 28,672 bytes of the full 32 KiB.
2. Paired pointwise streams need consistent physical core counts.
   Replicate a group when its size divides the core count. Pad the
   final group when it does not divide and another group is active.
   Clip the store against the logical channel count. Coefficients,
   weights and input tensors stay in their original ZUF layout.
3. A store can outlive the arithmetic which supplied it. On the
   eight-core 14 × 14 × 144 gate the first error appeared at output
   byte 27,936. Pixel 194 channel 0 contained the next group's input
   from pixel 2 channel 128. Just 32 corrupt bytes here changed 817
   of the final 1,000 logits. The predicted label alone missed the
   defect. Fence before the same HART reuses the registers for its
   next group. The [isolated test](test/channel.cpp) reproduced
   `40627936` with 64 instead of 32 without that fence and passed on
   both arrays after the change. Keep this test when adjusting overlap.

The two four-core cells share a tri-state read port. GHDL emits paired
assignments for the nine one-hot fields. In [soc_port.py](../../../tools/verilator/soc_port.py)
resolve just those cell pairs in the generated two-state simulation.
Keep the error for unrelated multiple drivers. No FPGA RTL change is
required for the simulation conversion.

#### Experiments that did not improve the full graph

A resident 48-input block in [point.m](kernels/point.m) reduced filter
reloads but added addressing work. A 240 → 40 submission went from
84,389 to 135,205 cycles. A constant-index experiment changed the first
logit from −66 to −128. Neither variant is enabled. When revisiting
this kernel, compare a complete graph and all logits before counting
saved weight traffic as a gain.

An earlier, discarded two-HART split for [depthwise](kernels/cnn_dw.m) saved
about 11,000 cycles on each 576-channel layer but increased the
28 × 28 × 72 layer from 133,969 to 157,596 cycles. The total gain was
too small to justify the extra scheduling path. Keep both stride values,
wide and narrow maps and the residual consumers in the comparison.

### Original replay measurements

The following numbers document the source that produced the original
board report. They provide a baseline for the changes above.

| Gen1 Verilator, four PCOREs at 125 MHz | Timed cycles | ms |
| --- | ---: | ---: |
| Planar input, pack through top five | 5,887,605 | 47.10 |
| Interleaved frame, crop through top five | 7,370,152 | 58.96 |

Both are single simulated graph runs with bounded submissions. Neither
includes boot, model setup, sensor capture, display or UART. Rebuilds
can shift code placement and DDR timing. Measure the board separately
using the [profiling camera](../../models/mobilenetv3/README.md#gen1-camera-and-uart).
Look at `Vector`, `GlobalAvg`, `Gate` and `DW5x5` in addition to the
usual spatial convolutions. Use the enclosing graph time to judge a
fusion. Reducing MACs alone can increase time if it adds a full DDR pass.

The separate [per-layer simulator profile](gen1-224-sim.csv) sums to
5,975,909 cycles (47.81 ms). Each profiled slice waits for completion.
The 22 spatial 1 × 1 convolutions account for 39.1%, the RGB stem 14.3%,
all 5 × 5 depthwise layers 13.0% and the nine gates 9.6%. The 20 vector
projections account for 5.4%. The last one streams 1,024,000 useful
weight bytes in 74,011 cycles, about 13.84 bytes per cycle on a 16-byte
bus. This ratio is payload divided by elapsed time. It is not a bus
occupancy measurement.

| Profiled operation | Initial cycles | Tuned cycles | Scheduling change |
| --- | ---: | ---: | --- |
| 005, 56 × 56 × 16 gate | 158021 | 126828 | Give alternating 16-pixel tiles to the second HART |
| 007, 16 → 72 pointwise | 424397 | 321917 | Replicate the last eight filters over four groups of pixels |
| 027, 240 → 40 pointwise | 122754 | 84389 | Reuse the same eight-output rule |
| All profiled slots | 6186411 | 5975909 | Same crop, weights and 1,000 output bytes |

### Gen1 camera measurement

[The live board profile](gen1-224-board.csv) records frame 2 on four
PCOREs at 125 MHz. The embedded classifier used `ZTA_MOBILENET_FIRST`
and `ZTA_CNN_PROFILE`. The preceding frame completed in 70 ms and
returned class 400, academic gown. The camera scene has no reference
label. Use the pinned cat images for accuracy regression tests.

The display timer reported 77 ms on the profiled frame. UART reported
76,191 µs by summing the cycle counter intervals. The millisecond timer
ticks on its own boundaries. Profiling also waits after each submission.
Use repeated ordinary frames for throughput. Never treat the difference
between these two frames as a measurement of profiler overhead.

| Timed interval on frame 2 | µs | Share |
| --- | ---: | ---: |
| All 79 model operations | 47,694 | 62.6% |
| Two camera and display updates inside inference | 10,937 | 14.4% |
| Center crop and color split | 7,398 | 9.7% |
| Resize to 224 × 224 | 6,369 | 8.4% |
| Planar RGB pack and input normalization | 1,529 | 2.0% |
| Graph scheduling, polling and gaps | 1,489 | 2.0% |
| RV32 top-five decode | 774 | 1.0% |

The UART summary rounds once per group. Its groups sum to 76,190 µs.
The CSV preserves each individually rounded detail time, totaling
76,189 µs. The 79 numbered rows alone sum to 47,693 µs. Keep the
original 76,191 µs for whole-frame calculations. The `Camera` entry
times work performed while the CNN is running. It does not measure
sensor exposure or the wait for the first available image.

Compare rows 000–078 by ID in both CSVs. These operations took 44.954 ms
in the planar RTL profile and 47.693 ms on the board, a 6.1% increase.
The camera path changes DDR traffic and workload. A timing difference
alone cannot identify the cause. The board spent 24.704 ms in camera
updates, color and resize, or 32.4% of the interval. The combined
1 × 1 layers are the largest model group. The final two vector
projections account for 529 µs of the difference between the two runs.

| Group | Layers | Board µs | Planar RTL µs | Board effective MAC utilization |
| --- | ---: | ---: | ---: | ---: |
| Spatial 1 × 1 | 22 | 19,244 | 18,695 | 54.0% |
| RGB 3 × 3 | 1 | 7,041 | 6,818 | 19.2% |
| Depthwise 5 × 5 | 8 | 6,590 | 6,233 | 22.3% |
| Gate | 9 | 4,747 | 4,593 | — |
| One-pixel projections | 20 | 3,458 | 2,565 | 15.0% |
| Depthwise 3 × 3 | 3 | 3,306 | 3,006 | 12.0% |
| Global average | 10 | 2,655 | 2,449 | — |
| Residual add | 6 | 653 | 595 | — |

The board CSV uses `total_us` for board time. `planar_sim_us` contains
matching simulator rows only. Convolution MACs count useful work.
On this target each microsecond provides 4,000 peak MAC slots.
Across the 54 convolution and vector operations, 56,510,400 logical
MACs over 39,639 µs give **35.6%**. The same numerator over all 79
model operations gives **29.6%**. Across the whole profiled camera
interval it gives **18.5%**. These are time-weighted rates. The PCOREs
also perform useful work that contributes zero convolution MACs.

For a baseline board-to-board comparison with YOLOv10n use 35.6% and 83.5%
for the convolution groups, or 18.5% and 68.2% for the profiled camera
intervals. Keep input size and workload visible. A faster classifier
can have lower utilization because it does much less convolution work.

### Interpret effective MAC utilization

Gen1 has [four PCOREs](../../base/config.h) with [eight vector lanes](../../base/zta.h)
each. One vector MAC per core per cycle gives 32 MACs per cycle or
4 GMAC/s at 125 MHz. The 16 threads hide pipeline latency. B0 and B1
use consecutive instructions. Count one multiply-accumulate as one MAC.

The worked example below uses the original planar profile.
For each convolution count `Hout × Wout × Cout × K² × Cin / groups`,
including the normal border taps. For depthwise, groups equals Cin.
One-pixel projections include the two fully connected layers. Exclude
dummy channels, duplicate threads, FPU scaling, residuals, gates and
pooling from the convolution MAC numerator. Divide the *sum* of MACs
by 32 times the *sum* of measured cycles for the chosen interval.
An arithmetic mean of percentages overweights tiny layers. For the
uninstrumented, planar-input replay the same numerator divided by
`32 × 5,887,605` gives 30.0%.

| Scope in the profiled replay | Logical MACs | Cycles | Effective utilization |
| --- | ---: | ---: | ---: |
| Entire classifier including pack and decode | 56,510,400 | 5,975,909 | 29.6% |
| All 54 convolution layers | 56,510,400 | 4,664,641 | 37.9% |
| Spatial 1 × 1 | 41,558,272 | 2,336,912 | 55.6% |
| RGB 3 × 3 | 5,419,008 | 852,241 | 19.9% |
| Depthwise 3 × 3 | 1,580,544 | 375,772 | 13.1% |
| Depthwise 5 × 5 | 5,880,000 | 779,107 | 23.6% |
| One-pixel projections | 2,072,576 | 320,609 | 20.2% |

Layer 052 reaches 22.65 useful MACs per cycle (70.8%). The graph
also spends 1,311,268 cycles outside convolutions. Transfers, setup,
clipped tiles and waits all count in elapsed time. A hardware counter
or execution trace is needed to measure actual idle cycles.

### Why the detector gets a higher percentage

The 320 × 320 detector has 836,865,600 logical convolution MACs.
Dense 3 × 3 and 1 × 1 layers account for 831,334,400 of them (99.3%).
Using the [historical board totals](#what-the-yolov10n-timings-mean),
those 82 convolution layers including depthwise take 250,570 µs.
Their effective utilization is 83.5%. Counting the full 306,947 µs
camera interval instead gives 68.2%. The preceding table describes the planar
simulation. Use the [live classifier sample](#gen1-camera-measurement)
for the board comparison.

A dense layer can use one input vector for many filters. A depthwise
layer computes only the corresponding channel. The four PCOREs can
still run, yet each tile needs far more traffic per useful MAC.
The two kernels also differ in how many shifts, loads and tail slots
their address patterns need. The classifier's 11 depthwise layers
consume 9.24 ms in simulation and 9.90 ms on the board for 7.46 million
logical MACs.

The last projection is a different limit. At batch one, each of
1,024,000 INT8 weights contributes to one useful MAC. Even a complete
16-byte AXI beat every clock supplies only 16 new weights per cycle
to 32 available MAC lanes. A single streaming pass thus has a 50%
ceiling under these assumptions. The simulated 43.24% is
86.5% of that bandwidth bound. On the live board layer 078 took 889 µs,
which gives 28.8% of peak or 9.22 useful filter bytes per clock. Low MAC utilization alone is insufficient
evidence that a kernel is wasting issue slots.

The original 56 × 56 × 16 average had two threads carrying live data.
[The new reduction](#where-the-time-went) splits pixels across threads.
[Recreate the CSV](../../models/mobilenetv3/README.md#attribute-time-to-layers)
before comparing another build.

### Choose the parallel dimension from the shape

| Work | Gen1 assignment | What to preserve |
| --- | --- | --- |
| Spatial 1 × 1 | A thread computes one pixel and eight adjacent output channels. Share filters across threads. | In [point.m](kernels/point.m) pad the weight pitch to 16. Read the real NHWC pixel pitch and pad the last partial strip in the descriptor. |
| One-pixel 1 × 1 | Each of 64 threads has eight distinct outputs. Broadcast 16 inputs to all threads. | [channel.p](kernels/channel.p) retains 32-bit partial sums across input strips. Group weights by strip offline. A 1,000-class projection fills 512 then 488 lanes. |
| Depthwise 5 × 5 | Stride one uses two outputs per thread. Stride two uses one. | [cnn_dw.m](kernels/cnn_dw.m) has 189 shared vectors. Stride two with an 8 × 4 tile needs 25 + 19 × 11 = 234. A 4 × 4 tile needs 146. The four-core 7 × 2 tile uses 144. |
| Global average | The general path reduces eight channels per thread. Narrow maps split the pixels. | Pad centered sums with the input zero point and raw sums with zero. Round only the complete reduction. |
| Broadcast multiply | Share one gate vector across 16 pixels per replica. | Subtract the gate zero point in INT16. A fully open gate has centered value 255. Using a signed byte reverses its sign. |

[ChannelScratch](kernels/channel.m) uses 7,168 bytes per HART for 512
lanes of INT32 sum, FP32 scale and bias, and INT16 result. The FPU consumes
PACK32 low half first. The other HART can queue transfers while it runs.
Keep `_VMASK` restored on every exit from a masked operation. The gate
fixture checks positive saturation, negative half ties and the two endpoints.

### Keep overlapping HARTs on the same physical cores

In a 28 × 28 × 24 → 88 projection the HARTs own unequal numbers of pixel
tiles. One reached the last three-core group while the other still needed
four cores. The first mismatch was 112 bytes, channels 57–63 of flattened
pixels 384–399. The wrong winning class only appeared many layers later.
Keep four physical cores active. Clip a 24-channel tail after a full
group. For 16 or 8 channels, broadcast weights across two or four sets
of pixels respectively. A 520-output vector exposed the same hazard
with four cores versus one. Test both cases when changing
`ztaTaskYield`, group assignment or the final drain.

To localize discrepancies, compare each output at completion **before**
the allocator reuses its address. On the bundled crop the packed input
and 79 results total 1,909,768 bytes. Comparing the arena only after the
last layer hides early errors. [The regression tests](test/channel.cpp)
use ramps, sparse weights and destination guards to isolate packing
mistakes without requiring a model.

### Preserve the small first-layer responses

The calibration peak in one stem channel was 94.524. Five channels peaked
below 1. A single step near 0.37 lost detail before a depthwise filter
with gain up to 24.57. The [adapter](../../models/tools/cnn/mobilenetv3.py)
groups channels in fours by range, permutes *every* affected filter and
bias, and checks all FP32 logits against the original export. The four
output maps share zero point −64. The next depthwise layer absorbs the
individual scales into its affine coefficients. This costs no reorder
pass on the device. It only works while this depthwise input has no
second consumer. The loader and compiler both check that invariant.

For a new export, measure new ranges. Clipping the largest activations
improved top-five overlap in one experiment but reduced first-choice
agreement. Keep both measures and inspect individual class changes.
HardSigmoid at zero must map to half-open. HardSwish must reach its
zero branch at −3. Check all 4,096 interpolation inputs when adjusting
SPU tables. A single +128 result can wrap to −128 on a low-byte store.

### Check the entire AXI range

An aligned allocation does not imply aligned rows or tiles. The first
pixel of the centered camera crop starts at byte 330 of its RGB row.
A 192-byte load crossed a 4 KiB page. The planar horizontal filter advances by
30 bytes per tile while reading 32. The fused RGB worker advances by
90 bytes and reads an aligned 112-byte strip including the prefix.
Choose the largest power of two dividing the base, pitch, start and
step, and split only the innermost range. In [channel.m](kernels/channel.m)
the test deliberately places the RGB source eight bytes before a page.
Keep `--strict-axi` enabled. A permissive DDR model may return the
expected data for an illegal burst.

For a cross-model check the same 320 × 320 planar cat frame and ZUF
ran on GitHub `fdeb8097` and on the updated code. The original replay
reported 179 page crossings. The updated replay passed strict AXI and
returned the identical class, score and box. Graph time changed from
32,977,780 to 33,164,013 cycles (263.82 to 265.31 ms, about +0.6%).
These are isolated simulator results. Use the following historical
board measurements for the original camera workload.

## What the YOLOv10n timings mean

The function comments refer to **one measured camera frame on Gen1** with
four PCOREs at 125 MHz and the 320 × 320 model. This was the previous packed
attention release, before naming the ZUF. Frame 2 took **306,947 µs** with
zero detections. The preceding display reading was 302 ms. The typical
reported board reading was about 310 ms. Camera service, scheduling and
decoding count toward the frame. Model loading and printing the report do
not. Use a new target sample for the named model.

A comment giving an enclosing board time refers to the entire layer or
operation family in this frame. It includes setup, transfer, computation
and completion. **Do not add times from nested functions or divide by the
number of helpers.** Per-layer rows sum all submitted slices. UART values
are independently rounded. The hardware profile has no separate timings
for offline conversion, PC reference functions or most internal helpers.

| Gen1 operation | Layers | Calls | Total µs | Read first |
| --- | ---: | ---: | ---: | --- |
| Dense 3×3 | 28 | 54 | 154854 | `spatialLoop` and `yconv::pair64` |
| Dense 1×1 | 41 | 41 | 87081 | `pointLoop` and `point::block3` |
| Camera and display | 1 | 9 | 25496 | `vision` in `SW/src/vision_ai.cpp` |
| Depthwise 3×3 | 12 | 12 | 7720 | `cnnPackedDepthwise` and `cnnDepthwise` |
| Concat | 14 | 14 | 5191 | `kernel_cnn_move` |
| Color | 1 | 1 | 5095 | `TimedInput` |
| Resize | 1 | 1 | 4690 | `TimedInput` |
| Attention | 1 | 10 | 3415 | `GraphNodeYolo::Psa::run` and `psaRows` |
| Add | 10 | 10 | 2654 | `yadd::run` |
| Graph and polling | 1 | 179 | 2450 | `GraphNodeCNN::Execute` |
| Decode | 1 | 1 | 2184 | `GraphNodeYolo::Decode` |
| Split | 18 | 18 | 2181 | `kernel_cnn_move` |
| Pack | 1 | 1 | 1585 | `kernel_cnn_pack` |
| Depthwise 7×7 | 1 | 1 | 915 | `dw::seven5` |
| Max pool | 3 | 3 | 911 | `ypool::max5` |
| Upsample | 2 | 2 | 461 | `kernel_cnn_up` |
| Extract V | 1 | 1 | 64 | `GraphNodeYolo::RunCustom` |

## Why each change helped

The following historical comparisons are **Verilator** replays on Gen1 at
125 MHz. Compare within a row. The baselines, layer subsets and scheduling
changed between experiments. Adding their savings would overstate the gain.

| Change | Same workload in that experiment | Measured result |
| --- | --- | --- |
| 4×4 spatial tiles | 20 affected dense 3×3 layers | 240.621 → 174.793 ms |
| Batched 1×1 scaling and overlap | 41 layers | 201.898 → 127.077 ms |
| Batched 3×3 scaling and overlap | 28 layers | 270.299 → 223.434 ms |
| Paired 3×3 bytes | 28 layers | 26.018 ms saved |
| 3×3 reuse | 28 layers | 22.558 ms saved |
| 1×1 reuse | 41 layers | 115.076 → 106.006 ms |
| Selective depthwise packing and wider spatial tiles | 13 layers | 34.928 → 7.937 ms |
| Dual-hart spatial scheduling | 28 layers | 22.312 ms saved |
| Dual-hart pointwise scheduling | 41 layers | 105.969 → 85.726 ms |
| Integer attention and FPU normalization | Complete two-head attention in isolation | 23.262 → 3.163 ms |
| Same attention change in the detector | Pack, 131 operations, decode and scheduling, no live camera or resize | 284.793 → 264.765 ms |

### Dense convolutions

A lane computes one output channel. An INT16 register holds two consecutive
signed input bytes. A B0 MAC uses the low activation and low weight, then
a B1 MAC uses the high pair. This halves the operand storage per channel
and allows more reuse. It still takes two MACs. Fill **both** bytes of
padding with the input zero point. One zero byte would create a border error
for asymmetric quantization.

For layer 000 (7,676 µs), three RGB channels and stride two make a special
case. Reuse the intersecting row of adjacent windows. For layers 005 and
006 (4,660 and 4,650 µs) keep all nine 16-channel taps resident. Split
pixels across pairs of cores when there are only 16 output channels.
In layers 107 and 108 (15,993 and 15,942 µs), reuse each filter vector for
two pixels and partition the 40 rows into three submissions. This bounds
display latency. On 10-wide maps use 15 active threads to cover 30 pixels,
then drain the final row without overwriting a neighbor.

For pointwise layers, flatten spatial positions. Layer 009 (2,720 µs)
uses the exact 48-channel entry. Resident 64-channel blocks fit up to four
banks. At 384 and 512 inputs keep the leading three banks and stream the
rest through the fourth. At 80 outputs the final 16 channels use two pairs
of cores working on distinct pixels.

### The transfer and FPU schedule

1. Build transfer templates on both harts before starting the shared PCORE program and SPU table. Keep the hot issue loop in TCM. A tiny loop change can exceed the 16 KiB budget, so check the link report.
2. Gather FP32 scales and biases in core, thread, pixel and lane order once per output group. Their order must match the subsequent PACK32 gather. Reuse the source registers for weights afterwards.
3. Keep both halves of each INT32 sum intact until PACK32 moves them to SCRATCH. One FPU vector computes per-channel scale and bias. The next PCORE accumulation can proceed while the previous result is scaled.
4. On the current packed dense path, apply the SPU map in the FPU and store the prior byte tile from SCRATCH before reusing that buffer. Drain the final pending tile and issue the completion barrier before the graph reuses memory.

Each hart owns half of SCRATCH. For even groups partition channels, otherwise
split on whole spatial tiles. The widest useful DDR transfer depends on the
common alignment of the base, pitch and valid channel span. A 32-byte span
can take two 128-bit AXI beats. It does not imply a 256-bit bus. Check
actual valid bytes on boundary and tail beats as well as the requested width.

### Depthwise filters and data movement

Packed 4×4 depthwise uses each B0/B1 product for a **different channel**.
Keep separate sums, then rejoin the clipped bytes after the SPU. Four layers
(023, 036, 094 and 118) use this path, totaling 2,523 µs. Other 3×3 layers
took 5,197 µs. For 7×7 and the 80-channel tail, use two neighboring pixels
per thread instead. Reusing the halo and avoiding a pack step won on these
shapes. The 7×7 coefficients stay resident across the spatial loop.

Use MCORE for routing. Split and concat are strided channel spans, while
2× upsample scatters a shared input to four outputs. Apply an SPU map on
the move if quantization changes. Residual addition rounds the two Q15
products once. A separable 5×5 maximum reduces horizontal then vertical
samples. Reuse the otherwise idle attention buffer for the temporary pass
and later for class maxima. The offline lifetime plan must keep all six
detection heads alive until decode.

### Attention

At 320 the 10×10 map has two heads. Each token holds two groups of
`Q32, K32, V64`. A call handles two rows, one per hart. Transpose K once
per head. Center only Q because subtracting the row maximum cancels a
constant key offset. Pad the dot-product tile to 128 columns but compute
the exponential over **100** scores. Pad the rounded weight vector to
104 with four zeros.

Compute `w = round(32767 × exp(score − row_max))` and accumulate
`A = sum(w × V)` and `D = sum(w)` using the **same rounded weights**.
One reciprocal of D serves all 64 channels of a query. This avoids writing
a full float attention matrix to external memory. In the earlier board
profile layer 055 took 24,280 µs. The recorded integer version took 3,415 µs.
The other input sizes retain the BF16 path.

## Regression checklist

1. Compare the same image, model digest, layer ID, shape, stride, clock and DDR settings. Use [the PC checker](../../models/tools/cnn/README.md) to confirm labels, scores and boxes. Inspect pre-decode tensors when a final detection is near threshold.
2. Run `make verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'`. Check byte order, nonzero padding, stale accumulator state, tails, the final drain and destination guards. This exercises synthetic and real-filter fixtures. It does not reproduce the full live camera workload.
3. For FIFO analysis record outstanding commands, ready-path state and engine activity in Verilator. Count cycles with no command available **and** no work in flight inside a job. Report setup drains, between-job waits and actual starvation separately. A raw FIFO-empty transition while PCORE is busy does not prove a stall. The normal functional test alone does not report this counter.
4. On hardware build the [profiling camera](README.md#board-test), capture UART at 115200 baud and press `p` for another sample. Compare multiple frames with the same scene. Keep the ordinary display timer separate from a profiled frame, which drains work to attribute time.
