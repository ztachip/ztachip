# How to read and tune the YOLOv10n kernels

Start with [the measured layer list](gen1-320.csv). Match a layer ID to its
shape, then follow `GraphNodeCNN::Execute` into the dispatcher in
[kernels/cnn.m](kernels/cnn.m). The `.m` source schedules transfers and
arithmetic. The matching `.p` source defines work within one PCORE thread.
Never edit generated `.m.c`, `.m.h` or `.p.img` files.

## What the timings mean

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
4. Store the prior tile through the SPU before reusing its temporary registers. Drain the final pending tile and issue the completion barrier before the graph reuses memory.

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
