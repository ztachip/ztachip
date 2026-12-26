# ZTACHIP

## First installation on a Linux machine

On an x86-64 Ubuntu desktop, use a checkout in your home folder. Install Git first if necessary.

```sh
git clone https://github.com/ztachip/ztachip.git
cd ztachip
sudo ./install-toolchain.sh
```

Run the installer **only on your first ZTACHIP setup on this machine**.
A normal Git pull or a second checkout can use the existing installation.
Running the installer again **replaces everything under `/opt/ztachip`**.
To verify the tools without changing them, run `./install-toolchain.sh --check`.

## Optional VS Code setup

The command-line tools are ready to use. To add the IDE later, [download VS Code](https://code.visualstudio.com/download)
and install the Ubuntu x64 `.deb` package. From the repository root, run the
following commands as your regular user without sudo.

```sh
code --install-extension ms-vscode.cpptools
code --install-extension ./tools/vscode/ztachip.vsix --force
code .
```

The first command installs Microsoft C/C++ for debugging. The second installs
the [bundled ZTACHIP extension](tools/vscode/ztachip.vsix). You can also
[install it from the VS Code menus](tools/vscode/README.md#install-or-update).

In VS Code, open the **Z** chip and choose a program and target. For a first test
without hardware, choose **Kernel test → simple → HW simulator**.

When you connect a programmed FPGA, check [USB access](tools/toolchain/README.md#connect-the-default-board)
and select **FPGA → JTAG → Test connection**. The default profile starts
OpenOCD for you. Configure serial output under **JTAG → UART port** when needed.
Return to **Project** and press **F5** to debug.

See [installation and board setup](tools/toolchain/README.md),
[VS Code](tools/vscode/README.md) or the [Make commands](SW/hal/README.md).

---

# Run two HARTs on one AXI bus

The example runs an INT16 vector addition on the simulated RISC-V and four PCOREs.
It checks every output and plots the actual AXI handshakes alongside PCORE execution.
Both profiles use the same firmware. The stress profile gives the simulated memory
interface more bandwidth so that you can see what the two 128-bit AXI data channels can sustain.

## 1. Run both simulations

```sh
make list-kernels
make verify TEST_KERNEL=simple JOBS=2
make verify TEST_KERNEL=simple JOBS=2 DDR="--profile gen1 --ddr-mt 1600 --ddr-width 64 --strict-axi"
```

The first invocation builds the RTL simulator and test firmware. The next run reuses them.
The selected test runs in a separate standalone build. The launcher starts GDB automatically.

Look for both lines in each run.

```text
PCORE starts by HART (VM)   0 1 0 1 0 1 0 1 0 1
PASS simple, 20480 INT16 sums checked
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

## 2. Open your timelines

Open these generated SVG files in a browser. You can also run the commands below
from a graphical Ubuntu session.

```sh
xdg-open tools/verilator/build/simple/axi-x32.svg
xdg-open tools/verilator/build/simple/axi-x64.svg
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

## 3. Check the sums in GDB

```sh
make sim TEST_KERNEL=simple JOBS=2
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
HART 0 begins with 7,144 and HART 1 with 6,192. The [kernel walkthrough](SW/apps/simple/test/README.md)
explains the block assignment and shows how to test your own variations.
