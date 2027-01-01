# Two HARTs, one vector addition

Add two signed INT16 vectors, element by element. The arithmetic is one line.

```cpp
z[i] = x[i] + y[i];
```

Each sum needs two reads and one write. The useful question is whether one
HART can keep AXI moving while the other HART computes. This example measures
both activities in Verilator.

## 1. Run it

With the [Verilator tools](../../../../tools/verilator/README.md#setup) installed, run this from
the ztachip root. The default configuration is Gen1.

```sh
make verify TEST_KERNEL=simple
```

For the AXI saturation demonstration, give the simulated memory interface
more bandwidth. The AXI data channels stay at 128 bits and use the
[configured main clock](../../../../tools/verilator/README.md#main-clock).
The examples below were measured at 125 MHz.

```sh
make verify TEST_KERNEL=simple DDR="--profile gen1 --ddr-mt 1600 --ddr-width 64 --strict-axi"
```

Both commands run the same firmware. The example below shows a previous run on Verilator
4.028 and RV32 GCC 13.2. Timing can vary with the build and memory settings.

```text
PCORE starts by HART (VM)   0 1 0 1 0 1 0 1 0 1
AXI vector data   5397/5661 cycles (95.3% active)
AXI read 90.4%   write 45.2%   simultaneous 40.3%
Longest full-rate AXI runs   read 943   write 256   both 256 cycles
AXI vector payload   122880 bytes   2.71 GB/s at 125 MHz
Vector-add efficiency   90.4% of the ideal 2-read, 1-write rate
HART 0 compute with HART 1 AXI data   406/415 cycles
HART 1 compute with HART 0 AXI data   330/415 cycles
PASS simple, 20480 INT16 sums checked
```

![Measured PCORE and AXI activity for Gen1 and the AXI stress test](axi-timeline.svg)

Read the chart vertically. In the lower run, HART 0 computes block 0 at
cycles 544–626 while AXI reads the next block for HART 1. The outlined
interval shows **both AXI channels saturated for 256 consecutive clocks**.
Each clock carries 16 bytes in and 16 bytes out.

The 95.3% figure counts cycles carrying **at least one** vector data beat.
The 40.3% figure counts cycles carrying **both**. Each channel can accept
one beat per clock. The two percentages describe different measurements.

### View the timeline from your run

Each run generates an SVG under `tools/verilator/build/simple/`. Open
`axi-x32.svg` for Gen1 and `axi-x64.svg` for the stress test in a browser.
The filename records the simulated memory width. Both AXI data channels are
128 bits wide. A rerun replaces the chart of the same width. The raw `axi.csv`
and its settings file `axi.csv.json` hold the most recent simulation.

A Gen1 run of `simple` measured 6,086 active cycles out of 7,387, or 82.4%.
Both channels moved data for up to 98 consecutive clocks. The 122,880 useful
bytes divided by the duration of that window give 2.08 GB/s at 125 MHz.
Two reads per write limit vector addition to 3 GB/s at this clock. The checker
uses the actual configured clock to report bandwidth and the busier channel to
calculate the fraction of this workload limit.

## 2. Read the two kernel files

[vector_add.p](../kernels/vector_add.p) contains the arithmetic. A `vint16` holds
eight signed elements. `_VMASK = -1` enables every lane. Each thread adds
four groups of eight, so the four statements are four consecutive pieces
of the same two input vectors.

[vector_add.m](../kernels/vector_add.m) moves the data and launches the PCOREs. One
block uses 4 PCOREs × 16 threads × 4 groups × 8 lanes = **2,048 elements**.
One input block occupies 4 KiB. The arrays are page aligned so every block
fits within one AXI address boundary.

`ztaDualHartExecute(add_blocks, &buf)` runs the same function in two
cooperative software threads. Each submits commands to its own tensor
hardware thread, or t-thread. GDB labels these contexts VM 0 and VM 1.
They have separate PCORE register spaces.

| HART | Blocks in order | First input range |
| --- | --- | --- |
| 0 | 0, 2, 4, 6, 8 | 0–2,047 |
| 1 | 1, 3, 5, 7, 9 | 2,048–4,095 |

Follow one iteration of `add_blocks`.

1. Load a block of `x` and `y`. The transfer operator `<=` copies from right
   to left. Each `[:]` selects an entire dimension. Both ends of
   `[first:last]` are included.
2. Queue `EXE_LOCKSTEP(vadd::add, NUM_PCORE)`. The accelerator can finish
   earlier commands while the RISC-V submits more work.
3. Call `ztaTaskYield()` immediately. The other HART can submit transfers
   using its own registers before this HART requests its result.
4. Resume after the yield, queue the store of `z` and advance by two blocks.

After both HARTs finish submitting commands, `ztaJobDone(job)` queues a
completion notification. [test.cpp](test.cpp) waits for it. The test uses
`DEBUG=no` so optimized RISC-V code can keep the command
queue supplied. Compiler symbols remain available to GDB.

## 3. Inspect the result

```sh
make sim TEST_KERNEL=simple
```

The simulator runs through the entire loop without breakpoint delays. GDB
stops at `vector_add_done`, runs the checks and leaves the prompt open.
Compare the first eight lanes in HART 0's last block with the output array.

```gdb
zta print vadd::x[0]
zta print vadd::y[0]
zta print vadd::z[0]
p data.z[16384]@8
zta vm 1
zta print vadd::z[0]
p data.z[18432]@8
zta log
detach
quit
```

HART 0's last block is 8, starting at 8 × 2,048 = 16,384. Its first sum
is 6,144 + 1,000 = 7,144. HART 1's last block is 9, starting at 18,432.
In `zta log`, follow the VM column on **PCORE started** rows.

## 4. Check an AI-generated change

An agent can run `make verify TEST_KERNEL=simple` without an IDE. Make returns
a nonzero status for a wrong sum, missing HART turn, invalid vector transfer
or missing compute/transfer overlap. To test the checker in a disposable
checkout, change one `+` to `-` in `SW/apps/simple/kernels/vector_add.p`.
Run the same command again and confirm that verification fails.

### Where the numbers come from

[test.cpp](test.cpp) creates the signed inputs at compile time and fills
the output with a sentinel. [check.py](check.py) computes the expected sums
on the host. It reads PCORE events from the hardware trace and AXI handshakes
from `tools/verilator/build/simple/axi.csv`. A trace row represents an
accepted R or W beat with VALID and READY high. The measurement covers the
first through last data beat for the three arrays. It excludes debugger
inspection, code fetches and setup traffic. The checker uses the block's
address to identify its HART and counts overlap with the peer's execution.

The Verilator example’s GDB setup selects compact capture when the target
supports DP first-write or legacy end markers. This keeps all ten blocks in the 127-record trace
by skipping rows that only change memory busy state. The checker verifies
the first accepted write of each transfer on the new hardware, plus all sums and HART turns.
Use a normal debug launch after reset for full memory utilization profiles.
Keep source changes in this folder. The generated files under
`tools/verilator/build/` are temporary.

### Working code references

See [test_dma.m](../../../../SW/apps/dma/kernels/test_dma.m) for INT16
transfers, [fcn.m](../../../../SW/apps/nn/kernels/fcn.m) for even and odd
batches, and [conv.m](../../../../SW/apps/nn/kernels/conv.m) with
[conv.p](../../../../SW/apps/nn/kernels/conv.p) for the add and yield.
The [Programmer's Guide](../../../../Documentation/ztachip_programmer_guide.md)
explains the two HART calls in sections 2.6.2–2.6.3 and dual tensor threads
in section 6.2.
