# Install and connect a ZTACHIP board

## First installation on an Ubuntu desktop

Follow [First install](../../Documentation/GettingStarted.md#first-install) on a new computer or [Update](#update-the-checkout-or-extension) if you have the toolchain. Both start with a fresh clone. Save your work outside `~/ztachip` first.

Allow at least 6 GB for the toolchain, plus space for packages, builds and models. The installer sets up the model converters and, when VS Code is available, the extensions. Generate models separately using the [tutorials](../../Documentation/GettingStarted.md#5-tutorials) or [model commands](../../Documentation/visionai_programmer_guide.md#41-choose-the-model-files).

## Check the installation without USB

The installer checks RV32 C and C++ linking, ELF conversion, Python inside GDB,
the ZTA debugger commands and OpenOCD's VexRiscv and FTDI drivers. Run this
additional end-to-end test to exercise the simulator.

```sh
make verify TEST_KERNEL=simple
```

Expect `PASS simple, 20480 INT16 sums checked`. Use `JOBS=2` on a smaller VM.
The first MicroPython build also downloads the MicroPython core.

## Connect the default board

Set up board access when you first use an FPGA. Skip this step for PC Sim,
the HW simulator or a Digilent board that already works with your account.
If Linux needs permission to access the Digilent JTAG adapter or UART,
run this command once from the repository root.

```sh
sudo ./tools/openocd/setup-usb.sh
```

This installs the [Digilent udev rule](70-ztachip.rules) for the active
desktop user and reloads the rules. It leaves the toolchain and serial port
selection unchanged. Reconnect the board or reattach it to the VM.

1. [Program the FPGA](../../Documentation/GettingStarted.md#23-build-and-flash-the-fpga-image)
   with a matching ZTACHIP design. Close other applications using JTAG.
2. Connect the board. In VirtualBox, attach the Digilent device to the guest. Check for it with `lsusb -d 0403:6010`
   (the `usbutils` package supplies this command).
3. In the ZTA sidebar, choose **Kernel test**, **simple**, **FPGA**, then **JTAG**.
   Leave **ZTACHIP · Digilent**, **Auto** and **30 MHz** selected. The existing
   [adapter](../openocd/usb_connect.cfg) and [CPU](../openocd/soc_init.cfg)
   files use FTDI channel A, Xilinx 7 Series, VexRiscv and `localhost:3333`.
4. Click **Test connection**. Expect a RISC-V PC value. This opens GDB and
   disconnects without loading your program. OpenOCD initialization can reset
   or halt a running system. The PC alone does not verify the firmware.
5. Return to **Project** and press **F5**. Watch **Loading** advance and expect
   the first stop at `main` in `SW/tests/runner.cpp`. Press **F5** again to
   run. Check **ZTA Serial** for kernel names and PASS or FAIL. Stop the
   session before changing settings or disconnecting the board.

Choose **FPGA → JTAG → UART port** when you need serial output. With one
recognized Digilent device, leave it on **Auto** to use channel B
at 115200 baud, 8N1. The IDE prompts when several matching devices are found.
Choose by serial number if several boards stay connected. Use **Refresh** after
reconnecting. Select **Off** for a board without a UART.

The IDE starts local OpenOCD as your own user. It closes the managed process on
debug exit and after a successful free-running download. A free-running CPU may
continue after the session closes. Only one session can own a local GDB port.
The launcher can reuse a manually started default server if its local Tcl
service on port 6666 confirms `saxon.cpu0`. It leaves external servers running.

## Use another board

Choose **JTAG → Custom board file**. The IDE remembers the settings for this
workspace. Supply a trusted OpenOCD `.cfg` or `.tcl` file. It executes as your
user with the configuration directory as its working directory. Define the
adapter, clock, TAP chain, CPU, reset behavior and any required initialization
in that file. Select the CPU that should answer GDB as the current target.
Let the launcher assign the GDB port. By default it binds to loopback, disables
the Tcl and telnet ports and runs `init` after the configuration. A custom
script can override those settings, so review it first.

For a starting point, save this file next to the supplied configuration files
in `tools/openocd`. It uses the existing adapter and CPU setup at a lower speed.

```tcl
source usb_connect.cfg
adapter speed 5000
set MURAX_CPU0_YAML cpu0.yaml
source soc_init.cfg
```

For a different adapter, replace the adapter and TAP definitions with those
for your board. Reuse the CPU file only when its debug mapping matches your
bitstream. A vendor OpenOCD executable with the necessary drivers can be selected
under **OpenOCD executable**. Its own scripts must be available to that executable.
Use **Before loading** to choose **Reset and halt**, **Halt only** or **Already
halted**. This controls the GDB monitor command before the load. It cannot undo a
reset performed inside a configuration script. Select the UART explicitly for
a custom board. Use **Test connection** before loading firmware.

For an existing or remote server select **External server** and enter
`hostname:port`. The IDE connects directly to the GDB endpoint. Use an isolated
connection or SSH tunnel for a remote board. **Restore defaults** clears saved
board and UART choices. The VS Code settings `ztachip.openOCD` and
`ztachip.autoOpenOCD` supply defaults when no board profile is saved.

These settings control the debugger connection. You still need an FPGA design
with a compatible 32-bit RISC-V target, a matching memory map and firmware,
an OpenOCD driver for the probe and CPU, and user access to the device. The
optional USB rule covers the default Digilent device only. Use the probe
manufacturer's USB rules for other hardware. FPGA synthesis, bitstream
programming and adapting the hardware design are separate steps.

## Command line

The root Makefile and VS Code use the same launcher and toolchain. IDE board
choices are saved in VS Code. To select a different connection from a shell,
pass the corresponding environment variables for that command.

```sh
make debug TARGET=fpga TEST_KERNEL=simple
ZTA_JTAG_KHZ=5000 make debug TARGET=fpga TEST_KERNEL=all
ZTA_OPENOCD_CONFIG="$HOME/boards/lab.cfg" make debug TARGET=fpga OPENOCD=127.0.0.1:3340 TEST_KERNEL=simple
ZTA_AUTO_OPENOCD=no make debug TARGET=fpga OPENOCD=lab-host:3333 TEST_KERNEL=simple
```

`ZTA_JTAG_SERIAL` selects a specific Digilent adapter. `ZTA_OPENOCD_BIN` selects
an OpenOCD executable. The Makefile uses `monitor reset halt` before loading.
Use the IDE for other reset actions. The standalone FPGA program is under
`tools/verilator/build/fpga/<kernel>/firmware/` because both targets share the
standalone build rules. Check `make config TARGET=fpga TEST_KERNEL=all` for
the exact ELF path.

## Update the checkout or extension

Follow [Update](../../Documentation/GettingStarted.md#upgrade-only) to replace the checkout and refresh the converters and VS Code extensions. The compiler and debugger stay in `/opt/ztachip`. [Generate the models](../../Documentation/GettingStarted.md#model-tab) in the new checkout.

## Clean reinstallation

For a deliberate reinstall, stop any builds, debuggers and OpenOCD sessions.
Move any personal files out of the installation directory first. Run
`sudo ./install-toolchain.sh` from a trusted checkout.

The installer always extracts a fresh compiler and Python runtime and rebuilds
SpinalHDL OpenOCD, even when the version is unchanged. It reuses downloaded
[archives](sources) only after checking their SHA-256 hashes. It tests the new
tools before replacing the installation, so a failed build or validation leaves
the old tools available. A successful installation keeps one release. The
Git checkout, `/opt/riscv`, your VS Code profile and download cache are separate.

The managed RISC-V GDB 13.2 uses a private Python 3.8.20 runtime for compatibility
with the prebuilt debugger. Python 3.8 is a legacy dependency. Only use trusted
GDB scripts. The launcher leaves system Python and `/opt/riscv` alone. Clear
old `RISCV_PATH`, `RISCV_NAME`, `GDB` and `ztachip.riscvGDB` overrides to
use the managed defaults. Check the selection with `make zta-gdb TARGET=fpga`.

If prerequisites are already installed, `sudo ./install-toolchain.sh --no-system`
skips APT setup. It still replaces the toolchain. Use a dedicated
directory if you choose a custom location. The installer accepts an empty directory
or a recognized ZTACHIP installation there. Pass the
absolute path to sudo and keep the variable set when starting Make and VS Code.

```sh
export ZTA_TOOLCHAIN_HOME=/opt/ztachip-lab
sudo ZTA_TOOLCHAIN_HOME="$ZTA_TOOLCHAIN_HOME" ./install-toolchain.sh --no-system
```

Use **JTAG → Open last OpenOCD log** for connection problems. Managed launch logs
are under `~/.cache/ztachip/openocd-<port>.log`. The installation build log is
`~/.cache/ztachip/toolchain/build.log`. A custom `XDG_CACHE_HOME` only applies when it is visible to the process.
If JTAG is unstable, retry at 5 MHz and check that USB belongs to the guest.
If port 3333 is busy, close the other debugger or select **External server**.
