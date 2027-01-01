# Debug a ztachip kernel in Verilator

Start GDB on a simulated VexRiscv, stop at a real `.m` instruction, inspect the
accelerator, and check the result in DDR. The simulator uses the CPU in
`HW/riscv/xilinx_jtag/riscv.v` and the SoC built from `HW/src`. No JTAG cable,
OpenOCD installation, Scala rebuild or FPGA board is needed for simulation.

## Setup

Run `sudo ./install-toolchain.sh` only for the first ZTACHIP installation on
your Ubuntu x86-64 machine. Skip this step if the tools are already installed.
Rerunning the installer replaces the entire toolchain.
The [installer](../toolchain/README.md) sets up Verilator, GNU Make, Flex, Bison,
Python, a C++17 compiler and the RISC-V compiler and debugger. GHDL ships with this checkout.

Run the commands below from the repository root. The managed toolchain lives under
`/opt/ztachip/current/riscv`. An older installation under `/opt/riscv` is also recognized.
Override it with `RISCV_PATH=/path/to/riscv`. For a different
debugger add `GDB=riscv32-unknown-elf-gdb`. Use `JOBS=2` on a small VM.
The build works in a VirtualBox shared folder without symbolic links.

## Run a standalone kernel

```sh
make list-kernels
make verify TEST_KERNEL=simple
make sim TEST_KERNEL=simple
make run TARGET=verilator TEST_KERNEL=simple
```

Run the commands separately. `verify` compares 20,480 signed sums and
measures AXI activity. `sim` runs the same checks and keeps GDB open.
`run` continuously compares against the reference on the simulated RISC-V,
rotates the LEDs and prints PASS on UART. See the [vector add walkthrough](../../SW/apps/simple/test/README.md)
for the HART schedule, trace and timeline.

The [test guide](../../SW/tests/README.md) explains automatic discovery, flags
and shared references. For example, `make verify TEST_KERNEL=canny` runs
the full Canny comparison. Image and model tests can take hours in RTL.
Use `VERIFY_TIMEOUT=600` to limit a batch GDB session to ten minutes.

## Simulated peripherals

The [Verilator HAL](../../SW/hal/README.md) provides UART, four LEDs and a
pushbutton. Use `make -C tools/verilator test-devices` and
`make -C tools/verilator test-hal` to check these and the job queue.
Use PC simulation or FPGA for bare-metal applications and MicroPython.

## Resize

### Verify the resize kernel

```sh
make verify TEST_KERNEL=resize
```

This builds a standalone RV32 test with the shared runner. On the first run Make also
builds the simulator. After editing `SW/apps/resize/kernels/resize.m` or
`resize.p`, repeat the same command. Make rebuilds the firmware and reuses the
simulator when the RTL is unchanged.

The test uses one deterministic 96 × 64 grayscale image. The horizontal pass
reduces its width by a factor of 1.5. The vertical pass halves its height.
The two different scales exercise separate filter weights and SPU tables.

```mermaid
flowchart TD
    I["96 × 64 input"] --> C["PC reference"]
    I --> T["RV32 test in Verilator"]
    T --> K["resize.m and resize.p"]
    K --> G["GDB reads both DDR buffers"]
    C --> E["Expected pixels on the PC"]
    G --> V["Compare each pass"]
    E --> V
```

The PC runs `kernel_ref_resize_exe` from `SW/apps/resize/reference/resize_ref.c`.
The target computes its own reference with the same input, then
calls the production `kernel_resize_exe`, waits for the job to finish and
stops at `resize_done`. GDB compares each byte of both images. A successful
run ends with these lines before the simulator statistics.

```text
Horizontal 64x64, 4096 of 4096 pixels match
Vertical 64x32, 2048 of 2048 pixels match
PASS resize, 6144 pixels checked against the PC reference
```

On a mismatch, GDB reports the first zero-based `x,y` coordinate, expected
and actual byte values in each affected pass. Make returns a nonzero status.
If the horizontal image is wrong, start there since it feeds the vertical pass.
The continuous run also exercises seven larger bitmap comparisons.

### Inspect resize in GDB

```sh
make sim TEST_KERNEL=resize
```

GDB stops at the first horizontal dispatch, currently `resize.m:150`. The
initial trace shows the DDR transfer through scratch SRAM. Use the following
commands to inspect the filter and input bytes, run both passes and compare
the results.

```gdb
zta pcore 0 0 0
zta sram 0 2
continue
resize-check
x/16ub resize_output
detach
quit
```

To stop once at the first vertical dispatch, enter `zta break resize.m:226`
and `enable once $bpnum` before the first `continue`. Use `zta where` and
`zta log 12` there, then `continue` again to reach `resize_done`.
Line numbers refer to revision `bb7347f1`. Use the original `.m` source to
choose a new line after editing. A dispatch breakpoint stops the RISC-V code.
Inspect individual PCORE registers and scratch SRAM while the accelerator is idle.

### What Make generates

The [resize test](../../SW/apps/resize/test/) includes a host fixture generator
and the RV32 checks. Make writes the ELF, `expected.bin` and `resize_data.h` in
`tools/verilator/build/resize/firmware/`. The kernel compiler generates the
C source, header and PCORE image beside each `.m` file. Use
`make -C tools/verilator clean` to remove simulator builds.

## How GDB reaches the CPU

```mermaid
flowchart TD
    G["RISC-V GDB"] -->|TCP on localhost| S["Verilator GDB server"]
    G -->|TCP| O["OpenOCD on the FPGA host"]
    S --> D["Simulated DebugPlugin"]
    O --> J["USB JTAG and BSCANE2"]
    D --> V["Simulated VexRiscv"]
    J --> F["FPGA VexRiscv"]
    V --> A["ztachip RTL"]
    V --> M["AXI DDR3 model"]
    A --> M
```

`debug_port.py` replaces the Xilinx scan transport in a generated build copy.
The existing DebugPlugin receives halt, resume, step and instruction-injection
requests. The checked-in Verilog powers up at `0x80000000`. The simulator
holds it halted during startup and injects a jump to the TCM reset entry at
`0x00000000`. The first 16 KiB is TCM and DDR firmware starts at `0x4000`.

The server implements a single-hart subset of the GDB Remote Serial Protocol.
It supports RV32 integer registers and PC, memory, continue, interrupt, step
and up to eight aligned instruction breakpoints. Breakpoints overlay EBREAK
at decode and leave instruction memory intact. Memory operations inject real
CPU loads and stores while preserving temporary registers. Supported regions
are RAM, read-only scratch at `0x40000000..0x40007fff` and aligned word
operations on the ztachip register window `0x80000000..0x80001fff`.
Watchpoints, flash programming, OpenOCD monitor commands and live code
replacement are outside this first version. No extra VS Code extension is
required for the command-line workflow.

`soc_port.py` resolves internal one-hot tri-state read buses into explicit OR
multiplexers for two-state simulation. The build checks the generated wrapper
and bus patterns. Review those adapters when changing the generator or the
CPU. All translation takes place under `build`. The FPGA RTL, Scala sources
and existing `tools/ghdl/soc.v` are left alone.

## Main clock

Set the ZTA main clock in Hz in the two matching configuration files.

| Parameter | Gen1 value | Used by |
| --- | ---: | --- |
| [`main_clock_c`](../../HW/src/config.vhd) | `100000000` | RTL timer and UART, HW-sim serial pins and default DDR timing ratio |
| [`MAIN_CLOCK_HZ`](../../SW/base/config.h) | `100000000` | Firmware cycle conversions, CNN profiling and the PC timer scale |

GHDL evaluates `main_clock_c` during the simulator build. Make regenerates
`build/rtl_clock.hpp` automatically. The C++ build warns if the mirror differs
and uses the VHDL value. On a clock change update both files, match the
board clock generator to the hardware setting and rebuild the simulator
and firmware. The fast clock remains twice the main clock. PC Sim scales
host elapsed time to the same units and does no cycle-accurate modeling.

```sh
make -C tools/verilator test test-devices
```

Check the `RTL clock` line and both `UART 5a 00 a5` results. The DDR banner
shows the effective AXI frequency separately. A memory timing sweep can
change this ratio without changing the UART divider or the cycle counter.
Use the recorded RTL clock for elapsed time, including when reading old
logs on a checkout configured for a different board.

## Choose a DDR configuration

The standalone simulator defaults to `ghrd`. Kernel simulation and
verification default to `gen1`. These choices are independent of the fixed
128-bit AXI interface. No recompile is required to change DDR settings.

| Profile | Data rate | Physical bus | Capacity | CL / CWL | tRFC | Peak payload |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `ghrd` | 666.7 MT/s | x16 | 256 MiB | 5 / 5 | 160 ns | 1.33 GB/s |
| `gen1` | 800 MT/s | x32 | 1 GiB | 6 / 5 | 260 ns | 3.20 GB/s |

`ghrd` uses the 3,000 ps clock and timing parameters in
`HW/examples/GHRD/mig.prj`. `gen1` models two x16 devices in parallel.
Gen1 latency and refresh timing are estimates. Override them using the
actual device and memory controller settings.

```sh
make verify TEST_KERNEL=simple DDR="--profile gen1 --strict-axi"
make verify TEST_KERNEL=simple DDR="--profile ghrd"
make verify TEST_KERNEL=resize DDR="--profile gen1 --ddr-mt 1066 --ddr-width 32"
tools/verilator/build/zta-sim --ddr-mt 1600 --ddr-width 64 --verbose
```

| Option | Meaning |
| --- | --- |
| `--ddr-mt` | 400 to 1600 MT/s. Sets the DRAM clock and estimates CL and CWL. |
| `--ddr-width` | 16, 32 or 64 physical DQ bits. BL8 transfers 16, 32 or 64 bytes respectively. |
| `--ddr-mib` | 1 to 1024 MiB of address space. Untouched pages read as zero. |
| `--cl`, `--cwl` | Override the read and write latency in DRAM clock cycles. |
| `--trcd-ps`, `--trp-ps`, `--tras-ps`, `--twr-ps` | Activate-to-column, precharge, active row and write recovery times. Defaults are 13500, 13500, 36000 and 15000 ps. |
| `--trefi-ns`, `--trfc-ns` | Refresh interval (7800 ns) and refresh duration. |
| `--controller-cycles` | Request pipeline delay in SoC clocks, default 3. |
| `--soc-mhz` | Override the DDR model’s SoC frequency in whole MHz. Defaults to `main_clock_c`. The hardware timer, UART and firmware keep their configured rates. |
| `--strict-axi` | Stop at a 4 KiB boundary crossing. By default the model warns and continues. |
| `--axi-trace FILE` | Write accepted AXI data beats to a CSV file during execution. The vector add test enables this automatically. |
| `--verbose` | Log AXI addresses, GDB requests and standalone decode PC changes. |

The model tracks eight banks, 1,024 columns, open rows, row conflicts,
activation spacing, the four-activate window, column spacing, a shared data
bus, read/write turnarounds and all-bank refresh. It schedules physical
BL8 transfers in DRAM clocks and rounds completion up to the next SoC edge.
The controller accepts aligned 128-bit AXI INCR bursts, uses write strobes,
buffers up to eight bursts per direction and holds responses stable through
backpressure. It accepts W after AW, forwards accepted bytes to subsequent
reads, and snapshots read data at AR acceptance. Each burst is scheduled in
arrival order. The model has no adaptive MIG scheduling, training, PHY,
electrical timing, ECC or board calibration.

At 100 MHz the AXI read limit is 16 bytes × 100 MHz = 1.60 GB/s. A wider
memory interface can reduce turnaround and burst costs but cannot exceed
that read limit. Use `make -C tools/verilator test` for a 64 KiB sequential
read sweep, timing and backpressure tests and three SoC smoke runs. Run
`make -C tools/verilator test-gdb` for a separate RV32 assembly and GDB test
with `riscv32-unknown-elf-gcc` on PATH. These are simulated numbers. Compare
the same kernel and access pattern against board traces before making
performance predictions. GDB inspection adds cycles and memory traffic.

## Simulation limits

Use `--strict-axi` to check the 4 KiB boundary rule when changing buffers
or the linker layout. A correct numerical result alone cannot prove that
every burst is valid. The simulation omits camera, display, SD storage
and networking. Host floating-point operations approximate the vendor FP32
pipelines. Check timing and floating-point corner cases on the board.
