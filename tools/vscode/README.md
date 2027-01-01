# ZTACHIP for VS Code

## Install or update

Install [VS Code](https://code.visualstudio.com/download) first. In [Getting Started](https://ztachip.github.io/GettingStarted.html#1-install-or-update-ztachip), choose **First install** for a new machine or **Update** to keep the existing toolchain. Both procedures replace `~/ztachip` with a fresh clone. Push your work and save local files elsewhere first.

The installer sets up ZTACHIP, Microsoft C/C++ and the model converters. Open the new checkout and [generate the models](#model) before running the camera or chatbot demo.

If Ubuntu asks to unlock **Login** each time you start VS Code, check **Settings → Users → Automatic Login**. With automatic login off, signing in with your password can unlock the keyring for the desktop session. If the passwords differ, use **Passwords and Keys → Login → Change Password** to match your Ubuntu password. The extension does not request or store your system password.

Select the **Z** chip in the Activity Bar or run **ZTACHIP: Open Project Panel** from the Command Palette. For a first build, select **Bare metal** and **PC Sim**, then click **Build**. The task terminal reports **SUCCESS** or **FAILED**.

## Project

Choose **Program** and **Target** in **Project properties**. The **Kernel** field appears only when **Program** is **Kernel test**. Use Refresh to rescan the project. The **Execution** heading shows the state of your ZTACHIP session, including **Running**, **Breakpoint hit**, **Paused** and **Stopped**. A disconnected FPGA can continue running independently. The VS Code status bar uses the editor theme.

Below **Build** and **Rebuild**, choose **Start Debugging** to stop at the entry point or **Run Without Debugging** to run immediately. **Break Debugging** (F6) pauses a running debugger and **Continue Debugging** (F5) resumes it. Both buttons follow the active ZTACHIP debug session and are disabled during Run Without Debugging. **Stop Debugging** ends the current ZTACHIP session. **Restart Debugging** stops it and launches again with the same target and program. During a run without debugging these buttons read **Stop Running** and **Restart Program**.

**ZTA Watch**, **ZTA RISC-V** and **ZTA Activity** appear in the bottom panel during FPGA and HW simulator debug sessions (F5). They stay available through breaks and resumes, and disappear when the session ends. Run Without Debugging (Ctrl+F5) leaves them hidden. PC Sim hides these three views. Use the native Variables and Watch panes there. **ZTA Serial** appears when a run or debug session connects to a serial port. It disappears when the session ends.

The extension uses the [SDK toolchain](https://github.com/ztachip/ztachip/blob/master/SW/hal/README.md) in your workspace. Trusted ZTACHIP workspaces get missing launch.json and tasks.json files in .vscode automatically. The unmodified Build-only task template from older releases gains Rebuild. Customized files are preserved. If you already have your own configurations, choose **ZTACHIP** in Run and Debug and **ZTACHIP: Build** in the build task picker.

| VS Code command | Linux shortcut or menu |
| --- | --- |
| Build | Terminal → Run Build Task (Ctrl+Shift+B) or Terminal → Run Task… → ZTACHIP: Build |
| Rebuild | Terminal → Run Task… → ZTACHIP: Rebuild |
| Terminate Task | Terminal → Terminate Task |
| Run Without Debugging | Ctrl+F5 |
| Start Debugging or Continue | F5 |
| Toggle Breakpoint | F9 |
| Pause | F6 |
| Step Over / Into / Out | F10 / F11 / Shift+F11 |
| Stop Debugging | Shift+F5 |

The **Build** and **Rebuild** buttons are below Target in Project properties. In the editor toolbar, the tools icon runs **Build** and the circular arrows run **Rebuild**. You can also use both icons in the ZTA project header. Build progress appears in the standard VS Code status bar. The last line printed by the task in Terminal reports SUCCESS or FAILED and a failed task returns Make’s exit code. The extension uses the Extension Host log for diagnostics.

**Build** updates changed files. **Rebuild** runs `make rebuild` for the selected target and program. It recompiles release and debug outputs so F5 sees the same changes. Standalone kernels share one optimized build with debug symbols. From a terminal, add `DEBUG=yes` or `DEBUG=no` to rebuild just one application variant. Rebuilding the HW simulator can take longer because Make also regenerates the hardware model. It does not erase other build folders or launch your program. For FPGA it rebuilds the software, leaving the FPGA bitstream alone. You can also press Ctrl+Shift+P and select **ZTACHIP: Rebuild**. With an existing tasks.json, the extension supplies Rebuild dynamically.

The Start Debugging icon in the editor toolbar runs the same command as F5. Select ZTACHIP as the launch configuration. Use the native debug toolbar for pause, continue, step and stop. Both launch commands save project edits and run an incremental Make build first. Watch the status bar for progress and completion. Use Terminal and Problems for diagnostics. When a breakpoint is hit, the standard debugger shows the stopped source line. To keep the ZTA sidebar in place at a breakpoint, a ZTACHIP debug launch sets `debug.openDebug` to `neverOpen` for this workspace. This affects every debug configuration in the workspace. You can still open Run and Debug manually. F5 starts the standard C++ debugger and stops in `main`. On FPGA and HW simulator targets, a temporary `main` function breakpoint may appear under **Run and Debug → Breakpoints** during startup. ZTACHIP removes its own breakpoint when it reaches `main` or the session ends. Existing user breakpoints and exception settings remain in place. MicroPython debugging steps through the interpreter's C code. On FPGA, both launch modes use optimized RV32 code with GDB symbols (`-O3 -ggdb`). GDB may skip source lines or report some CPU locals as optimized out. PC Sim keeps its normal C++ debug settings.

For FPGA launches, **Loading (54%)** shows how much of the program GDB has transferred. The count excludes the reserved heap, uninitialized data and debugging symbols. **Loading…** without a number means GDB hasn't reported a transfer yet. If the count stops, choose **JTAG → Open last OpenOCD log**. With F5 and **Kernel test**, the first stop is in `SW/tests/runner.cpp` at `main`. Press F5 again to run the tests.

## Model

Open **ZTA Control → Model** to generate and copy models without leaving the IDE.

1. Keep **All models** selected or choose one model in the list box.
2. For FPGA, check **Copy to TFTP** and enter or browse to the folder served at `10.10.10.10`. VS Code remembers the folder. Leave the box unchecked to build locally.
3. Click **Generate**. **Terminal** shows the build, any requested copy and the final result. Only FPGA files are copied after a successful build. PC Sim reads files directly from each model’s `generated/` directory.

The list updates when you add a model folder with a Makefile to `SW/models`. To copy previously generated models without rebuilding them, run `make -C SW/models tftp MODEL=all TFTP_DIR="/path/to/tftp"` from the repository root.

For classification, select **mobilenetv3**. The FPGA requests
`MOBILENETV3.ZUF` from the server when you reach MobileNetV3 immediately
after YOLOv10n in the bare-metal camera demo. The
[walkthrough](../../SW/models/mobilenetv3/README.md) includes the expected
UART messages and the command to start directly in this view.

## Try a kernel

1. Select **Kernel test**, **simple** and **HW simulator**. Open SW/apps/simple/test/test.cpp with Ctrl+P. Put a breakpoint on the nop in vector_add_done() with F9.
2. Start with F5 and continue from main with F5. At vector_add_done(), open **ZTA Watch**. Select **PCORE**, object **vadd**, private memory, core 0, thread 0, HART 0. Compare x, y and z.
3. Select **DDR**, type "data.z", choose **i16** and press Enter. DDR starts at the first output block. The core holds its most recent block.
4. Continue and check **ZTA Serial** for the reference test result. Disable the breakpoint to keep running. End the session with Shift+F5.

To break at a generated instruction, build first. Open **Run and Debug → ZTACHIP Kernel Breakpoints**, expand a kernel and object, and click an instruction to toggle its breakpoint. The file icon opens the matching generated .m.c call. This tree is available for FPGA and the HW simulator. Unassigned instructions appear under Module. The extension checks the original source against the generated .m.c comments. Use the standard Breakpoints view to manage conditions and disabled entries. Rebuild after source changes.

While stopped at a kernel call, press **F10** to step over one executable source line in the generated `.m.c`. **F11** enters normal C/C++ functions. The accelerator executes asynchronously. Viewing an earlier transaction leaves the current program counter in place. Optimization can associate multiple breakpoint locations with a single generated line.

## ZTA RISC-V

Press F5 on FPGA or the HW simulator. At a breakpoint or after **Break Debugging**, open **ZTA RISC-V** in the bottom panel. It shows the stopped RISC-V function’s **Arguments** and **Locals**. Generated loop variables start collapsed. Use **Hex** to switch the integer display or **Refresh** to read the current frame again.

- Add up to 16 names to **Watch**, including globals such as `kernel_passes`, array elements such as `data.z[3]` and fields such as `buf->x`. Enter a name and press Enter. Remove a watch with **×**.
- Expand a structure, structure pointer or array to inspect fields and elements, 32 at a time. The panel lists up to 64 arguments and locals automatically. Use **Watch** for another name in scope. GDB may report optimized-out values, particularly in standalone kernels.
- **Value** shows what the variable holds. **Address** shows its storage location when it has one. **DDR ↗** fills in the address field in **ZTA Watch**. Choose a format and count, then press **Read**.
- **Continue Debugging** clears the displayed values. Watch names stay in the panel and resolve again at the next stop.

For the simple vector-add test, stop at `vector_add_done()`, add `data`, expand `data.z` and compare its first eight entries to DDR in `i16` format. In command-line GDB use `info args`, `info locals` or `p data.z[3]`.

## ZTA Watch

GDB halts the CPU first. The extension waits for two idle samples with all 127 DP slots free before reading a trace snapshot or accelerator data. Continue or step to cancel if a kernel stalls. During execution the tab identifies the previous snapshot. A new stop discards stale values. For PC Sim use VS Code's native Variables, Watch and Memory views.

- **PCORE** lists the selected test folder’s linked .p objects for a kernel test. For example, simple lists vadd, and llm includes both llm.p and vlm.p. With all selected, the list follows kernel_current as each test runs. At the initial main stop, continue to a test to populate it. Bare metal and MicroPython offer all objects linked into the project ELF. A source or recent trace match suggests the initial object. Choose an available memory or register type. The sheet reads visible rows on demand. Hover a value for its index and alternate representation.
- **Core** and private **Thread** offer individual indices and All. C1 T3 means core 1, thread 3. Shared memory appears once per core. Integer, pointer and X registers show separate thread rows. HART selects the PCORE context.
- **Scratch** accepts a byte offset, address or structure member such as "ws->scale[0]". The grid shows byte offsets from the start of Scratch. For example, offset zero appears as `0x00000000`. If the pointer was optimized out, use the known type and offset, for example "projection_ws@0->y2[0][0]".
- **DDR** accepts a numeric byte address or a RISC-V variable visible to GDB. A pointer or integer address, including `buf->x` or `req->output`, supplies the buffer address. An array or indexed scalar such as `data.z[3]` selects its storage. Use `&name` or `&req->output` for the storage of a variable or field. Only DDR addresses are readable here. Press Enter or click **Read** to fetch the requested values. Opening DDR, switching tabs or stopping again never triggers a DDR dump. Request a fresh read after each stop. Use a new address or index to move through a buffer. GDB reads physical memory, which can differ from dirty CPU cache lines.

For both **Scratch** and **DDR**, set **Count** to 1–4096 values. The byte total beside it updates with the format. For example, 64 values occupy 128 bytes for i16 or 256 bytes for fp32. Each space remembers its own address, format and count. The default is 32 x32 values (128 bytes). Large requests use consecutive pages of up to 256 bytes and stop if the debugger resumes.

## ZTA Activity

ZTA Activity uses the project’s `tools/gdb/zta.py` from version 0.8.4 or later. Restart debugging after updating it. GDB computes all timing, including pending intervals, bounds, overlaps and clock conversion. The extension displays the result. Run `zta profile pending` for a ranked table or `zta profile pending --json` for the same underlying measurements in scripts. Neither command requires VS Code.

Time runs from left to right. Each operation has two adjacent rows, blue for HART 0 and orange for HART 1, matching the VM numbers in GDB. Alternating backgrounds group each pair of HARTs with its label. The left labels remain visible as you scroll. Hover a label to see what it measures.

The **Time** and **Bandwidth** columns use the full capture even when you zoom. Both exclude the dashed pending portion of transfers.

- **Time** shows the percentage of clocks with an active transfer. For PCORE and FPU execution it shows compute busy time.
- **Bandwidth** weights each transfer’s active clocks by its width relative to the DP bus. It applies only to memory transfers. A 64-bit read active for 60 of 100 clocks on a 128-bit bus shows **60.0% Time** and **30.0% Bandwidth**. At full width both percentages match.

Hover over a memory group for the active clocks and raw busy time, including the wait for data. A pending transfer on one HART leaves the other HART’s active cycles intact. Overlapping data on one port counts once. Stalls after first data can still contribute. Use the AXI beat counters for actual throughput.

When timing or width information is incomplete, Activity shows the upper estimate for **Time** and **Bandwidth**. Run `zta profile` in GDB to see the full ranges. A dash means the estimate is unavailable or inapplicable. A measured idle group shows **0.0%**.

Use the matching `tools/gdb/zta.py` from 0.8.10 or later. In `zta profile`, compare **% active** and **% bandwidth** with **% busy**, which includes pending time.

- **PCORE execution** shows a separate bar for each captured launch, even if an earlier launch is still running.
- **PCORE read and write**, **DDR read and write**, and **Scratch read and write** show transfers. Each captured instruction links a source read and a destination write on the issuing HART.
- **FPU execution** shows the floating-point operations reported by the trace.

Hover over a transfer or select it to see the bus width and the width of one data element at that end. For example, a DDR → PCORE transfer can read 16-bit elements over a 128-bit bus and write 8-bit elements over a 64-bit bus. These widths come from the instruction.

Click either end of a transfer to highlight its pair. Each execution of the same source line is separate. Double-click a tagged bar to open the matching macro in .m.c. Its comment preserves the original .m location. Use Left and Right to select a transaction and Enter to open the selected source. Click the background or press Escape to clear the selection. Use + and − or Ctrl+wheel to zoom. Click the zoom percentage to fit. Choose clocks or microseconds.

A diamond marks issue. **Light dashes show pending time** from issue to first data, including startup. For writes, the LOG observes the first write accepted at the DP interface. For reads, GDB estimates the first response four clocks before that write, clamped to issue. Backpressure and fills can make this estimate inaccurate. This delay is separate from the four clocks of LOG pipeline latency already removed by GDB.

The solid portion shows approximate activity, including stalls. It extends to the next data on that port and direction, the relevant idle boundary or the trace edge, whichever comes first. A transfer without a matched start is shown as a diamond. Hover or click for clocks and microseconds. Only measured write waits enter the pending totals. Estimated read starts can determine when the bus changes width. They leave raw busy cycles and measured durations unchanged.

Check `zta status` in GDB. If DP first writes are already available, this update requires no FPGA or HW simulator rebuild. Older bitstreams need the first-write LOG hardware to measure pending time. The FPGA **Rebuild** task builds software only. Old end-marker targets still show measured issue-to-end durations. Targets with busy events alone show upper bounds. Overlapping PCORE launches can still share an idle edge.

The timeline contains no aggregate bars. Use `zta profile` in GDB for utilization. The 17-bit timer assumes fewer than 131072 clocks between timed records.

## FPGA connection

Select **FPGA** as the target to reveal the **JTAG** tab beside **Project** in the ZTA sidebar. Set **UART port** here when you need the serial console. The settings are saved for this workspace. Make your changes while the session is stopped.

If Linux denies access to the default Digilent adapter or UART, run `sudo ./tools/openocd/setup-usb.sh` once from the repository root and reconnect the board. This [optional board setup](https://github.com/ztachip/ztachip/blob/master/tools/toolchain/README.md#connect-the-default-board) leaves the toolchain and port selection unchanged.

- **ZTACHIP · Digilent** uses the original Xilinx 7 Series settings, 30 MHz and localhost port 3333. With a single board, leave the adapter and UART on **Auto**. Select by USB serial number if several boards are attached.
- **Custom board file** lets the IDE start a trusted OpenOCD configuration for another compatible board. Select a complete .cfg or .tcl file. Optionally choose your own OpenOCD executable, local GDB port, reset action and UART. Choose **Use bundled** to go back to the installed toolchain.
- **External server** connects to a running GDB service at the specified host and port. The extension leaves that server running.

Program the FPGA and connect USB to the Linux machine first. **Test connection** checks GDB and reads the RISC-V PC without loading a program. The configuration can reset or halt the target. **Open last OpenOCD log** shows the last managed launch on that port. **Restore defaults** clears workspace board and serial selections.

Return to **Project** and press F5 to load and stop in `main`. A managed server closes when debugging ends. Ctrl+F5 releases it after loading and resuming the board. The UART can remain open for the running program.

## ZTA Serial

Open **ZTA Serial** in the bottom panel beside Terminal, or use **ZTACHIP: Open Serial** in the Command Palette. A white dot in the Serial header flashes as data arrives. When Serial is hidden, the native tab shows a single **1** for unread output. The badge stays steady until you view the output. The extension keeps up to 64 KiB of recent text for a hidden console.

- **FPGA** uses 115200 baud, 8N1, no flow control. **Auto** detects the UART on channel B of a matching Digilent board. Choose a specific port for a different adapter or **Off** for JTAG only. The extension remembers the choice for this workspace. Disconnecting a free-running board leaves the FPGA executing.
- **HW simulator** connects its simulated UART automatically.
- **PC Sim** uses ZTA Serial with Ctrl+F5 and, on Linux, with F5. Debugging stops at main. Press F5 again to continue before typing into ZTA Serial. The normal C/C++ debugger still handles breakpoints, stepping and watches.

On Linux X11, both launch modes disable the SDL window manager ping for PC MicroPython to avoid the unresponsive-window prompt. See the [simulator guide](https://github.com/ztachip/ztachip/blob/master/SW/sim_pc/README.md) for details. Rebuild the updated PC MicroPython sources to run the SDL window in a separate Linux process. It can repaint the last completed frame during input waits, long native calls and GDB stops. The interpreter handles queued input when it resumes. If you close the display during a breakpoint, continue or stop the debugger to end the session.

For MicroPython, click inside **ZTA Serial** at the >>> prompt. Press Ctrl+E, wait for ===, paste your code and press Ctrl+D to run it. Ctrl+C cancels paste mode. You can also copy a Python snippet and click **Paste & Run** to handle the whole sequence.

## Package the extension

Only maintainers need Node.js 22 or newer and npm. From the repository root, run `bash tools/vscode/package.sh` to run the tests and write `build/ztachip.vsix`. The package includes xterm.js, its fit addon and their licenses.

Run `bash tools/vscode/package.sh --release` to refresh the copy tracked by Git at `tools/vscode/ztachip.vsix`. Commit it together with the source changes. The filename stays the same across revisions.
