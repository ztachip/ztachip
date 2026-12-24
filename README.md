# Run two HARTs on one AXI bus

The example runs an INT16 vector addition on the simulated RISC-V and four PCOREs.
It checks every output and plots the actual AXI handshakes alongside PCORE execution.
Both profiles use the same firmware. The stress profile gives the simulated memory
interface more bandwidth so that you can see what the two 128-bit AXI data channels can sustain.

## 1. Choose your installation

From the ztachip repository root in your Ubuntu VM, extract the ZIP into a separate folder.
Adjust the path to the download if you saved it in the VirtualBox shared folder.

```sh
cd /media/sf_VM/ztachip
unzip -o "$HOME/Downloads/ztachip-vector-add-axi.zip" -d /tmp/zta-add
```

**Existing setup with the standalone resize test.** If you already use
`make verify KERNEL=resize`, run the following command. It copies only the
`update/` tree into the checkout, replacing matching files. Keep a copy of any
local simulator edits first. Your FPGA RTL, application, HAL sources and
project Makefiles stay in place.

```sh
bash /tmp/zta-add/install.sh
```

**Fresh GitHub checkout or isolated trial.** From ztachip revision `bb7347f1`,
choose a new directory and run these commands instead. The installer copies just
the required checkout sources and adds the earlier Verilator build support inside
the new directory. Use that directory as your working directory for the remaining steps.
This private tree is for the vector-add example only. Leave `support/` out of your project.

```sh
bash /tmp/zta-add/install.sh --standalone "$HOME/zta-add-test"
cd "$HOME/zta-add-test"
```

Both options use Linux x86-64, GNU Make, a C++17 compiler, Flex, Bison, Python 3,
Verilator, Python-enabled GDB and the ztachip RV32 toolchain with newlib and libstdc++.
The checkout supplies GHDL. If host tools are missing, install them with
`sudo apt install build-essential flex bison verilator python3 gdb-multiarch unzip`.
The default compiler prefix is `/opt/riscv/bin/riscv32-unknown-elf-`.
For a different installation, set `export RISCV_PATH=/path/to/riscv` before running Make.

## 2. Run both simulations

```sh
make list-kernels
make verify KERNEL=vector_add JOBS=2
make verify KERNEL=vector_add JOBS=2 DDR="--profile gen1 --ddr-mt 1600 --ddr-width 64 --strict-axi"
```

The first invocation builds the RTL simulator and test firmware. The next run reuses them.
The test selects `UNIT_TEST=yes` and `DEBUG=no` in a private build. Your normal
`SW/makefile` settings can stay as they are. The launcher starts GDB automatically.

Look for both lines in each run.

```text
PCORE starts by HART (VM)   0 1 0 1 0 1 0 1 0 1
PASS vector_add, 20480 INT16 sums checked
```

The command returns a nonzero status if an output is wrong, a HART misses its turn,
a vector transfer is incomplete, or either HART fails to overlap a computation
with the other HART's AXI data. Performance numbers can vary with the toolchain.

| Measured in Verilator at 125 MHz | Gen1 | Stress test |
| --- | ---: | ---: |
| Memory model | 800 MT/s ×32 | 1600 MT/s ×64 |
| AXI vector cycles | 6,112 / 7,438 | 5,397 / 5,661 |
| Read or write | 82.2% | 95.3% |
| Read | 68.8% | 90.4% |
| Write | 34.4% | 45.2% |
| Read and write in the same cycle | 21.1% | 40.3% |
| Longest run with both channels transferring every cycle | 94 cycles | 256 cycles |
| Useful AXI payload | 2.07 GB/s | 2.71 GB/s |

## 3. Open your timelines

Open these generated SVG files in a browser. You can also run the commands below
from a graphical Ubuntu session.

```sh
xdg-open tools/verilator/build/vector_add/axi-x32.svg
xdg-open tools/verilator/build/vector_add/axi-x64.svg
```

HART 0 is teal and HART 1 is orange. Zoom in to see individual beats.
A new run replaces the plot for the same memory width. The latest run also
writes `axi.csv` and `axi.csv.json` in that directory. Copy them before the next
run if you want to retain the raw trace and its clock settings.

The interval starts at the first vector beat and ends at the last. Only accepted
data beats for `x`, `y` and `z` count. A simultaneous read and write use one
active cycle and move 32 bytes. The sum of the two input sizes and the output
size is 122,880 bytes. Divide this by elapsed time to get useful AXI payload.
At 125 MHz, each channel can carry 2 GB/s. Two reads per write limit this
workload to 3 GB/s even with perfect scheduling. These are simulation measurements
of AXI vector traffic. They exclude setup time and do not measure physical DDR throughput.

## 4. Check the sums in GDB

```sh
make sim KERNEL=vector_add JOBS=2
```

GDB runs the same checks and stops at `vector_add_done`. At the prompt, enter

```gdb
zta vm 0
zta print vadd::x[0]
zta print vadd::y[0]
zta print vadd::z[0]
p data.z[16384]@8
zta vm 1
zta print vadd::z[0]
p data.z[18432]@8
zta log 10
detach
quit
```

Compare the eight lanes of `z[0]` on each HART with its eight DDR values.
HART 0 begins with 7,144 and HART 1 with 6,192. The [kernel walkthrough](update/tools/verilator/kernels/vector_add/README.md)
explains the block assignment and shows how to test your own variations.
