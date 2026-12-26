# Run a ztachip application

Use the [ZTACHIP extension for VS Code](../../tools/vscode/README.md) for the graphical build, launch and debug workflow.

Choose a platform with `TARGET` and an entry point with `MODE`. Run the
commands from the repository root in a Linux shell.

| Mode | Entry point | pc-sim | verilator | fpga |
| --- | --- | --- | --- | --- |
| `bare-metal` | [SW/src/main.cpp](../src/main.cpp) by default | Yes | — | Yes |
| `micro-python` | [MicroPython interpreter](../../micropython/ztachip_port/main.c) with `import zta` | Yes | — | Yes |
| `standalone-kernel` | [Test runner](../tests/runner.cpp) and selected modules | — | Yes | Yes |

## Choose a program

```sh
make run TARGET=pc-sim MODE=bare-metal
make run TARGET=pc-sim MODE=micro-python
make build TARGET=fpga MODE=bare-metal
make build TARGET=fpga MODE=micro-python
make list-kernels
make run TARGET=verilator TEST_KERNEL=simple
make build TARGET=fpga TEST_KERNEL=resize
make run TARGET=fpga TEST_KERNEL=all
```

Use `make config` with the same options to see the entry point, flags and output
path. `build` compiles, `run` launches and `debug` starts GDB. Use `make rebuild`
with the same options to recompile both release and debug versions. Pass
`DEBUG=yes` or `DEBUG=no` to rebuild just one. Standalone tests share one
optimized image per kernel and target. Verilator also rebuilds its simulator.
For FPGA this builds firmware only. Both FPGA variants use `-O3 -ggdb` for
the RV32 application and kernels, including when you press F5. GDB can
show some variables as optimized out or step over several lines at once.
PC simulation keeps its usual debug settings.

The two RV32 task stacks in `base/task.S` are spaced 2,048 bytes apart.
The build checks generated kernel functions against a 1,920-byte stack
budget, leaving space for two 64-byte context saves. This check covers
individual functions. Nested calls also consume stack space.

Setting
`TEST_KERNEL` selects `MODE=standalone-kernel`. Omit it for the normal application
or MicroPython. See the [test guide](../tests/README.md) and the
[vector addition example](../apps/simple/test/README.md).

To use another C++ entry point with the existing libraries and build inputs,
supply `MAIN` in bare-metal mode. The RV32 build supplies a default empty
interrupt handler. Provide your own `extern "C" void irqCallback(void)` if
needed. Add extra source files or assets to the corresponding build rules.

```sh
make debug TARGET=fpga MODE=bare-metal MAIN=path/to/main.cpp
```

On FPGA, program the board first. Both `run` and `debug` start the local
[OpenOCD server](../../tools/toolchain/README.md) automatically.
Both commands reset the CPU and load the ELF into RAM over GDB. The default
is `OPENOCD=localhost:3333`. The FPGA UART is on the physical board.

## Setup

For the first installation on an Ubuntu x86-64 machine, run
`sudo ./install-toolchain.sh` at the repository root. Rerunning it replaces
the entire toolchain. For a read-only check, use `./install-toolchain.sh --check`.
Use GNU Make, Python 3 and a C++17 compiler. [PC simulation](../sim_pc/README.md)
requires CMake 3.21+ and SDL2. RV32 builds use the ztachip toolchain under
`/opt/ztachip/current/riscv` (legacy fallback `/opt/riscv`), Flex, Bison and NumPy. For a different toolchain location add
`RISCV_PATH=/path/to/riscv`. The [Verilator setup](../../tools/verilator/README.md#setup)
lists the RTL and GDB requirements. Use `JOBS=2` to limit parallel compilation.

MicroPython gets its only `main()` from `micropython/ztachip_port/main.c`.
The build excludes `SW/src/main.cpp` on both targets. The generated
`apps/main/kernels/main.m.c` supplies accelerator initialization, a separate
function shared by both RV32 programs.

The first MicroPython build downloads and checks v1.24.1 under
`build/deps`. On a VirtualBox shared folder, both targets share a
copy under `~/.cache/ztachip/deps` on the Linux disk. Each target has a
separate build directory under `~/.cache/ztachip`. Use
`make config TARGET=fpga MODE=micro-python` to see the source and ELF paths.
For an offline build set `MICROPY_DIR` to an absolute path to an upstream
v1.24.1 tree containing `py/py.mk`. At the prompt, try

```python
import zta
print(zta.ButtonState())
zta.SetLed(13)
```

The LED command drives four outputs on FPGA. PC simulation
has no LED panel. This port supports a REPL and the built-in zta module.
Host Python packages and arbitrary host files are outside the RV32 firmware.

## Verilator devices

The standalone HAL exposes only the pushbutton, four LEDs and UART.
The simulator runs the real GPIO and UART RTL at 115200 baud, 8N1.
Run `make -C tools/verilator test-devices` for a loopback check including a zero
byte. Run `make -C tools/verilator test-hal` to check the runtime and job queue.

`make run TARGET=verilator TEST_KERNEL=simple` prints UART output and LED
changes in the terminal. Use Ctrl+C to stop. The launcher prints a private
device directory under `/tmp`. During a run, write 0 or 1 to `button`,
append bytes to `uart.in` and read `led`. In GDB sessions UART output goes
to `uart.out` so it stays separate from the debugger prompt.
Use the [Signal Tap console](../../tools/verilator/SIGNAL_TAP.md) for cycle-level
inspection while debugging.

## Write portable applications

Include [hal.h](hal.h). Call `HalInit()` once for the job and memory runtime.
PC simulation uses synchronous reference kernels. Both RV32 targets use
the hardware scheduler and the generated kernels. For video, check
`HalHas(HAL_CAMERA | HAL_DISPLAY)` and the result of `HalVideoInit(NULL)`.
Poll `CameraCaptureReady()` before `CameraGetCapture()`. Reacquire
`DisplayGetBuffer()` after each `DisplayUpdateBuffer()`. The HAL owns both
RGB buffers. Check other capability bits before polling optional peripherals.
