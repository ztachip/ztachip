[&#8592; Home](index.md)

# ZTACHIP command-line guide for AI agents

**This guide is primarily for AI agents developing, testing and debugging ZTACHIP code in the cloud.** From a Linux shell, an agent can implement a kernel, compare its results with a C/C++ reference, diagnose failures and measure performance.

**The ZTACHIP extension for VS Code is built on these command-line tools.** It gives human developers a graphical interface to Make and GDB. ZTA Watch and ZTA Activity use the same symbol readers and trace decoder described here.

<div class="agent-links">
<a href="#1-prepare-a-cloud-worker">Set up a worker</a>
<a href="#2-build-run-and-debug">Build commands</a>
<a href="#4-add-a-kernel-from-scratch">Add a kernel</a>
<a href="#6-ztachip-gdb-reference">GDB reference</a>
<a href="#8-automate-gdb-and-collect-json">Collect JSON</a>
</div>

<div class="agent-start">

**First check on a prepared worker**

From the repository root, run one HW simulator test. It finishes automatically and needs no board, display, VS Code or OpenOCD session.

```bash
VERIFY_TIMEOUT=600 make verify TEST_KERNEL=simple
```

Require exit status 0 and `PASS simple, 20480 INT16 sums checked`. The first run builds the simulator. The 600-second limit covers the batch GDB process only. Set a separate job deadline for compilation and startup.

</div>

**For automation**, read `Documentation/AI-Agents.md` in the checkout or fetch the [raw Markdown](https://raw.githubusercontent.com/ztachip/ztachip/master/Documentation/AI-Agents.md). Web links follow the main repository. Use the source and ELF from the same build for exact symbols and line numbers. For the human workflow, see [Getting Started](GettingStarted.md).

## 1. Prepare a cloud worker

### 1.1 Choose the verification level

| Question | Environment | Evidence to keep |
| --- | --- | --- |
| Does the algorithm meet the requirement? | PC Sim runs the CPU reference kernels with the simulated hardware abstraction layer (HAL). | Fixed inputs, expected outputs, graph checks and numerical tolerances. |
| Does the accelerator compute the same results? | The HW simulator runs RV32 firmware against the ZTACHIP RTL using Verilator. | A complete comparison, test exit status, first mismatch if any, and trace data. |
| Does the product work on its board? | The FPGA runs the firmware on the programmed design and physical peripherals. | Board revision, bitstream, firmware, serial output and lab measurements. |

Agree on the data layout, representative examples and acceptance criteria with the person defining the product. Once the reference is accepted, an agent can implement, verify and profile individual kernels autonomously. It should report unresolved behavior and preserve the reference when changing the implementation.

### 1.2 Provision once

Use an x86-64 Linux worker. The project targets Ubuntu 22.04 or newer. Allow at least 6 GB for toolchain setup, plus space for packages, the checkout, builds and fixtures. Use a writable native Linux filesystem with executable files, a path without spaces, a writable `/tmp` and local TCP loopback. The simulator launches a local GDB server. Keep separate checkouts or worktrees for concurrent jobs because generated kernel files are shared within one checkout.

For a new development machine, follow [First install](GettingStarted.md#first-install). On a CI worker, keep the checkout selected by the job. Provision the toolchain once outside routine builds. A full installation replaces `/opt/ztachip`.

For an unprivileged worker, provision the image in advance with the toolchain and OS dependencies. Use a regular user in containers. The installer checks for the invoking user and rejects a direct root session, including for `--check`. The tools include the RV32 compiler, GDB with its private Python runtime and a VexRiscv-capable OpenOCD. Make uses the [managed installation](../tools/toolchain.mk) under `/opt/ztachip/current` by default. If it was installed under a custom prefix, export `ZTA_TOOLCHAIN_HOME` pointing to the directory containing `current`. Keep the [pinned archives](../tools/toolchain/sources) available to the image build. The checkout supplies GHDL. The HW simulation build also needs Verilator and a host C++ compiler.

A PC-only job can use host tools without installing the RISC-V tools. Use CMake 3.21 or newer, a C++17 compiler, SDL2 development files, GNU Make, Python 3 and GDB. Installing `libsdl2-dev` version 2.0.18 or newer avoids the CMake fallback download. The first MicroPython build has a separate [source dependency](#23-micropython).

### 1.3 Check each job

Use Bash. Unless a block says otherwise, start in the repository root. Run commands as the worker user. Do not include shell prompts or the GDB prompt in scripts. For a PC-only worker, skip the toolchain, RV32 GDB, Verilator and GHDL checks.

```bash
git rev-parse HEAD
git status --short --branch
./install-toolchain.sh --check
make -s zta-gdb TARGET=fpga
make help
make list-kernels
verilator --version
tools/ghdl/ghdl/bin/ghdl --version
```

The tool check links RV32 C and C++, runs the Python-enabled GDB with the project commands, and checks OpenOCD driver support without connecting to a device. Look for `OpenOCD with VexRiscv and FTDI OK` and the active toolchain path. `make -s zta-gdb TARGET=fpga` prints the validated debugger path. Its target selection does not touch hardware.

Use the [update procedure](GettingStarted.md#upgrade-only) for a developer installation. In CI, record the revision selected by the job and keep the job checkout intact. For the camera tests, run `make -C SW/models build MODEL=mobilenetv3` and `make -C SW/models build MODEL=yolov10` first. Check for stale `RISCV_PATH`, `RISCV_NAME`, `CROSS` or `GDB` overrides before replacing an installation. See [toolchain setup](../tools/toolchain/README.md) for other layouts.

## 2. Build, run and debug

### 2.1 Select the entry point

`TARGET` selects the machine. `MODE` selects the program. A **kernel debug** session uses `make debug` with `TEST_KERNEL`, or the shorter `make sim` on Verilator. There is no `kernel-debug` target.

| Build command | Entry point and purpose |
| --- | --- |
| `make build TARGET=pc-sim MODE=bare-metal` | [Application main](../SW/src/main.cpp) on the host with CPU references. |
| `make build TARGET=pc-sim MODE=micro-python` | [MicroPython main](../micropython/ztachip_port/main.c) on the host. |
| `make build TARGET=fpga MODE=bare-metal` | RV32 application with the FPGA HAL and generated kernels. |
| `make build TARGET=fpga MODE=micro-python` | RV32 interpreter with the built-in `zta` module. |
| `make build TARGET=verilator TEST_KERNEL=simple` | [Standalone runner](../SW/tests/runner.cpp), selected firmware and simulated hardware. |
| `make build TARGET=fpga TEST_KERNEL=simple` | Same runner and test with the FPGA HAL. Builds firmware only. |

The default application is `TARGET=pc-sim MODE=bare-metal`. Setting `TEST_KERNEL` selects `MODE=standalone-kernel` automatically. Use one module name, its uppercase spelling, or `all`. Discover the actual choices with `make list-kernels`. Use neither `KERNEL` nor `UNIT_TEST`. Standalone tests run on Verilator or FPGA. Full applications run on PC Sim or FPGA.

| Make goal or option | Behavior |
| --- | --- |
| `config` | Validate the selection. Print `ENTRY`, `PROGRAM`, and, where relevant, `MICROPY_DIR` or test flags. No compilation or board access. |
| `build` | Build dependencies and the program incrementally. |
| `rebuild` | Force recompilation. Applications rebuild release and debug variants unless `DEBUG=yes` or `DEBUG=no` selects one. Standalone uses a single optimized variant per target and module. |
| `run` | Build and launch. Most demos and standalone runners repeat until interrupted. |
| `debug` | Build and start the relevant debugger. The initial stop depends on the launcher and test scripts. |
| `JOBS=2` | Limit build parallelism on small workers. Default is 4. Avoid running multiple build goals at once. |
| `DEBUG=yes` | PC Sim selects the Debug configuration. RV32 kernels and applications retain `-O3 -ggdb`. Standalone firmware explicitly uses `DEBUG=no` and still includes symbols. |

Use [the root Makefile](../Makefile) and [project rules](../tools/project.mk). The `debug` goal does not automatically set `DEBUG=yes`. Pass the same options to `config` and to the goal that builds the binary.

```bash
make config TARGET=pc-sim MODE=bare-metal DEBUG=yes
make config TARGET=verilator MODE=standalone-kernel TEST_KERNEL=simple
make config TARGET=fpga TEST_KERNEL=all
```

On a normal checkout, the default PC program is `build/pc-sim/bare-metal-release/sim_pc`. An FPGA application produces `build/fpga/bare-metal-release/ztachip.elf`. The two standalone paths are `tools/verilator/build/simple/firmware/simple.elf` and `tools/verilator/build/fpga/simple/firmware/simple.elf`. The directory name alone cannot identify the target. Use `PROGRAM`, especially when working on shared filesystems.

### 2.2 PC Sim and headless tests

Use deterministic host tests first. The [host HAL tests](../SW/sim_pc/base/CMakeLists.txt) exercise memory, jobs and simulated devices, including video with SDL’s dummy driver. These tests terminate and require no desktop.

```bash
(
  set -eu
  cmake -S SW/sim_pc -B build/hal-check -DZTA_HAL_TESTS=ON
  cmake --build build/hal-check --target hal_smoke hal_video --parallel 2
  ctest --test-dir build/hal-check --output-on-failure --no-tests=error
)
```

Expect both `hal_headless` and `hal_pc_video` to pass. For an application session choose **one** of the following commands.

| Command | Use |
| --- | --- |
| `make run TARGET=pc-sim MODE=bare-metal` | Open the camera demo on a worker with a display. Focus the SDL window. F1 simulates a button press and F2 swaps the two camera images. |
| `make debug TARGET=pc-sim MODE=bare-metal DEBUG=yes` | Start native GDB at `main`. Use `break Graph::Verify`, `continue`, `bt` and `info locals`. |
| `make build TARGET=pc-sim MODE=bare-metal DEBUG=yes` | Compile without launching the demo. Useful before a custom native GDB script. |

The [PC HAL](../SW/hal/pc/hal.c) and [device implementation](../SW/sim_pc/base/sim_pc.c) use BMP frames, an SDL display and synchronous CPU reference kernels. The simulator looks in the `generated/` directories of `SW/models/mobilenetv3`, `SW/models/yolov10` and `SW/models/smolVLM2`. Set `ZTA_CAMERA` to an absolute BMP path to use a single input, or `ZTA_MODELS` to the directory of PC model files in the stock demo. See [model generation in VS Code](GettingStarted.md#model-tab). Host timings do not predict FPGA throughput. For headless CI, check outputs directly in a [finite program](#31-change-the-application).

For a finite classifier test use `make -C SW/models/mobilenetv3 check`.
It compares the original ONNX, the rewritten FP32 graph and the C++ INT8
graph. With the RTL simulator installed, `make -C SW/models/mobilenetv3 replay`
also checks all 1,000 logits on Gen1. Run `make -C SW/models/yolov10 check`
and `make verify TEST_KERNEL=cnn DDR='--profile gen1 --strict-axi'` after
changing shared kernels. Read the [scheduling notes](../SW/apps/cnn/OPTIMIZATION.md)
and the corresponding `.m` and `.p` comments together.

### 2.3 MicroPython

```bash
make config TARGET=pc-sim MODE=micro-python
make build TARGET=pc-sim MODE=micro-python
make build TARGET=fpga MODE=micro-python
```

The [source helper](../tools/micropython_source.py) downloads and checks MicroPython v1.24.1 on first use. A worker without internet can use `MICROPY_DIR=/absolute/path/to/micropython-1.24.1` containing `py/py.mk`. Use the same option on every build. The two targets share source but compile separate libraries. The interpreter supplies `main`. The application file `SW/src/main.cpp` is excluded.

Run `make run TARGET=pc-sim MODE=micro-python` and enter the following at `>>>` in the terminal. On FPGA use `make run TARGET=fpga MODE=micro-python` and enter the same commands on the board UART.

```python
import zta
print(zta.ButtonState())
zta.SetLed(13)
```

Use Ctrl+E to enter paste mode, paste a script such as [advanced_example.py](../micropython/examples/advanced_example.py), then Ctrl+D to execute. Ctrl+C interrupts a running script when the interpreter can service it. At an empty PC prompt Ctrl+D exits. The LED mask drives physical outputs on the board. A physical LED change cannot be observed in PC Sim.

For an unattended PC check, use the dummy video driver and send carriage returns, followed by Ctrl+D. This test expects no button presses. It checks an entire output line so the echoed input cannot produce a false pass.

```bash
(
  set -euo pipefail
  mkdir -p build/agent
  make build TARGET=pc-sim MODE=micro-python >build/agent/mp-build.log 2>&1
  printf 'import zta\rprint("ZTA_READY", zta.ButtonState())\r\004' |
    SDL_VIDEODRIVER=dummy timeout -k 5s 60s make run TARGET=pc-sim MODE=micro-python \
      >build/agent/repl.log 2>&1
  tr -d '\r' <build/agent/repl.log | grep -Fx 'ZTA_READY 0'
)
```

Run the [two-model regression](../micropython/tests/cnn.py) after generating both default camera models. It compares all five classifier results and the detector box for one known frame, then repeats the graphs in reverse order with timed calls. From the repository root, use the PC interpreter built above.

```bash
(
  set -euo pipefail
  { printf '\005'; cat micropython/tests/cnn.py; printf '\004\004'; } |
    ZTA_CAMERA="$PWD/SW/sim_pc/camera.bmp" SDL_VIDEODRIVER=dummy \
    timeout -k 5s 60s build/pc-sim/micro-python-release/sim_pc |
    tr -d '\r' | grep -Fx 'CNN PASS'
)
```

For C-level debugging use `make debug TARGET=pc-sim MODE=micro-python DEBUG=yes` or `make debug TARGET=fpga MODE=micro-python`. Break in the [native bindings](../micropython/ztachip_port/zta.c) or [C++ bridge](../SW/src/mpy.cpp). Native GDB steps through the interpreter and compiled functions. Test Python behavior with explicit assertions and output markers.

### 2.4 Standalone kernel tests

| Command | Where execution stops |
| --- | --- |
| `VERIFY_TIMEOUT=600 make verify TEST_KERNEL=simple` | Batch GDB stops at `vector_add_done`, checks all 20,480 INT16 sums and the HART and AXI schedule, detaches and exits. |
| `VERIFY_TIMEOUT=600 make verify TEST_KERNEL=resize` | Stops at `resize_done`. Compares 4,096 horizontal bytes and 2,048 vertical bytes with the host-generated reference. |
| `make verify TEST_KERNEL=canny` | The default verifier checks one full selected iteration at `kernel_passed`. Large images can take hours. Set an appropriate timeout. |
| `make sim TEST_KERNEL=simple` | Runs the custom check and leaves GDB open after the first result is ready. |
| `make sim TEST_KERNEL=resize` | Stops at the first horizontal dispatch. Use `continue` and then `resize-check`. |
| `make debug TARGET=verilator TEST_KERNEL=canny` | Uses the simulator debug scripts. The default debug script stops at `*main`. |
| `make run TARGET=verilator TEST_KERNEL=simple` | Repeats the firmware test with UART and LED output. Ctrl+C stops the launcher. |
| `make build TARGET=fpga TEST_KERNEL=all` | Builds one firmware image for all discovered tests without accessing a board. |

`make verify` and `make sim` select Verilator automatically. They need a `TEST_KERNEL`. For other goals supply `TARGET` explicitly. The HW simulator uses the [SoC RTL](https://github.com/ztachip/ztachip/tree/master/HW/src) and [VexRiscv CPU](../HW/riscv/xilinx_jtag/riscv.v), with a simulated debug transport, memory controller and vendor primitives. It models UART, LEDs and a pushbutton. Use PC Sim or a board for camera, display and networking.

**What a pass covers.** The [runner](../SW/tests/runner.cpp) executes selected modules alphabetically. It emits `RUN name` before each test and `PASS` after a successful return. One LED advances per module. `kernel_passes` increments only after a full sweep. A failure lights all four LEDs and stops at `kernel_failed`. The [suite](../SW/tests/README.md) tests CNN kernels and excludes the two full MobileNet applications. A successful `resize-check` covers the compact two-pass fixture. Later bitmap cases require the normal runner. `TEST_KERNEL=all` uses the default suite scripts. Run `simple` and `resize` separately for their additional GDB checks.

**Read simulator I/O.** The [launcher](../tools/verilator/devices.py) prints `Kernel UART and GPIO in` followed by a private directory under `/tmp`. While that session is alive, read `led` and `uart.out` there. Write `1` or `0` to `button` for press or release. Append bytes to `uart.in` to drive serial input. The simulated CPU must run to process the input. Save any required output before the launcher removes the directory. This directory belongs to one run.

**Choose a time limit.** By default `make verify` has no GDB time limit. A positive integer `VERIFY_TIMEOUT` is in seconds. It excludes the build, simulator startup and interactive `make sim`. A timeout is an incomplete test. Use a job deadline that also cleans up child processes. Do not enable Signal Tap triggers in `verify`.

### 2.5 FPGA firmware and board access

A cloud worker can compile any FPGA program. Running it requires a programmed board and access to its debugger. Obtain exclusive use of the board before resetting or loading it. See [Build and program the Arty](Vivado.md) for bitstream and flash setup. `make build TARGET=fpga` only builds software.

On a Linux lab machine with a Digilent adapter, run `sudo ./tools/openocd/setup-usb.sh` once if needed, reconnect the device and check `lsusb -d 0403:6010`. Close other JTAG clients. Use a separate UART terminal at 115200 baud, 8N1 for firmware output.

```bash
make config TARGET=fpga TEST_KERNEL=simple
make debug TARGET=fpga TEST_KERNEL=simple
```

The [launcher](../tools/openocd/launch.py) normally starts local OpenOCD on `localhost:3333`. The generated `board.gdb` connects to the RV32 CPU, resets and halts it, loads the matching ELF into RAM and continues. `debug` adds a temporary breakpoint at `*main`. `run` omits it. Both add `*kernel_failed` for standalone tests. They do not automatically load the simulator’s custom check commands.

| Connection | Shell command |
| --- | --- |
| Run the full test suite continuously | `make run TARGET=fpga TEST_KERNEL=all` |
| Reduce the JTAG clock to 5 MHz | `ZTA_JTAG_KHZ=5000 make debug TARGET=fpga TEST_KERNEL=simple` |
| Use a trusted local board configuration | `ZTA_OPENOCD_CONFIG="$HOME/boards/lab.cfg" make debug TARGET=fpga OPENOCD=127.0.0.1:3340 TEST_KERNEL=simple` |
| Connect through an existing private tunnel to a lab GDB server | `ZTA_AUTO_OPENOCD=no make debug TARGET=fpga OPENOCD=127.0.0.1:3334 TEST_KERNEL=simple` |

The default Digilent clock is 30,000 kHz. `ZTA_JTAG_KHZ` accepts 1–30,000 for the default configuration. `ZTA_JTAG_SERIAL` selects a Digilent adapter. `ZTA_OPENOCD_BIN` selects the OpenOCD executable. A custom configuration must provide a compatible TAP, CPU, memory map and reset behavior. A default local server can be reused when its Tcl service confirms `saxon.cpu0`. Check `~/.cache/ztachip/openocd-3333.log` for the default managed server. An existing remote server still receives the reset and load sequence. Disconnecting GDB may leave hardware running.

## 3. Modify the project

### 3.1 Change the application

Start from the path that selects the code you want to test. A file can compile successfully for one target and never be linked on another.

| Change | Where to edit | How to exercise it |
| --- | --- | --- |
| Bare-metal control flow | [main.cpp](../SW/src/main.cpp), [vision_ai.cpp](../SW/src/vision_ai.cpp) | Run on PC Sim, then build the FPGA application. |
| An existing processing node | [Gaussian node](../SW/apps/gaussian/gaussian.cpp), its [header](../SW/apps/gaussian/gaussian.h) and [kernel interface](../SW/apps/gaussian/kernels/gaussian.h) | Verify the graph and compare outputs on fixed input. |
| A reference implementation | [gaussian_ref.c](../SW/apps/gaussian/reference/gaussian_ref.c) and its [contract](../SW/apps/gaussian/reference/gaussian_ref.h) | Exercise the host path first, then rerun the matching standalone comparison. |
| A transfer, schedule or worker | [gaussian.m](../SW/apps/gaussian/kernels/gaussian.m) and [gaussian.p](../SW/apps/gaussian/kernels/gaussian.p) | Use `make verify TEST_KERNEL=gaussian` with an appropriate deadline. |
| An input, assertion or fixture | [Module test](../SW/apps/gaussian/test/test.cpp), [resize fixture recipe](../SW/apps/resize/test/test.mk) | Verify the affected module. Keep the original test when adding a regression case. |
| A hardware function | [HAL interface](../SW/hal/hal.h), [PC](../SW/hal/pc/hal.c), [FPGA](../SW/hal/fpga/hal.c), [Verilator](../SW/hal/verilator/hal.c) | Test each supported HAL. Check capability bits for optional devices. |
| A Python API | [C++ bridge](../SW/src/mpy.cpp), [MicroPython bindings](../micropython/ztachip_port/zta.c), [examples](../micropython/examples/edge_detection.py) | Build both interpreters and exercise the binding in the REPL. |

To try a different program, set `MAIN` in bare-metal mode. This example is a finite PC Sim smoke test. It uses the actual project build and the runtime without video.

```bash
(
  set -eu
  mkdir -p build/agent
  cat > build/agent/pc_check.cpp <<'EOF'
#include "hal/hal.h"
#include <cstdio>
int main() {
    if (HalInit() != ZtaStatusOk) return 1;
    std::puts("PASS PC initialization");
    return 0;
}
EOF
  make run TARGET=pc-sim MODE=bare-metal DEBUG=yes MAIN=build/agent/pc_check.cpp
)
```

Require `PASS PC initialization` and exit status zero. The selected program shares the target’s output path. Pass `MAIN` on each invocation to keep using it. Omit it on the next build to return to the stock main. For FPGA, use `make build TARGET=fpga MODE=bare-metal MAIN=path/to/main.cpp` with a board-appropriate entry point. The [RV32 entry support](../SW/hal/riscv/entry.c) supplies weak startup symbols for a custom main.

Call `HalInit()` once. Before video, check `HalHas(HAL_CAMERA | HAL_DISPLAY)` and the return from `HalVideoInit`. With a custom PC entry point pass explicit paths in `HalVideoConfig` where needed. Poll `CameraCaptureReady()` before `CameraGetCapture()`. Acquire a new `DisplayGetBuffer()` after each `DisplayUpdateBuffer()`. The HAL owns these buffers.

### 3.2 Connect a graph node

The [Gaussian node](../SW/apps/gaussian/gaussian.cpp) shows how a single graph can call different implementations. Its [kernel header](../SW/apps/gaussian/kernels/gaussian.h) maps `kernel_gaussian_exe` to `kernel_ref_gaussian_exe` when `ZTA_SIM` is defined. The RV32 path calls the generated implementation. Check the actual header of the module being changed.

- **Specify the contract.** Document input dimensions, channels, tensor format, stride, clipping, scale, signedness, rounding and saturation. Use `uintptr_t` for host addresses. Truncating a 64-bit PC pointer to RV32 width can corrupt a host test.
- **Implement the CPU path.** Keep reference outputs independent of accelerator buffers. Use known small examples to verify the reference itself. For floating-point tests, choose error limits before measuring and define how zero, infinities and NaNs are treated.
- **Implement the node.** Follow the local `Create`, `Verify`, `Execute` and `Cleanup` conventions. Validate the input and allocate the output and workspace in `Verify`. Pass `GetJobId(queue)` to the operation where the interface expects a job. Keep tensor and workspace storage alive through completion.
- **Wire the graph.** In the [application graph](../SW/src/vision_ai.cpp), connect producer output tensors to consumer inputs. Add nodes in dependency order. Check `graph.Verify()`, then `graph.Prepare()` before each run. `RunUntilCompletion()` blocks. For incremental execution repeat `Run(timeout)` while it returns `ZtaStatusPending`. Check `ZtaStatusOk` before using the result. Calling `Run` on an unprepared graph can return success without scheduling a node.
- **Link it on both targets.** Add the node and CPU reference to the host [CMake target](../SW/sim_pc/CMakeLists.txt). Add the required node sources and generated `apps/NAME/kernels/NAME.m.c` to `APP_SRCS` in [SW/makefile](../SW/makefile) for the FPGA application. Include reference objects there if the application needs them. Never add the raw `.m` or `.p` to the C++ compiler.
- **Expose Python only if required.** Add the native operation in the C++ bridge, match its signature in the port, define the MicroPython function object and add it to `zta_module_globals_table`. Test valid and invalid arguments. Keep Python examples outside generated interpreter sources.

See [Graph structure](visionai_programmer_guide.md#21-graph-structure), the [scheduler](../SW/base/graph.cpp) and the [ZTACHIP Programmer’s Guide](ztachip_programmer_guide.md) for graph and instruction semantics.

### 3.3 Register a standalone test

[Discovery](../SW/tests/modules.mk) and [standalone linkage](../SW/tests/standalone.mk) differ from application linkage. Use a module directory name starting with a lowercase letter and containing only lowercase letters, digits and underscores. This also matches the VS Code discovery rule. Names must be unique after uppercasing. `all` is reserved.

| Path under `SW/apps/NAME/` | Build rule |
| --- | --- |
| `test/test.cpp` | Registers the module. Define a C++ function `void run_NAME()`. Return after a successful pass. Report failure with `test_fail(index, expected, actual)`. |
| `test/*.cpp` and `test/*.c` | Direct children compile for the selected test. Put a separate host-only generator or test main under `test/host/`. |
| `kernels/OP.m` and `kernels/OP.p` | One matching stem per operation. The selected modules’ generated kernels and common initialization kernel are linked. |
| `reference/*.c` and `reference/*.cpp` | All modules’ reference implementations enter `libzta_ref.a`. The linker pulls needed objects. A broken reference can fail an unrelated build. |
| `*.cpp` at the module root | The selected module’s top-level C++ files are compiled. For example, `SW/apps/gaussian/gaussian.cpp`. |
| `test/files.txt` | List required filenames from `SW/fs`, one per line. The [embedder](../SW/fs/embed.py) builds the test file table. |
| `test/test.mk` | Optional fixture rules and extra dependencies. Write generated data under `$(OBJDIR)`. See [resize](../SW/apps/resize/test/test.mk). |
| `test/setup.gdb`, `test/debug.gdb`, `test/verify.gdb` | Optional per-module replacements for the corresponding default scripts. Each file is selected independently. |

For example, `TEST_KERNEL=simple` defines the C/C++ macros `TEST_KERNEL` and `TEST_KERNEL_SIMPLE`. The `all` selection defines `TEST_KERNEL`, `TEST_KERNEL_ALL` and every selected module flag. Make generates `test_modules.h`. Never edit this header by hand. Check `make list-kernels` and `make config` before debugging a missing module.

### 3.4 Edit the correct source

A kernel function offloads work to the accelerator. Its `.m` source describes RISC-V orchestration, transfers and launches with `>` instructions. Its `.p` partner describes the PCORE computation and local variables. Update both sides when a shape or lane layout changes.

For a mapped convolution, follow the [REMAP example](ztachip_programmer_guide.md#2541-four-maps-in-one-batch).
Keep the accumulator halves in `.p` and the table upload, `PACK32` order and map IDs in `.m`.
Check the [map-transition test](../SW/apps/cnn/test/fpu_maps.cpp) and compare the [replay tensors](../SW/apps/cnn/OPTIMIZATION.md#reproduce-the-tensor-checks) after a scheduling change.

The [kernel generator rules](../SW/makefile.kernels) create `.m.c`, `.m.h` and `.p.img` beside the originals. Use `.m.c` to set or interpret source breakpoints and `.m.h` to inspect register writes. Edit the originals. After the first standalone build, an optional expanded listing is available with the same host compiler.

```bash
make -C SW -f makefile.kernels apps/simple/kernels/vector_add.m.expanded.c \
  KERNEL_COMPILER="$PWD/SW/build/host/compiler/compiler"
```

Keep large buffers out of task-local storage. [RV32 task stacks](../SW/base/task.S) are 2,048 bytes apart. The build checks individual generated functions against a 1,920-byte limit. Nested calls and saved state also consume space.

After changing the compiler, shared headers, module list or trace layout, force regeneration before interpreting source tags. For example, `make rebuild TARGET=verilator TEST_KERNEL=simple` also forces a simulator rebuild. For an ordinary kernel edit, rerun `make verify` on that module. Avoid mixing generated sources from separate revisions.

## 4. Add a kernel from scratch

Build a small signed difference kernel called `delta`. The contract is `z[i] = x[i] - y[i]` for one vector per thread on each of two HARTs. Keep the inputs small enough that every result fits in INT16. This is a fixed-size test. A production API would also need to handle tails or reject incompatible lengths.

Run the following blocks in order from a clean checkout. They create a new module only. Stop if `SW/apps/delta` already exists. No project file edits are needed for the standalone test.

### 4.1 Build a CPU reference

Create the reference and a short host test. The two hand-calculated cases protect against reversing the operands in both implementations.

```bash
(
  set -eu
  mkdir SW/apps/delta
  cd SW/apps/delta
  mkdir reference kernels test
  cat > reference/delta_ref.h <<'EOF'
#pragma once
#include <stdint.h>
inline void delta_ref(const int16_t *x, const int16_t *y,
                      int16_t *z, int n) {
    for (int i = 0; i < n; ++i) z[i] = x[i] - y[i];
}
EOF
  mkdir test/host
  cat > test/host/check.cpp <<'EOF'
#include "../../reference/delta_ref.h"
int main() {
    const int16_t x[] = {4, -8}, y[] = {7, -10};
    int16_t z[2] = {};
    delta_ref(x, y, z, 2);
    return z[0] == -3 && z[1] == 2 ? 0 : 1;
}
EOF
  mkdir -p ../../../build/agent
  g++ -std=c++17 -Wall -Wextra test/host/check.cpp -o ../../../build/agent/check
  ../../../build/agent/check
)
```

A zero exit status means the host test passed. Putting its `main` under `test/host` keeps it out of the RV32 runner. For a test that also uses the PC HAL, use the [PC Sim entry point](#31-change-the-application) instead.

### 4.2 Define the interface and the PCORE operation

The C header defines the shared contract. With four PCOREs, 16 threads and eight lanes, each HART handles 512 elements. The C++ caller needs C linkage because Make compiles the generated `.m.c` as C.

```bash
(
  set -eu
  cd SW/apps/delta/kernels
  cat > delta.h <<'EOF'
#pragma once
#include "base/ztalib.h"
enum {
    TILE = NUM_PCORE * NUM_THREAD_PER_CORE * VECTOR_WIDTH,
    N_DELTA = 2 * TILE
};
#ifdef __cplusplus
extern "C"
#endif
void delta_run(uint32_t job, int16_t *x, int16_t *y, int16_t *z);
EOF
  cat > delta.p <<'EOF'
vint16 delta16::x[1];
vint16 delta16::y[1];
vint16 delta16::z[1];

_kernel_ void delta16::sub() {
    _VMASK = -1;
    z[0] = x[0] - y[0];
}
EOF
)
```

### 4.3 Schedule one tile per HART

The `.m` file runs on the RISC-V side after translation. It loads a distinct range for each HART, launches the PCORE code and queues a transfer back to DDR. The upper bound of a `MEM` slice is inclusive. `ztaTaskYield()` gives the other task a chance to issue work. It does not wait for a job to finish.

```bash
(
  set -eu
  cd SW/apps/delta/kernels
  cat > delta.m <<'EOF'
#include "delta.h"
#include "delta.p.img"

>DECLARE_MODULE;

typedef struct { uint32_t x, y, z; } Args;

static void tile(void *arg, int hart) {
    Args *a = (Args *)arg;
    int lo = hart * TILE;
    int hi = lo + TILE - 1;
    > DTYPE(INT16) PCORE(NUM_PCORE)[:].THREAD[:].delta16::x[:][:]
    >     <= DTYPE(INT16) MEM(a->x)[lo:hi];
    > DTYPE(INT16) PCORE(NUM_PCORE)[:].THREAD[:].delta16::y[:][:]
    >     <= DTYPE(INT16) MEM(a->y)[lo:hi];
    > EXE_LOCKSTEP(delta16::sub, NUM_PCORE);
    ztaTaskYield();
    > DTYPE(INT16) MEM(a->z)[lo:hi]
    >     <= DTYPE(INT16) PCORE(NUM_PCORE)[:].THREAD[:].delta16::z[:][:];
}

void delta_run(uint32_t job, int16_t *x, int16_t *y, int16_t *z) {
    Args a = {(uint32_t)x, (uint32_t)y, (uint32_t)z};
    ztaInitPcore(zta_pcore_img);
    ztaDualHartExecute(tile, &a);
    ztaJobDone(job);
}
EOF
)
```

### 4.4 Check every output

The test starts each output at an impossible value. It flushes before dispatch and after the queue reports completion. A mismatch preserves the first failing element. The runner owns initialization, serial output, LEDs and repetition.

```bash
(
  set -eu
  cat > SW/apps/delta/test/test.cpp <<'EOF'
#include "tests/test.h"
#include "../kernels/delta.h"
#include "../reference/delta_ref.h"

alignas(4096) static int16_t x[N_DELTA];
alignas(4096) static int16_t y[N_DELTA];
alignas(4096) static int16_t z[N_DELTA];
static int16_t expected[N_DELTA];

void run_delta() {
    for (int i = 0; i < N_DELTA; ++i) {
        x[i] = i - N_DELTA / 2;
        y[i] = i % 13 - 6;
        z[i] = INT16_MAX;
    }
    delta_ref(x, y, expected, N_DELTA);
    FLUSH_DATA_CACHE();
    delta_run(ztaGetNextJobId(0), x, y, z);
    while (!ztaIsJobQueueDone(0)) {}
    FLUSH_DATA_CACHE();
    for (int i = 0; i < N_DELTA; ++i)
        if (z[i] != expected[i]) test_fail(i, expected[i], z[i]);
}
EOF
  make list-kernels | grep -x delta
  make config TARGET=verilator TEST_KERNEL=delta
  VERIFY_TIMEOUT=600 make verify TEST_KERNEL=delta
)
```

Expect `PASS delta, one complete iteration` and status zero. The comparison runs on the simulated CPU. A pass covers 1,024 results with this configuration. It does not add a node to a full application. Use [the integration checklist](#32-connect-a-graph-node) for that.

### 4.5 Prove the test catches a defect

In this new example only, temporarily change the subtraction in `delta.p` to addition. Run `VERIFY_TIMEOUT=600 make verify TEST_KERNEL=delta` again. Require a nonzero exit at `kernel_failed` with index 0, expected −506 and actual −518 on the four-core configuration. A compiler error or timeout does not count. Restore the subtraction, rerun the test and require a pass. Keep the original deterministic test in the suite.

## 5. Debug a running program

### 5.1 Open the right session

| Launch | Debugger and initial state |
| --- | --- |
| `make debug TARGET=pc-sim MODE=bare-metal DEBUG=yes` | Host GDB executes `start` and stops in the native program. Use ordinary GDB commands. |
| `make debug TARGET=fpga TEST_KERNEL=simple` | RISC-V GDB loads the firmware through OpenOCD and stops at the entry address of `main`. |
| `make sim TEST_KERNEL=simple` | RISC-V GDB connects to a new local simulator, stops at `vector_add_done` and runs `vector-add-check`. |
| `make sim TEST_KERNEL=resize` | Stops at the first matching horizontal dispatch. A fallback stops at `kernel_resize_exe` if the pattern moved. |
| `make sim TEST_KERNEL=simple TAP=manual` | Runs the setup and Signal Tap scripts, skips the automatic debug script and gives control at the initial CPU stop. |

[run_gdb.py](../tools/verilator/run_gdb.py) loads the ELF into the simulator before attaching GDB on a temporary loopback port. Do not issue `load` or `monitor reset halt` on this transport. Start a fresh session to reload changed firmware. The [simulator GDB server](../tools/verilator/gdb.hpp) supports single stepping, register and memory access, Ctrl+C and up to eight aligned instruction breakpoints. It has no data watchpoints. A source breakpoint may use several slots.

The standard RV32 launchers source [zta.py](../tools/gdb/zta.py). Use `help zta` to check. If starting your own RV32 session from the project root, load the matching ELF with `file` and use `source tools/gdb/zta.py` once. Under `make sim` the GDB working directory is `tools/verilator`. Use `pwd` before sourcing additional scripts. Only source code from a trusted checkout.

**How this maps to VS Code.** The [extension](../tools/vscode/project.js) discovers modules with `make list-kernels`, queries `make config` for `PROGRAM` and resolves the RV32 debugger with `make zta-gdb`. It uses the [Make build tasks](../tools/vscode/build.sh), then sets up its own GDB session. It loads `zta.py` and a [GDB adapter](#84-optional-structured-inspection) for the accelerator panels. Its initial stop can differ from a module’s CLI debug script. To reproduce a panel observation, match the binary, stop location, HART, core, thread and capture mode.

### 5.2 Inspect one verified sum

Launch `make sim TEST_KERNEL=simple`. Wait for the success line and the GDB prompt. In the default four-core build the final tile left on HART 0 is block 8. It starts at element `8 × 2048 = 16384`. The first lane of core 0, thread 0 should agree with that DDR element.

```gdb
zta where
zta status
zta symbols vadd
zta vm 0
zta core 0
zta thread 0
zta print vadd::x[0]
zta print vadd::y[0]
zta print vadd::z[0]
p data.x[16384]
p data.y[16384]
p data.z[16384]
p data.expected[16384]
x/8hd &data.z[16384]
zta log 8
zta profile source
zta profile pending 30
```

Expect `6144 + 1000 = 7144` in lane zero and in DDR. If the inputs differ, inspect the block address, lane order and HART. If the input lanes agree but the result lane differs, inspect the `.p` operation and mask. If the result lane agrees but DDR differs, check the store range, completion wait and cache handling. This is one localization check. Keep the full 20,480-element comparison.

End an interactive simulator session with `detach`, then `quit`. Continuing from `vector_add_done` runs the firmware comparison. The runner then repeats. The temporary breakpoint is already gone, so set another stop first if you want to observe the next pass.

### 5.3 Stop at a dispatch and at completion

Run `make sim TEST_KERNEL=resize`. The [debug script](../SW/apps/resize/test/debug.gdb) finds the first horizontal launch in [resize.m](../SW/apps/resize/kernels/resize.m). Use the following commands when stopped there. The line numbers refer to the current source. Check the file again after editing.

```gdb
zta where
info breakpoints
zta break resize.m:226
enable once $bpnum
continue
zta where
continue
resize-check
x/16ub &resize_output[0][0]
zta profile all 127
```

The first `continue` reaches the vertical launch. The second reaches `resize_done`. Check the function after every stop. If you see `kernel_failed`, switch to [failure diagnosis](#101-diagnose-a-failed-test). `enable once $bpnum` disables the last breakpoint after one hit. If several independent breakpoints were created, inspect and manage each number.

**A dispatch breakpoint stops the RISC-V CPU.** It can occur before the command is issued or within optimized setup code. Previously submitted jobs can still be running. A `BARRIER` orders accelerator commands. For a final result, break after the CPU’s queue wait and cache flush, as in [small.cpp](../SW/apps/resize/test/small.cpp). Stopping inside a measured region can change timing. Repeat measurements in a fresh uninterrupted session.

### 5.4 Standard GDB commands for agents

Use these commands with PC Sim or RISC-V GDB as indicated. For the complete GNU command set, use `help all` in the installed GDB or the [GNU GDB manual](https://sourceware.org/gdb/current/onlinedocs/gdb.html/). Methods for inspecting the accelerator follow in Section 6.

| Command | Effect and practical use |
| --- | --- |
| `help COMMAND`, `apropos WORD` | Read command syntax or search installed commands. Use `help zta profile` for registered reports. |
| `pwd`, `info files`, `show architecture` | Check script paths, loaded executable, sections and architecture before trusting addresses. |
| `file PATH`, `set substitute-path OLD NEW` | Load local symbols before connection or remap a relocated source prefix. A path remap cannot fix mismatched binaries. |
| `target remote HOST:PORT` | Connect to a server using the already selected local ELF. Make connects automatically. Use only for a separately managed session. |
| `set arch riscv:rv32`, `monitor reset halt`, `load` | The FPGA launcher selects RV32, resets and halts the CPU, then writes the ELF into target memory. This changes board state. Use the launcher once per session. |
| `start`, `run ARGS` | Native process only. Start at main or run from the beginning. On the managed remote targets use `continue`. |
| `break FUNC`, `break FILE:LINE`, `break *ADDRESS` | Create a persistent function, line or exact instruction breakpoint. A C++ overloaded function can resolve to several locations. |
| `tbreak *kernel_passed`, `tbreak *kernel_failed` | Stop once on the next completed sweep or firmware failure. Check existing temporary stops before adding duplicates. |
| `info breakpoints`, `disable 3`, `enable 3`, `delete 3` | List, suspend, reactivate or delete a breakpoint by its GDB number. Never assume a fixed number across sessions. |
| `condition 3 hart == 1`, `ignore 3 4` | Stop only for HART 1 if `hart` is available in that frame, or skip four hits. Remote conditions can be expensive. |
| `continue` or `c`, Ctrl+C | Resume, or interrupt a running target. During a Signal Tap hold use the tap client to release the clocks. |
| `step`, `next`, `finish`, `until LINE` | Enter a source call, step over it, run to the caller, or advance to a line in the current frame. Optimized source can move nonlinearly. |
| `skip -gfile *.m.h`, `info skip` | Skip generated header functions during source stepping and inspect the skip rules. Breakpoints still work. Macros can still map to multiple instructions in the generated C. |
| `stepi`, `nexti`, `x/6i $pc`, `disassemble /s FUNC` | Step a CPU instruction, step over an instruction call, show upcoming instructions, or relate source to assembly. These do not single-step a PCORE lane. |
| `bt`, `bt full`, `frame 1`, `up`, `down` | Inspect callers and select the frame that owns a pointer or argument. Use `frame 0` to return to the innermost frame. |
| `info args`, `info locals`, `info registers pc sp`, `info threads` | Inspect function state, the CPU and GDB threads. Accelerator HARTs and PCORE threads have separate selectors. |
| `list`, `info line *$pc`, `info address NAME` | Check the current source, line address range and symbol location. |
| `p EXPR`, `p/x EXPR`, `p/d EXPR`, `ptype TYPE`, `whatis EXPR` | Inspect a C/C++ value, force hex or decimal, or inspect types. Use passive expressions. Calling target functions can change execution. |
| `set $i = 16384`, `p data.z[$i]` | Store a debugger convenience variable and inspect an element. Avoid changing target variables while collecting evidence. |
| `x/16ub PTR`, `x/8hd PTR`, `x/8xw PTR`, `x/4fw PTR` | Inspect unsigned bytes, signed 16-bit values, hexadecimal 32-bit words or FP32 values. GDB accepts the format and unit in either order. |
| `dump binary memory FILE START END` | Save bytes from START up to but excluding END. Use a known allocated buffer at a stable stop. |
| `set pagination off`, `set confirm off`, `set remotetimeout 120` | Disable paging, suppress confirmations in controlled scripts and set a remote response limit in seconds. A response timeout is separate from a job deadline. |
| `commands N`, `silent`, `end` | Define commands for breakpoint N. Put `silent` first to suppress the stop message. A final `continue` resumes automatically. Avoid auto-resuming the failure stop. |
| `python`, `end` | Run a multiline Python block in a Python-enabled GDB. Use `gdb.parse_and_eval` for a target expression and `gdb.execute` for a debugger command. See [batch capture](#82-capture-a-validated-pending-report). |
| `source FILE`, `-batch -x FILE` | Execute a command file from GDB or at startup. Explicitly raise errors on mismatches. A printed warning alone need not make GDB fail. |
| `detach`, `quit`, `quit 1` | Disconnect, exit, or exit with failure. A detached board can resume. The simulator launcher cleans up its child. |

### 5.5 What the launcher adds

The [default setup](../tools/verilator/setup.gdb) sources the ZTA commands and sets a temporary failure stop. [Default debug](../tools/verilator/debug.gdb) runs to main. [Default verify](../tools/verilator/verify.gdb) runs to `kernel_passed` and checks the actual PC. A custom file **replaces** the corresponding default. Preserve required setup and failure stops when writing your own.

| Additional GDB command | Availability and checks |
| --- | --- |
| `vector-add-check` | [Simple setup](../SW/apps/simple/test/setup.gdb) defines it. At `vector_add_done` the [checker](../SW/apps/simple/test/check.py) validates alternating launches, AXI beats and overlap, then reads every result. Requires the simple simulator trace from that run. |
| `resize-check` | [Resize setup](../SW/apps/resize/test/setup.gdb) defines it. At `resize_done` it compares both DDR buffers with `expected.bin` beside the ELF. A mismatch reports the first coordinate, reference and actual byte for each affected pass. |

On a board or in `TEST_KERNEL=all`, use runner breakpoints and the relevant module’s data. The simulator-only checks are not automatically available. For custom batch verification, stop at a named completion function, verify the actual stopping PC, read the expected amount of data, raise `gdb.GdbError` on a short read or mismatch, and detach after success.

### 5.6 Check symbols without launching a target

If a worker cannot launch native inferiors, it can still inspect debug information. Run each example after building the corresponding program. The first checks native source locations. The second resolves PCORE symbols and an instruction breakpoint offline. Neither example runs the firmware or reads live registers.

```bash
(
  set -eu
  make build TARGET=pc-sim MODE=bare-metal DEBUG=yes
  gdb -q -nx -batch build/pc-sim/bare-metal-debug/sim_pc \
    -ex 'info line main' -ex 'info line Graph::Verify'
)
```

```bash
(
  set -eu
  make build TARGET=verilator TEST_KERNEL=simple
  RVGDB="$(make -s zta-gdb TARGET=verilator)"
  "$RVGDB" -q -nx -batch tools/verilator/build/simple/firmware/simple.elf \
    -ex 'source tools/gdb/zta.py' -ex 'info line vector_add_done' \
    -ex 'zta symbols vadd' -ex 'zta break vector_add.m:29' -ex 'info breakpoints'
)
```

`-q` omits the startup banner. `-nx` skips initialization files. `-ex` runs one command in sequence. `-batch` exits at the end of the command list and reports command errors. Check the expected symbols in the output as well as the status code.

## 6. ZTACHIP GDB reference

Use this section for breakpoints and inspection. Continue to [trace and profiles](#7-read-the-trace-and-measure-a-kernel), [structured replies](#8-automate-gdb-and-collect-json) or [Signal Tap](#9-freeze-the-hw-simulator-with-signal-tap) for the other command groups.

[tools/gdb/zta.py](../tools/gdb/zta.py) registers the common RV32 commands. `[ARG]` in a syntax table means optional. In a real variable expression, brackets select an actual array index. Use zero-based indices, decimal or `0x` hex for addresses and coordinates. Trace window lengths are decimal. Keep symbol expressions together without spaces. Use the exact spelling and case shown by GDB.

### 6.1 Help, status and source mapping

| Command | Arguments and effect |
| --- | --- |
| `zta` | Print short usage for the core commands. `help zta` also lists loaded extensions. `help zta pcore` shows the full signature for one command. |
| `zta status` | Read the number of free DP instruction slots, pending indications and the circular trace state. Report snapshot support, wrapping, first-write or completion support and compact mode when available. Leaves both FIFOs intact. |
| `zta break FILE.m:LINE` | Find a `>` instruction and set a RISC-V breakpoint on its generated macro. Use a positive source line. A continuation line maps to the instruction start. If a basename is ambiguous, use a path such as `apps/resize/kernels/resize.m:226`. |
| `zta where` | Show the selected frame’s PC, function, original instruction, generated file and macro when mapped. A stop in the test or ordinary C++ source reports that it is outside generated kernel code. |

**Try an instruction breakpoint.** Start a separate session with `make sim TEST_KERNEL=simple TAP=manual`. Run the following before the benchmark begins.

```gdb
zta break vector_add.m:29
enable once $bpnum
continue
zta where
info breakpoints
zta status
zta log 8
```

In this checkout, [line 29](../SW/apps/simple/kernels/vector_add.m#L29) maps to `vector_add.m.c:33` and `ZTA_EXE_29()`. The original line is a source label. The generated C location is what GDB resolves through DWARF. If optimization produces several locations, some can be skipped or split into exact PC breakpoints. Use `info breakpoints` to check. End this diagnostic session and run `make verify TEST_KERNEL=simple` again before trusting the performance checks.

**Reading the ELF.** The compiler assigns one-based module and command numbers. `LOG_ID = (module << 9) | command`. Module numbers run from 1 to 127, commands from 1 to 511. One source instruction can issue more than one command. Reordering modules can renumber tags. IDs are meaningful with the matching ELF. For example, this build maps 7171 to `vector_add.m:29`.

```bash
(
  set -eu
  elf=tools/verilator/build/simple/firmware/simple.elf
  readelf -SW "$elf" | grep -F '.zta.'
  readelf -p .zta.trace "$elf" | grep -F 'vector_add.m:'
  readelf -p .zta.symbols "$elf" | grep -F 'vadd::'
)
```

`.zta.trace` maps hardware tags to source. `.zta.symbols` describes private, shared and accumulator variables. `.zta.iregs` contains named integer and pointer slots when emitted. Ordinary C/C++ types and structure offsets come from DWARF. Preserve the unstripped ELF, matching original and generated sources, and [hardware configuration](../HW/src/config.vhd).

### 6.2 Select and inspect PCORE symbols

Two accelerator contexts are called HARTs in the scheduler and VMs in the CLI. They are distinct from native GDB threads. A PCORE is a processing core inside a context. Each worker thread operates on vector lanes. Shared storage belongs to the selected VM and core, with no thread dimension.

| Command | Interpretation |
| --- | --- |
| `zta vm [N]` | Select HART 0 or 1. |
| `zta core [N]` | Select a zero-based core. The selector accepts 0–31. The read checks the actual hardware count, four in the default build. |
| `zta thread [N]` | Select thread 0–15. A compact eight-thread class only permits 0–7 on read. |
| `zta symbols [TEXT]` | List ELF variables whose qualified names contain the case-sensitive substring. Shows dimensions, storage kind, base element, vector slot, lane count or register. No target read is required. |
| `zta print CLASS::NAME [TYPE]` | Read the chosen symbol in the selected context. For duplicate class names use `FILE.m!CLASS::NAME`. Supply indices to select a row, vector or lane. |
| `zta print PTR->FIELD [TYPE]` | Read a numeric scratch field using a variable in the selected RV32 frame. Also accepts `TYPE@OFFSET->FIELD`. |

The three selectors start at zero. Each without an argument prints the current selection. Changing one leaves the other two unchanged. Set all three explicitly in scripts. Raw reads below take their own coordinates. An ELF symbol tells you where storage was allocated. Other kernels may have overwritten that storage since the operation of interest.

At `resize_done` in `make sim TEST_KERNEL=resize`, try the following after `resize-check`.

```gdb
zta symbols resize_box
zta vm 0
zta core 0
zta thread 0
zta print resize_box::scale
zta print resize_box::p_out
zta print resize_box::outbuf[0] x16
zta print resize_box::_A[0] x32
zta pcore 0 0 shared 520 8 x16
zta ireg 0 0 0 0 i13
zta preg 0 0 0 1 x13
```

In the tested build, `scale` was I0 = 8. `p_out` was P1 = `0x1041`. Bit 12 selects shared memory. The low 12 bits give vector index 65. With eight elements per vector, element 520 starts `outbuf[0]`. Check this mapping in your ELF. Pointer reads do not dereference the value.

For vector arrays the final optional index selects a lane. `zta print vadd::z` reads all four vectors, `zta print vadd::z[0]` reads eight lanes, and `zta print vector_add.m!vadd::z[0][0]` reads one value. A symbol read shows at most 256 elements. Narrow large arrays by indexing. Temporary operands with no persistent class symbol cannot be recovered by name.

### 6.3 Raw memory and register commands

Halt all CPU threads before reading accelerator state. `127/127` free slots alone does not prove completion. The reader checks the busy flag and FIFO, waits briefly for two quiet samples, then checks again. A read can be refused if a task arrives or a device lacks the required inspection capability. Prefer a known post-completion breakpoint. Use one debugger per target.

| Syntax | Units, defaults and limits |
| --- | --- |
| `zta pcore VM CORE THREAD [INDEX [COUNT [TYPE]]]` | Private 16-bit elements by index. Default index 0, count 8, type `i16`. Thread 0–15 has indices 0–127. For the eight-thread layout use `T/8`, T = 0–7, indices 0–255. |
| `zta pcore VM CORE shared [INDEX [COUNT [TYPE]]]` | Shared 16-bit elements, indices 0–2047. Same defaults. Both PCORE forms allow 1–256 elements within the selected area. Formats are `i16`, `u16`, `x16`, `fp16` and `bf16`. |
| `zta xreg VM CORE THREAD SLOT [TYPE]` | Read one eight-lane accumulator vector. Slots 0–7 for 16 threads, 0–15 with `T/8`. Each lane is 32 bits. Default `i32`, also `u32` or `x32`. Rows are labeled `slot.lane`. |
| `zta ireg VM CORE THREAD [SLOT [TYPE]]` | Read I0–I3 or one slot 0–3. Default signed `i13`. Use a numeric thread 0–15. |
| `zta preg VM CORE THREAD [SLOT [TYPE]]` | Read P0–P3 or one slot 0–3. Default `x13`. Raw integer and pointer commands accept `i13`, `u13`, `x13` and their `16` aliases. Values remain 13 bits. Provide a slot before the type. |
| `zta sram BYTE_OFFSET [COUNT [TYPE]]` | Scratch address in bytes. Either 0–32767 or `0x40000000`–`0x40007fff`. Default 8 elements of `x32`. Count 1–256. Respect element alignment and keep the entire range inside 32 KiB. |

`i` means signed integer, `u` unsigned and `x` hexadecimal. Scratch supports these three formats at 8, 16 and 32 bits, plus `fp16`, `bf16` and `fp32`. Changing a format reinterprets bytes. It does not convert the underlying data.

```gdb
zta pcore 0 0 0 24 8 x16
zta pcore 1 0 shared 8 8 i16
zta xreg 0 0 0 0 x32
zta ireg 0 0 0
zta preg 0 0 0
zta sram 0 8 i32
zta sram 0x40003000 8 fp32
```

Use `zta pcore 0 0 3/8 0 8 i16` or `zta xreg 0 0 3/8 8 x32` only for a compact worker layout. A named integer can occupy a P register. Check `zta symbols` for the actual allocation and the declared pointer scale. The hardware probe implements readback using a selector. Random register writes can interfere with the application.

### 6.4 Scratch structures and DDR variables

| Command | Result |
| --- | --- |
| `zta fields PTR` | Read the pointer value in the selected frame and list named fields, types and byte offsets from the start of scratch. |
| `zta fields TYPE@OFFSET` | Compute the same layout from a known DWARF type and byte base, even if the pointer variable was optimized out. |
| `zta print ws->y2[0]` | Read a complete row using its declared numeric type. |
| `zta print projection_ws@0->o[0][0] x32` | Reinterpret two adjacent 16-bit values as one aligned 32-bit word. |

In the [vision projection kernel](../SW/apps/llm/kernels/vlm.m), `ws` is a scratch pointer and offset zero is valid. With the corresponding kernel linked, use `zta break vlm.m:347`, continue to the projection barrier, then check `zta where`. Wait for idle and inspect the workspace before reuse.

```gdb
zta fields projection_ws@0
zta print projection_ws@0->y2[0][0]
zta sram 0x3000 1 fp32
zta print projection_ws@0->scale[0]
zta sram 0x48c0 1 fp32
```

The symbolic and raw values in each pair should agree. The type describes 18,816 bytes in this build. If `ws` is available, `zta fields ws` and `zta print ws->scale[0]` use the current frame. Use a single `->` followed by field names, dots and zero-based constant array indices. Bit fields, pointer chasing and dynamic indices are unsupported. An explicit format must divide the selected byte range exactly and be naturally aligned.

**DDR uses ordinary GDB.** Use `p &data.z[0]` for the array address, `p data.z[0]` for the first result, `p ptr` for a pointer value and `p &ptr` for the storage holding that pointer. Read with `x/8hd ptr` or `x/16xb &data.z[0]`. A low integer can be a scratch offset or a CPU address. Resolve the address space from the declaration and call site before reading. There is no `zta ddr` command.

At the clean `vector_add_done` stop, export exactly the output bytes with the following GDB command. In a simulator session this writes under `tools/verilator/build/simple`.

```gdb
dump binary memory build/simple/z.bin &data.z[0] (&data.z[0]+20480)
```

Check for 40,960 bytes. Interpret pairs as little-endian signed INT16. Replace the hard-coded bound if the vector length changes.

## 7. Read the trace and measure a kernel

### 7.1 Capture and inspect events

All trace and profiling commands require a halted RV32 target. The current design uses a circular buffer containing the newest 127 records. Start with `zta status`. Look for `snapshot reads` and `DP first writes`. For every command below, `N` is a decimal **record count** from 1 through 127. Omitting it selects all retained records. One record can produce several displayed events.

| Command | Effect |
| --- | --- |
| `zta log` | Read the retained history from oldest to newest. Modern snapshot reads preserve the records. |
| `zta log N` | Show the newest N records in chronological order. Try `zta log 12` at a breakpoint. |
| `zta log on` | Resume recording without discarding history. It does not resume the CPU. |
| `zta log off` | Pause recording and keep history. Later activity is absent until recording resumes. |
| `zta log clear` | Discard captured records and the overwrite warning. Recording remains in its current state. Save evidence before clearing. |

**To isolate a new test**, stop at a known idle boundary, save the old log, clear it, ensure recording is on, and run to a named completion point. Do not clear, pause or step through an existing benchmark that relies on an uninterrupted trace.

The Cycle column starts at the first timed record in the selected window. A short window and the full log can show different cycle numbers for the same event. The 17-bit timer wraps every 131,072 clocks. The decoder assumes consecutive timed records are less than one wrap apart. A long halt or quiet interval can make elapsed time ambiguous. PRINT records carry data and have no timestamps.

The VM column identifies the issuing context when available. DDR busy flags are shared. A transfer descriptor can be attributed to a HART, but one DDR busy interval can cover multiple transfers. `active at first sample` means work may have started before the retained window. `launched while busy` means more than one launch can share a busy interval. A single final idle transition does not prove each launch’s finish time.

A snapshot waits briefly for activity to settle, then captures the trace even if the accelerator remains busy. In the simulator, debugger reads can advance hardware clocks. If the log reports that the accelerator is still active, label the snapshot as partial. On a legacy consuming FIFO, stop recording before reading, preserve the first dump and avoid indexed reads, profiling or repeated polling of the log.

### 7.2 Choose a profiling report

| Command | What to look for |
| --- | --- |
| `zta profile [N]` | Busy clocks and percent for compute and memory. Transfer rows also show active time and width-weighted bandwidth. |
| `zta profile source [N]` | Count, minimum, maximum, average and total cycles for complete, unambiguous PCORE and FPU intervals across both VMs. Partial, overlapping or untagged spans appear separately. Transfer rows count issues by source. |
| `zta profile overlap [N]` | Simultaneous PCORE and DDR, PCORE and FPU, FPU and DDR, both VMs, and all monitored units idle. DDR combines reads and writes. VM activity covers compute and local memory. |
| `zta profile stalls [N]` | PCORE and FPU idle gaps with concurrent units and all-idle clocks. A gap touching a window edge can extend beyond it. Concurrent activity alone does not identify the cause. |
| `zta profile pending [N]` | Group issue-to-first-write waits by tag, HART and route. Reports measured and missing samples separately. |
| `zta profile pending [N] --json` | Same snapshot as a machine-readable report, plus individual transfers and estimated read timing. `json` is also accepted. |
| `zta profile all [N]` | Run the five text reports on a single full-capture snapshot. Use this to compare reports over exactly the same interval. |

**Choose a compatible capture.** The [simple setup](../SW/apps/simple/test/setup.gdb) selects compact capture on supported hardware to preserve the full benchmark. Memory edges between transaction events are omitted. Use `zta profile source`, `zta profile pending` and the AXI CSV there. Summary, overlap, stalls and all reject compact traces. `TAP=manual` still loads the setup file. Use a fresh `resize` or `delta` session to exercise full capture. Clearing the ring does not reset the capture mode.

Most profiles need two timed samples at distinct cycles. The window spans the first to last timed sample. Activity after the last sample is not extrapolated to the breakpoint. GDB reads `main_clock_c` from [config.vhd](../HW/src/config.vhd) or its mirror `MAIN_CLOCK_HZ` from [config.h](../SW/base/config.h). If both are missing, GDB marks the historical 125 MHz assumption. For HW-sim use the [RTL clock in the run log](../tools/verilator/README.md#main-clock). Convert cycles to microseconds by multiplying by 1,000,000 and dividing by the clock frequency. Check that frequency against the hardware or simulator settings.

### 7.3 Distinguish waiting from data movement

**Pending** starts at dispatch and ends at the first accepted destination write observed by the Data Plane (DP). It includes startup and queueing. This marker does not establish when the last byte reached external memory. The decoder compensates for the observation pipeline and estimates the first read up to four clocks before the first write, never before issue.

The hardware tracks PCORE and scratch destinations separately per HART. Both HARTs share the DDR write counter. If a newer request supersedes a pending one, a marker is missing, logging was interrupted or the ring wrapped, the delay can be unknown. Never count an unknown as zero or assign the next idle edge to an arbitrary transaction. The log can measure a wait without measuring the transfer’s complete duration.

| Metric | How to interpret it |
| --- | --- |
| Busy | Fraction of the sampled window with the engine busy. Includes pending time. The same engine active on both HARTs counts once. Different rows can overlap and sum above 100%. |
| Active | Fraction attributed to moving data after excluding pending. Missing or ambiguous edges can give a range. |
| Bandwidth | Active intervals weighted by endpoint bus width divided by the maximum DP bus width. Each endpoint is evaluated separately. |
| Pending total | Sum of measured issue delays. Overlapping waits add together. It is possible for the total to exceed the observation window. |

In `DDR V8 X2 -> PCORE V8 X2`, V8 means eight elements and X2 means two bytes per element. Each element is 16 bits and the endpoint is 128 bits wide. V8 X1 uses 8-bit elements on a 64-bit endpoint. With a 128-bit maximum, 400 active clocks at 64 bits in a 1,000-clock window give 40% active time and 20% bandwidth. A dash means unavailable. Preserve the bounds when the CLI displays a range.

### 7.4 Verify a performance hypothesis

Use the same workload, revision, clock and DDR model for the baseline and candidate. Make one change at a time. A timing improvement only counts after the numerical check still passes.

- **High compute utilization with little idle time.** Compare `zta profile source` for the same launch counts. Check inner-loop work, vector lane use and redundant operations.
- **Low compute utilization with sustained memory activity.** Compare transfer width and traffic volume. Check contiguity, reuse and tile shape. Test whether the second HART overlaps transfers with computation.
- **High busy time with low active time.** Inspect the pending groups, measured coverage and queue order. A high total may simply mean more transfers. Compare averages and counts as well.
- **Long all-idle gaps.** Inspect the RISC-V submission loop and synchronization points. Check for an incomplete trace before blaming firmware.

For `simple`, [check.py](../SW/apps/simple/test/check.py) filters accepted AXI beats to the input and output arrays. Active cycles are the union of read and write cycles. In one run, 6,090 of 7,374 cycles contained a read, a write or both (82.6%). Subtract simultaneous cycles once when combining reads and writes. Use raw counts because the displayed percentages are rounded. The payload is `20480 × 3 × 2 = 122880` bytes. The printed efficiency uses the busier data channel for this two-read, one-write workload. The AXI measurement and the DP profile use different windows and signals. Neither directly measures physical DDR pin utilization.

```bash
VERIFY_TIMEOUT=600 make verify TEST_KERNEL=simple DDR="--profile gen1 --strict-axi"
VERIFY_TIMEOUT=600 make verify TEST_KERNEL=simple DDR="--profile ghrd"
```

The default kernel model is `gen1`, 800 MT/s ×32. `ghrd` models the Arty memory interface at about 666.7 MT/s ×16. The internal AXI width remains 128 bits. `--strict-axi` makes a 4 KiB burst crossing fail. Save `tools/verilator/build/simple/axi.csv`, `axi.csv.json`, the `axi-x32.svg` or `axi-x16.svg` timeline and stdout **before the next run**. The CSV is overwritten. See [model options and limitations](../tools/verilator/README.md#choose-a-ddr-configuration).

## 8. Automate GDB and collect JSON

### 8.1 Run a test with an exit condition

Prefer `make verify` for a routine regression. Use Bash `pipefail` when piping through `tee` so a failing Make process cannot be hidden. Require both process success and the expected test result. As a second check, save the revision, build selection and exact comparison.

```bash
(
  set -euo pipefail
  mkdir -p build/agent
  git rev-parse HEAD > build/agent/revision.txt
  git status --short > build/agent/worktree.txt
  make config TARGET=verilator TEST_KERNEL=resize > build/agent/config.txt
  VERIFY_TIMEOUT=600 make verify TEST_KERNEL=resize 2>&1 | tee build/agent/resize.log
  grep -Fx 'PASS resize, 6144 pixels checked against the PC reference' build/agent/resize.log
)
```

Use the module’s actual pass line. For default verification this is `PASS NAME, one complete iteration`. A line containing only `PASS` on UART covers one completed module. The next module can still fail.

### 8.2 Capture a validated pending report

This example runs unattended on a provisioned Linux worker with GNU `timeout`. It uses the normal simulator launcher, setup and AXI trace. The small wrapper adds [GDB batch mode](https://sourceware.org/gdb/current/onlinedocs/gdb.html/Mode-Options.html). `TAP=manual` leaves execution under the control of the supplied command file. Run it from the repository root. It writes only under `build/agent/simple` in addition to the usual build outputs.

```bash
(
  set -eu
  unset TRIGGER
  export ZTA_CAPTURE="$PWD/build/agent/simple"
  mkdir -p "$ZTA_CAPTURE"
  RVGDB="$(make -s zta-gdb TARGET=verilator)"
  export RVGDB
  test -x "$RVGDB"
  cat > "$ZTA_CAPTURE/gdb-batch" <<'SH'
#!/bin/sh
exec "$RVGDB" -batch "$@" -x "$ZTA_CAPTURE/capture.gdb"
SH
  chmod +x "$ZTA_CAPTURE/gdb-batch"
  cat > "$ZTA_CAPTURE/capture.gdb" <<'GDB'
continue
vector-add-check
python
import gdb, json, os
from pathlib import Path
raw = gdb.execute("zta profile pending 127 --json", to_string=True)
r = json.loads(raw)
if r.get("schema") != "zta.pending.v1" or "error" in r:
    raise gdb.GdbError(str(r.get("error", "unexpected schema")))
out = Path(os.environ["ZTA_CAPTURE"])
(out / "pending.json").write_text(json.dumps(r, indent=2) + "\n")
s = r["summary"]
if r["window"]["wrapped"] or not r["first_writes"]:
    raise gdb.GdbError("Need a complete first-write capture")
if not s["measured"] or s["missing"] or s["measured"] != s["count"]:
    raise gdb.GdbError("Incomplete first writes. Inspect pending.json.")
print("MEASURED", s["measured"], "MAX", s["max_cycles"])
end
detach
GDB
  rm -f "$ZTA_CAPTURE/pending.json"
  timeout --signal=INT --kill-after=30s 600s make sim TEST_KERNEL=simple TAP=manual GDB="$ZTA_CAPTURE/gdb-batch" \
    > "$ZTA_CAPTURE/session.log" 2>&1 || { tail -40 "$ZTA_CAPTURE/session.log"; exit 1; }
  grep -F 'PASS simple, 20480 INT16 sums checked' "$ZTA_CAPTURE/session.log"
  test -s "$ZTA_CAPTURE/pending.json"
  python3 - "$ZTA_CAPTURE/pending.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
print(r["window"], r["summary"], r["warnings"])
for g in r["groups"][:5]:
    print(g["source"], g["hart"], g["src"], g["dst"],
          g["measured"], g["missing"], g["total_cycles"])
PY
)
```

Inspect `build/agent/simple/session.log` for the simulator, debugger and numerical results. `pending.json` contains just the parsed report. The script removes its previous report first, checks the schema and error field, requires a successful comparison and rejects missing first writes for this **specific** benchmark. A short or wrapped capture in another test can legitimately contain unknowns. Report those gaps separately. Do not treat them as numerical failures.

For a new module, prefer a local `test/verify.gdb` if the extra check should always run. If a test needs a completion hook inside the module, set its temporary breakpoint before continuing. A breakpoint at `kernel_passed` is useful when the complete runner comparison is required. A module without a custom setup has no `vector-add-check`. Reuse [the default verifier’s PC check](../tools/verilator/verify.gdb) and substitute only your test-specific assertions.

### 8.3 Interpret zta.pending.v1

`zta profile pending 127 --json` emits one JSON object. Capture the command result with `gdb.execute(..., to_string=True)` inside GDB because stdout from Make and the simulator contains other text. Validate the schema before reading fields. A valid JSON reply can still contain `error`. A malformed command can produce a GDB error instead.

| Field | Interpretation |
| --- | --- |
| `schema`, `error` | Expect `zta.pending.v1`. If `error` is present, fail the measurement and retain its message. |
| `window` | `records` selected, `available` retained, `timed` timed samples, `cycles` observed span, `hz`, `clock_source`, `timer_bits`, `wrapped`, `recording` and `compact`. |
| `first_writes`, `read_lead_cycles`, `warnings` | Hardware support, read-start estimation parameter and reasons to qualify the result. |
| `summary` | `count` issue records, `measured` known waits, `missing` unknown waits, `min_cycles`, `max_cycles`, `avg_cycles` and `total_cycles` over known values. Empty statistics can be null. |
| `groups[]` | Same statistics per `log_id`, `hart`, `src` and `dst` with a `source` label when resolved. Sorted by decreasing known total with unknown totals last. |
| `transfers[]` | Individual issues with the same identifying fields and `issue_cycle`, `first_write_cycle`, `pending_cycles`, `estimated_first_read_cycle`, `estimated_read_pending_cycles`, `read_bus_bits`, `read_data_bits`, `write_bus_bits` and `write_data_bits`. |

For a measured transfer, `pending_cycles = first_write_cycle - issue_cycle`. Null means unavailable. Use `measured + missing = count` as a consistency check. Compare groups by source, route and HART with a matching workload. Avoid joining unrelated builds on numeric ID alone.

In one unmodified `simple` run the snapshot held 82 records, including 31 transfers with 31 measured first writes. The ten vector blocks issue two input reads and one output write each. The additional transfer loads the PCORE program. These counts describe that build. A change to the schedule can legitimately change them.

Here is one entry from `transfers` in that run.

```json
{
  "log_id": 7169,
  "hart": 0,
  "source": "vector_add.m:22",
  "src": "DDR",
  "dst": "PCORE",
  "issue_cycle": 1176,
  "first_write_cycle": 1220,
  "pending_cycles": 44,
  "estimated_first_read_cycle": 1216,
  "estimated_read_pending_cycles": 40,
  "read_bus_bits": 128,
  "read_data_bits": 16,
  "write_bus_bits": 128,
  "write_data_bits": 16
}
```

At `vector_add.m:22`, HART 0 waited `1220 − 1176 = 44` clocks for the first write into PCORE memory. The estimated read wait was 40 clocks. Use 44 for comparisons of measured pending time. Neither value tells you the duration of the entire transfer.

### 8.4 Optional structured inspection

The GDB-side [panel adapter](../tools/vscode/zta_panel.py) can also run without VS Code. It is an internal interface tied to the checkout. Prefer the versioned pending report for automated timing comparisons. In an active `make sim` session with `zta.py` already loaded, run `source ../vscode/zta_panel.py` once. From the project root the path is `tools/vscode/zta_panel.py`.

The reply line begins with `ZTA_UI ` followed by JSON. Ignore preceding notices, parse the suffix, then check for both top-level and per-row errors. The adapter accepts restricted names, field selectors and constant array indices. Do not pass function calls.

| Command | Reply and limits |
| --- | --- |
| `zta-ui idle` | A boolean after a short check for idle hardware. Retry within a bounded interval if false. |
| `zta-ui snapshot` | One decoded activity snapshot with rows, items, usage, warnings, capture flags and timing. Some fields are empty in compact capture. |
| `zta-ui objects` | Qualified symbols with base, thread count, lane count and dimensions. May also include the hardware core count, test name and current site. |
| `zta-ui symbols` | Compact list of symbol names, kinds, dimensions and lane widths. |
| `zta-ui grid VM CORE THREAD NAME FIRST COUNT` | Flat raw element page for a fully qualified name. Zero-based first element. Up to 64 PCORE values or 8 XREGISTER lanes, one for an integer or pointer. |
| `zta-ui probe VM CORE THREAD EXPR [TYPE]` | Selects the coordinates and returns the text of `zta print` as JSON. The selection persists. |
| `zta-ui host [EXPR ...]` | Frame arguments and locals, up to 64 names, plus up to 16 explicit watches. |
| `zta-ui members EXPR FIRST` | Expand an aggregate starting at a zero-based member or index. Up to 32 entries per page. |
| `zta-ui memory ddr EXPR SIZE` | Read 1–256 bytes from a DDR address or host expression. Use `&` for a variable’s storage. Stay within populated memory on the actual target. |
| `zta-ui memory scratch EXPR SIZE` | Read 1–256 bytes from a scratch offset, CPU scratch address or known field. Check the returned byte count near a boundary. |

For example, use these at `vector_add_done` after sourcing the adapter.

```gdb
zta-ui idle
zta-ui grid 0 0 0 vector_add.m!vadd::z 0 8
zta-ui host data.z[16384] &data.z[0]
zta-ui members data 0
zta-ui memory ddr &data.z[16384] 16
zta-ui memory scratch 0 8
zta-ui probe 0 0 0 vadd::x[0] x16
```

## 9. Freeze the HW simulator with Signal Tap

### 9.1 GDB commands before a hold

An ordinary GDB stop gives source-level control of the CPU. Signal Tap freezes both simulated clocks, including the accelerator and DDR model. The [tap GDB commands](../tools/verilator/tap_gdb.py) load during `make sim` and Verilator `make debug`. They are absent on PC Sim and FPGA.

| Command | Effect |
| --- | --- |
| `zta signals [FILTER]` | List compiled probe names and widths, optionally filtered by substring. |
| `zta signal NAME [NAME ...]` | Sample probes at the present GDB stop, for example `zta signal cpu.pc pcore.busy`. |
| `zta trigger EXPR` | Arm a one-shot condition. Use `continue` to run. For example, `zta trigger rising pcore.busy`. |
| `zta triggers` | List remaining triggers and any pending cycle limit. |
| `zta trigger clear` | Cancel armed conditions. |
| `zta cycle [N]` | Resume immediately and request a freeze after N run cycles, default 1, maximum 1,000,000. An earlier trigger or breakpoint can intervene. |

Examples include `falling vm0.pcore.busy`, `change dp.fifo.count`, `axi.rvalid && !axi.rready` and `axi.read && axi.write`. Use `rising` or `falling` for one-bit signals. Comparisons accept unsigned decimal and hex constants. AND binds more tightly than OR. There are no parentheses. Up to six triggers can be armed. Always quote a shell trigger expression.

### 9.2 Inspect a hold from another process

For a single automated regression, run `make -C tools/verilator test-tap`. It exercises freezes, steps and triggers and compares the replayed AXI trace with an uninterrupted baseline. To investigate an individual event, start the following in **terminal A**.

```bash
make sim TEST_KERNEL=simple TRIGGER='rising pcore.busy'
```

Wait for `Signal Tap frozen`. GDB is still waiting for the run request to finish. Open **terminal B** on the same worker, as the same user, in the same checkout.

```bash
python3 tools/verilator/tap.py --kernel simple --json --timeout 60 wait
python3 tools/verilator/tap.py --kernel simple --json history 4 cpu.pc pcore.busy
python3 tools/verilator/tap.py --kernel simple --json cycle 1
python3 tools/verilator/tap.py --kernel simple --json release
```

Find the transition from 0 to 1 in the last two samples. The step advances one main clock unless another condition intervenes. `release` clears triggers and resumes execution. In terminal A wait for the comparison, then use `detach` and `quit`. If using `TAP=manual`, start execution yourself, and run the check yourself at the intended stop.

| Tap client command | Use while frozen |
| --- | --- |
| `status`, `history N NAME ...` | Query once or read up to 16,384 samples, oldest first, including the triggering sample. |
| `signals`, `signal NAME ...`, `registers` | Inspect compiled aliases, current values or CPU registers. |
| `memory ADDRESS [WORDS]` | Read aligned physical memory. Dirty CPU cache lines can differ from backing memory. |
| `pcore VM CORE ROW`, `xreg VM CORE ROW`, `imu VM CORE THREAD` | Read physical rows or integer and pointer registers. Row numbers here differ from the GDB symbol and element syntax. |
| `trigger EXPR`, `triggers`, `clear` | Add, list or remove conditions. |
| `cycle N`, `continue`, `release` | Step and hold, resume with remaining triggers, or clear triggers and resume. |
| `quit` | Leave the tap client while the simulation remains frozen. Reconnect to release it. |

An unattended controller should release a held simulation in a cleanup handler. The client’s `--timeout` limits discovery only. A frozen simulation has no automatic release. Use [test_tap.py](../tools/verilator/test_tap.py) as the controller example. Discover aliases before compiling with `make -C tools/verilator list-signals FILTER=axi`. For new aliases edit [tap.probes](../tools/verilator/tap.probes) and rebuild. Generated internal RTL names can change. See [Signal Tap](../tools/verilator/SIGNAL_TAP.md) for probe paths and sampling semantics.

## 10. Diagnose failures and finish a change

### 10.1 Diagnose a failed test

When the default verifier fails, it prints the test name and three error values before batch GDB exits. A failed numeric check, a timed-out simulation and a transport failure need different fixes. Save the full log and rerun the same inputs, commit, toolchain and DDR profile.

For a module using the default scripts, such as `delta`, start `make sim TEST_KERNEL=delta`. At `main`, the setup has already armed `kernel_failed`. Set a second stop for success.

```gdb
info breakpoints
tbreak *kernel_passed
continue
bt
info registers pc sp
p kernel_current
p kernel_passes
p kernel_error_index
p kernel_expected
p kernel_actual
zta status
zta log 30
```

Check the stopped function first. Interpret error variables only at `kernel_failed`. At `kernel_passed`, `kernel_passes` counts complete sweeps. For a custom verifier that fails before the firmware comparison, inspect the failing hook and its specific error. A host checker can reject a schedule even when the computed numbers are correct.

| `kernel_error_index` | Next step |
| --- | --- |
| Zero or greater | First mismatch index supplied by this test. Read the source to translate flat offsets to row, channel, tile and lane. Check `kernel_expected` and `kernel_actual`. |
| −1 | Initialization failed. Compare HAL return values and target capabilities. |
| −2 | A [legacy assertion](../SW/tests/test.h) called `TEST_FAIL()`. `kernel_expected` contains the source line. Use the backtrace to identify the file. |
| −3 | A [runtime exit](../SW/base/newlib.c) occurred. `kernel_actual` contains the exit code. |

For the compact resize fixture, indices 0–4095 cover the horizontal image and 4096–6143 cover the vertical image. Subtract 4096 for the second image. Divide by 64 for the row and take the remainder for the column. Debug the horizontal pass first because it feeds the vertical pass.

### 10.2 Recover without losing evidence

| Symptom | Check and action |
| --- | --- |
| Wrong binary or missing test | Run `make config` with identical options. Check the entry point, selected flags and ELF. Inspect `test/test.cpp` and the generated `test_modules.h`. |
| Host GDB reports `ptrace: Operation not permitted` | The worker restricts native process tracing. Use native test exit codes and output assertions, or a worker approved for local debugging. The Verilator debugger uses a separate loopback connection. |
| `Undefined command: zta` | Check `show architecture` and `pwd`. Use RV32 GDB with Python and the matching script. PC Sim uses native GDB. |
| Missing source or macro | Verify the executable, `.m.c`, `.m.h` and original `.m` came from the same build. Point `zta break` to a real `>` line. Inspect `info line`, `info breakpoints` and `disassemble /s`. |
| `<optimized out>` | Select the right frame, inspect caller inputs or named buffers, or use a known scratch type and offset. RV32 remains optimized. |
| `Accelerator busy` or changing data | Stop after the caller waits and flushes the cache. Check that the right HART still owns the data. If progress stops, capture status and the last trace before reset. |
| `Trace history empty`, no tags or no pending results | Check `zta status`, `LOG_ENABLED` in [hardware](../HW/src/config.vhd) and [software](../SW/base/config.h), the matching ELF map and first-write capability. Resume recording before the next workload if needed. |
| Timeout or silent GDB | Check whether the build started a simulator and printed `GDB ready`. Check for a Signal Tap hold, an unexpected breakpoint, an infinite runner or a stalled queue. Large RTL jobs can be slow. |
| Simulator refuses a memory or breakpoint request | Check alignment, allocated buffer bounds and remaining breakpoint slots. Use a scratch read for scratch data. Avoid arbitrary MMIO reads because some registers have side effects. |
| FPGA port or adapter failure | Verify the loaded design and ownership of the USB adapter, the selected server and its log. Only reset an authorized lab board. |

### 10.3 Regression checks by change

Run the checks relevant to the changed files. These commands are independent. Save a log and exit status for each.

| Area | Command and scope |
| --- | --- |
| Host HAL | Use [the two CTest checks](#22-pc-sim-and-headless-tests). |
| Kernel | `VERIFY_TIMEOUT=600 make verify TEST_KERNEL=simple` or the affected name and a suitable deadline. Verify all output elements, then build the same module for FPGA. |
| GDB command decoder | `"$(make -s zta-gdb TARGET=verilator)" -nx -batch -x tools/gdb/test_zta.py` replays debugger tests without a board. |
| RTL tracing | `sh tools/gdb/tests/run.sh` checks the trace logic with GHDL. |
| RTL inspection | `sh tools/gdb/tests/inspect.sh` checks PCORE, scratch and register readback. |
| DDR model and SoC | `make -C tools/verilator test` checks the memory model and CPU smoke cases. |
| GDB transport | `make -C tools/verilator test-gdb` runs the RV32 smoke ELF. |
| Peripherals and runtime | `make -C tools/verilator test-devices` and `make -C tools/verilator test-hal`. |
| Signal Tap | `make -C tools/verilator test-tap` compares frozen and uninterrupted execution. |

The HW simulator builds from the same ZTACHIP RTL sources as the FPGA. An agent can change supported logic, rebuild the model and rerun kernel tests in the cloud. The simulator includes adapters, timing models and floating-point approximations. Functional simulation cannot establish post-route timing, power, physical DDR behavior or peripheral operation.

### 10.4 Report the result

A reviewable result includes the Git revision and diff, target and mode, tool versions, input data or seed, error criterion, exact commands, exit codes, comparison counts and any first mismatch. Record whether the measurement used full or compact capture, the DDR profile, clock, window, missing samples and warnings. Distinguish an FPGA firmware build from a physical board run.

```bash
git diff --check
git diff --stat
git status --short
```

Review untracked files as well as diffs. Keep human-authored sources, fixtures and regression tests. Leave generated C, headers, PCORE images, ELFs, local wrappers and trace files out of the change unless explicitly requested. If a board or an input is unavailable, state exactly which checks remain.
