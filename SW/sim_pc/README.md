# ztachip PC Simulator

Open `SW/sim_pc` in VS Code to build and run the simulator on Windows or
Linux. It provides a simulated camera, display and UART, and runs the
reference kernels on the host CPU.

The included [board application](../src/vision_ai.cpp) demonstrates object
detection, edge detection, Harris corners, optical flow and a four-panel
view. Both detection views use the supplied `SW/fs/Y10N.ZUF`. To test
[another resolution](../apps/yolo/README.md), put `Y10N.ZUF` in the directory
selected by `ZTA_MODELS`. Only the chatbot needs separate PC-layout ZUF files.
Set `ZTA_YOLO_FIRST=1` to open the detector directly.

## Choose an entry point

From the repository root on Linux run `make run TARGET=pc-sim MODE=bare-metal`
for the [vision demo](../src/main.cpp) or
`make run TARGET=pc-sim MODE=micro-python` for a REPL with `import zta`.
See [the platform guide](../hal/README.md) for dependencies and RV32 targets.

### MicroPython display on Linux

On X11 the MicroPython display opts out of the window manager’s responsiveness
check. This avoids a “not responding” prompt during a long pause, including
a debugger stop. The window still receives events and handles close requests.
The desktop will also skip this check during a real hang. To restore it, run
`SDL_VIDEO_X11_NET_WM_PING=1 make run TARGET=pc-sim MODE=micro-python`.

The ZTACHIP extension sets the same default for MicroPython launches. This
setting leaves bare metal, native Wayland windows and other applications alone.

## Build and run

Use CMake 3.21 or later. Open this directory in VS Code or run the commands
below from SW/sim_pc. The first configure downloads and builds SDL2 if a
suitable installation is unavailable. For a fully offline build, point
CMake at an extracted SDL2 source tree using FETCHCONTENT_SOURCE_DIR_SDL2.

### Windows

Install Visual Studio 2022 with Desktop development with C++ and a Windows
SDK. In Developer PowerShell run

    cmake --preset windows
    cmake --build --preset windows
    .\build\windows\RelWithDebInfo\sim_pc.exe

### Linux

On Ubuntu, use a graphical session and run

    sudo apt install build-essential cmake libsdl2-dev
    cmake --preset linux
    cmake --build --preset linux
    ./build/linux/sim_pc

With no arguments, the simulator loads [camera.bmp](camera.bmp) and
[camera2.bmp](camera2.bmp) at startup. It shows the first picture until
you press **F2**. To try a different pair, replace the two BMPs and restart.

For a fixed camera or another model directory, set `ZTA_CAMERA` and
`ZTA_MODELS` to absolute paths. For example, from `SW/sim_pc` on Linux run

    ZTA_CAMERA="$PWD/camera.bmp" ZTA_MODELS="$PWD/../apps/llm/models/generated_pc" ./build/linux/sim_pc

The previous [desktop launcher](main.cpp) remains available with positional
arguments. Select it explicitly using `make build TARGET=pc-sim MAIN=SW/sim_pc/main.cpp`
from the repository root, then run `build/pc-sim/bare-metal-release/sim_pc [image.bmp [model_directory]]`.

The executable resolves the camera files under `SW/sim_pc` and board assets
under [SW/fs](../fs) in the configured checkout. Reconfigure and rebuild
if you move the source tree.

## Controls

Click the display window to give it keyboard focus.

- **F1** simulates a board pushbutton press. Each press advances one demo.
- **F2** switches the camera picture once per press. The selection stays
  active across demos. If you supplied a single BMP, F2 has no effect.
- **Esc** or closing the window exits. The application polls between graph
  steps, so a large CPU kernel can delay input briefly.
- Type into the chatbot and use **Enter**, **Backspace** and **Ctrl+C**.
  The terminal echoes input and answers. Pressing a key during generation
  can cancel the current operation.

If the VLM chatbot cannot load a model, the error screen identifies the PC file.
Press **R** after correcting the file or **F1** to open the four camera views.
YOLOv10n loads its weights only in detection views. Its title appears on the
first frame and its elapsed time appears after the first pass.

In the motion view, press **F2** to see
a brief change across the kitten on the left. It moves six pixels between
the two images. The motion view returns to black while the picture is still.

For the chatbot, follow [the PC ZUF instructions](../apps/llm/models/README.md#pc-simulation).
Use named row-major VISION_SIM_PC.ZUF and TEXT_SIM_PC.ZUF files. [Upgrade older files](../../Documentation/visionai_programmer_guide.md#44-upgrade-existing-models) before opening the chatbot.
At the chatbot prompt, type **$IMAGE**, wait for the prompt, then ask **What do you see?**
After switching pictures with **F2**, enter **$IMAGE** again to analyze the new picture.
Switch away and back to start a new session. The old console-only commands
$CLEAR and $QUIT are not commands in the board application.

## Platform boundary

The [HAL guide](../hal/README.md) describes the shared interface and device capabilities. `HalInit()` is sufficient for computation.
`HalVideoInit()` loads the BMPs and opens the display for the vision demo.

- [The shared entry point](../src/main.cpp) initializes the runtime and
  starts the vision demo. The PC HAL resolves device paths.
- [sim_pc.c](base/sim_pc.c) implements the host devices and job, timing and
  memory services. The simulated TFTP service translates the board's ZUF
  filenames to the two PC filenames. The detector opens the same Y10N.ZUF
  on PC and FPGA. The font still uses standard file I/O.
- The camera stores each BMP as 640 × 480 interleaved RGB. It keeps
  delivering the selected picture at about 30 Hz. After **F2**, the next
  `CameraCaptureReady()` publishes the new picture for `CameraGetCapture()`.
  The display has its own canvas. The board color node handles cropping,
  padding and signed conversion for the encoder.
- ZTA_SIM selects synchronous CPU reference kernels. Buffer addresses use
  uintptr_t on the host, while job IDs stay 32 bits. The SPU lookup tables
  come from the same builder as the board. Timings reflect the host CPU.

See [From C++ to FPGA with AI](../../Documentation/AI-Agents.md#2-run-the-pc-simulator)
for model export, VS Code and troubleshooting instructions.
