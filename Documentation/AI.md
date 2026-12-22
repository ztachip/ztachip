[&#8592; Home](index.md)

# From C++ to FPGA with AI

Build a working C++ application on your PC with an AI agent. Use it as a reference while you accelerate one kernel at a time and inspect the results in VS Code.

**Start on a PC** · [Setup](#21-install-the-tools-and-clone-ztachip) · [Windows](#22-build-on-windows) · [Linux](#23-build-on-linux) · [VS Code](#24-debug-c-in-vs-code)

**Already have a working application?** [Accelerate a kernel](#4-accelerate-one-kernel) · [Follow the GDB example](#5-debug-on-the-fpga) · [Look up a command](#8-gdb-command-reference)

<details>
<summary><b>Contents</b></summary>

- [1. How to work with an AI agent](#1-how-to-work-with-an-ai-agent)
- [2. Run the PC simulator](#2-run-the-pc-simulator)
  - [2.1 Install the tools and clone ztachip](#21-install-the-tools-and-clone-ztachip)
  - [2.2 Build on Windows](#22-build-on-windows)
  - [2.3 Build on Linux](#23-build-on-linux)
  - [2.4 Debug C++ in VS Code](#24-debug-c-in-vs-code)
  - [2.5 Run the simulator demos](#25-run-the-simulator-demos)
  - [2.6 Export the optional chatbot models](#26-export-the-optional-chatbot-models)
  - [2.7 Troubleshoot PC simulation](#27-troubleshoot-pc-simulation)
- [3. Build the C++ application](#3-build-the-c-application)
  - [3.1 Follow a frame through the graph](#31-follow-a-frame-through-the-graph)
  - [3.2 Add a graph node and reference kernel](#32-add-a-graph-node-and-reference-kernel)
  - [3.3 Save a repeatable test](#33-save-a-repeatable-test)
- [4. Accelerate one kernel](#4-accelerate-one-kernel)
  - [4.1 Map the reference algorithm to the accelerator](#41-map-the-reference-algorithm-to-the-accelerator)
  - [4.2 Build the debug firmware](#42-build-the-debug-firmware)
  - [4.3 Compare the target with the reference](#43-compare-the-target-with-the-reference)
- [5. Debug on the FPGA](#5-debug-on-the-fpga)
  - [5.1 Connect to the board](#51-connect-to-the-board)
  - [5.2 Check a Canny tile in GDB](#52-check-a-canny-tile-in-gdb)
  - [5.3 Verify the Canny result](#53-verify-the-canny-result)
- [6. Measure, improve and deploy](#6-measure-improve-and-deploy)
- [7. Work in progress](#7-work-in-progress)
- [8. GDB command reference](#8-gdb-command-reference)
  - [8.1 Navigation and tracing](#81-navigation-and-tracing)
  - [8.2 Profiling](#82-profiling)
  - [8.3 Symbolic inspection](#83-symbolic-inspection)
  - [8.4 Direct memory and register inspection](#84-direct-memory-and-register-inspection)

</details>

## 1. How to work with an AI agent

Suppose you want to see the outlines of two cats without picking up every thread in the sofa. Ask the agent to adjust the edge detector on the PC. Inspect the changes in VS Code and compare the [before and after images](#31-follow-a-frame-through-the-graph) in the simulator. Once you agree on the behavior, the agent can test each change against a saved result.

![The same Canny image feeds the CPU reference and the FPGA kernel. Compare the two outputs against a saved image before measuring speed.](images/ai_workflow.svg)

The **interactive demo** helps you decide which edges matter. For repeatable checks, the **Canny unit test** uses a separate 200 × 200 image with fixed thresholds. The agent can compare each of the 40,000 pixels automatically.

| Step | Ask the AI agent to | What you check in VS Code |
| --- | --- | --- |
| Define the result | Describe the input, output and success criteria. Reuse existing graph nodes where possible. | Does the example represent the application you want? |
| Build on the PC | Run the whole C++ graph with CPU reference kernels. Save a fixed input, parameters and expected output. | Review the image and the values at each node. |
| Accelerate one kernel | Implement transfers in `.m` and parallel arithmetic in `.p`. Keep the working CPU version. | Check the changes, especially tile boundaries, rounding and data types. |
| Verify on the FPGA | Run the same input and compare the outputs. Report the first difference and its source location. | Inspect the trace and the relevant values with GDB. |
| Measure and repeat | Profile a correct kernel, change one thing and rerun the test. | Accept the change only when the output still agrees and the measurement improves. |

**A first request for your agent**

“Run the ztachip PC vision demo with the supplied camera images. Reduce fine texture in EdgeDetect while keeping the outlines of both cats. Leave MultiTasking and the test data unchanged. Tell me which thresholds you changed, what you ran, and what I should inspect.”

You can start without an FPGA or any chatbot models. The coding agent runs in your development environment. The optional chatbot inside the demo is a separate application. Today, you can use the PC simulator and debug on the board. The [Verilator workflow and dedicated VS Code views](#7-work-in-progress) are still in development.

## 2. Run the PC simulator

<a id="4-running-ztachip-in-pc-simulation-mode"></a>

**You can start here with just a Windows or Linux PC.** The [ztachip PC Simulator](../SW/sim_pc/README.md) runs the same [C++ application](../SW/src/vision_ai.cpp) as the board. The CPU runs the reference kernels, two BMP files supply the camera images, and an SDL2 window displays the result.

**First run.** [Install the tools and clone the repository](#21-install-the-tools-and-clone-ztachip), then [build on Windows](#22-build-on-windows) or [build on Linux](#23-build-on-linux). Start the program without arguments. The vision demos use the files in the repository. Only the chatbot needs the [optional ZUF models](#26-export-the-optional-chatbot-models).

![MultiTasking on Linux with boxes around both cats, edges, red corner markers and motion on the left kitten](images/sim_pc_overview.png)

**The four-panel view after pressing F2.** Clockwise from the top left, the panels show object detection, Canny edges, optical flow and Harris corners. The motion panel goes black again once the image stops changing.

**Building your own application?** [Run the entire graph with CPU reference kernels](#3-build-the-c-application) first. Then [accelerate one kernel at a time](#4-accelerate-one-kernel), comparing each result against the reference. PC timing measures your host CPU. See [Getting Started](GettingStarted.md#6-running-ztachip-in-rtl-simulation) for RTL simulation.

### 2.1 Install the tools and clone ztachip

<a id="41-pc-requirements-and-setup"></a>

Use a 64-bit PC with a graphical desktop. The PC build needs no FPGA, RISC-V toolchain, Vivado, OpenOCD, TFTP server, physical camera or GPU. You can build and run from a terminal without VS Code.

| Component | Windows x64 | Linux x86-64 |
| --- | --- | --- |
| C11 and C++17 build tools | Visual Studio 2022, MSVC v143 x64/x86 tools and a Windows SDK | GCC, G++ and GNU Make |
| Project generator | CMake 3.21 or later on PATH | CMake 3.21 or later on PATH |
| Display and keyboard | CMake can fetch SDL2 during configuration | SDL2 development package |
| Optional tools | Git for cloning, VS Code for debugging | Git for cloning, VS Code and GDB for debugging |
| Chatbot model export only | 64-bit Python 3.12 with the `py` launcher, pip and venv | Python 3.11 or later with pip and venv, preferably 3.12 |

CMake looks for SDL2 2.0.18 or newer. If it cannot find SDL2, the first configuration downloads and builds a pinned version. For an offline build, install SDL2 locally or add `-DFETCHCONTENT_SOURCE_DIR_SDL2=PATH_TO_SDL2_SOURCE` to the configure command, using the path to an extracted SDL2 source tree.

#### 2.1.1 Windows Setup

<a id="411-windows-setup"></a>

In [Visual Studio 2022](https://visualstudio.microsoft.com/vs/older-downloads/), open Visual Studio Installer, select **Modify** and choose [Desktop development with C++](https://learn.microsoft.com/en-us/cpp/build/vscpp-step-0-installation?view=msvc-170). Include MSVC v143, a Windows SDK and **C++ CMake tools for Windows**. You can also install [CMake](https://cmake.org/download/) separately and add it to PATH.

Install [Git for Windows](https://git-scm.com/downloads/win) to clone the repository. Open **Developer PowerShell for VS 2022** and check the tools.

```powershell
Get-Command cl.exe
cmake --version
git --version
```

#### 2.1.2 Linux Setup

<a id="412-linux-setup"></a>

On Ubuntu 24.04, use a terminal in a graphical session. On other distributions, install the equivalent packages.

```bash
sudo apt update
sudo apt install git build-essential cmake libsdl2-dev
g++ --version
cmake --version
```

For VS Code debugging, also run `sudo apt install gdb`. If your distribution supplies an older CMake, install [CMake 3.21 or later](https://cmake.org/download/).

#### 2.1.3 Get the Source Code

<a id="413-get-the-source-code"></a>

If you already have ztachip, open a terminal at the repository root, the directory containing `SW` and `HW`. Otherwise, run these commands in PowerShell or a Linux shell.

```text
git clone https://github.com/ztachip/ztachip.git
cd ztachip
```

The simulator project starts at `SW/sim_pc`. Keep the source tree in place when you run the executable. CMake records the path to `SW/fs` for the font, SSD model and labels. The program finds the two camera images in `SW/sim_pc`. If you move the checkout, configure a fresh build in its new location.

Continue with [Windows](#22-build-on-windows) or [Linux](#23-build-on-linux) for the vision demos. You can add the chatbot later.

### 2.2 Build on Windows

<a id="43-create-and-build-the-windows-project"></a>

From the repository root, open **Developer PowerShell for VS 2022** on Windows. Use [the Linux instructions](#23-build-on-linux) if the shell is inside a Linux VM.

**Configure and build**

```powershell
Set-Location SW\sim_pc
cmake --list-presets
cmake --preset windows
cmake --build --preset windows
```

**Run** from the same directory.

```powershell
.\build\windows\RelWithDebInfo\sim_pc.exe
```

Click the window and follow [the demo controls](#25-run-the-simulator-demos). Close it with **Esc** before rebuilding. After a source edit, run `cmake --build --preset windows` again. To recompile everything, append `--clean-first`. The ZUF files stay in place.

**Visual Studio 2022.** Open `build\windows\ztachip_sim_pc.sln`, select **RelWithDebInfo** and **x64**, then set **sim_pc** as the startup project if necessary. Press **Ctrl+Shift+B** to build and **F5** to run.

For unoptimized single-stepping, select **Debug** in Visual Studio or run the following commands from `SW\sim_pc`.

```powershell
cmake --build build\windows --config Debug
.\build\windows\Debug\sim_pc.exe
```

### 2.3 Build on Linux

<a id="44-create-and-build-the-linux-project"></a>

Start at the repository root in a Linux terminal. Use this preset even if your Ubuntu VM shares the source folder with Windows. The two platforms have separate build directories.

**Configure and build**

```bash
cd SW/sim_pc
cmake --list-presets
cmake --preset linux
cmake --build --preset linux
```

**Run** from the same directory in a graphical session.

```bash
./build/linux/sim_pc
```

Click the window and follow [the demo controls](#25-run-the-simulator-demos). Close it with **Esc** before rebuilding. After a source edit, run `cmake --build --preset linux` again. To recompile everything, append `--clean-first`. See [Troubleshooting](#27-troubleshoot-pc-simulation) for common build and display issues.

The preset builds **RelWithDebInfo**, which enables optimization and debug symbols. For easier single-stepping, create a separate Debug build from `SW/sim_pc`.

```bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug -j 4
./build/debug/sim_pc
```

### 2.4 Debug C++ in VS Code

<a id="45-build-and-debug-with-vs-code"></a>

[Visual Studio Code](https://code.visualstudio.com/download) is optional. Install the compiler and CMake for your operating system as described in [the setup instructions](#21-install-the-tools-and-clone-ztachip).

- Choose **File > Open Folder** and open `SW/sim_pc`. This folder contains the CMake presets, build tasks and launch profiles.
- Install the Microsoft **C/C++** and **CMake Tools** extensions recommended by the workspace. Linux debugging also requires GDB.
- Press **Ctrl+Shift+B** to configure and build with the host preset.
- Open **Run and Debug**. Select the **Windows MSVC** or **Linux GDB** profile for your host.
- Press **F5**. Set a breakpoint in `CameraGetCapture()` in [sim_pc.c](../SW/sim_pc/base/sim_pc.c) to inspect the input pixels. To follow the application, break at `ztachip_demo()` in [vision_ai.cpp](../SW/src/vision_ai.cpp).

### 2.5 Run the simulator demos

<a id="46-run-the-simulator-demos"></a>

<a id="46-test-the-chatbot"></a>

**Launch without arguments** to use both camera pictures. The application tries to load the chatbot first. If you skipped the ZUF export, the terminal prints `Could not load model file` and the window switches to **MultiTasking** automatically. Wait for the detector to finish its first pass before looking for boxes.

Click inside the display window to give it keyboard focus. The simulator sends text input to the simulated UART. The terminal shows diagnostics and echoes chatbot responses.

| Input | Effect |
| --- | --- |
| **F1** | Advance to the next demo, like pressing the board button. |
| **F2** | Switch between [camera.bmp](../SW/sim_pc/camera.bmp) and [camera2.bmp](../SW/sim_pc/camera2.bmp) once per press. The selection stays active across demos. |
| **Enter** or **Backspace** | Submit a question or edit the input line. |
| **Ctrl+C** in the display window | Interrupt the current chatbot operation. |
| **Esc** or close the window | Exit the simulator. |

**Try the camera.** From MultiTasking, press **F1** to reach **ObjectDetect**. Continue through **EdgeDetect**, **PointOfInterest** and the motion view. Press **F2** in the motion view. The kitten on the left shifts six pixels between the two images. The motion signal lasts for one frame, then the display settles to black. Press **F2** again to see the reverse movement.

| Object detection | Optical flow immediately after F2 |
| --- | --- |
| ![ObjectDetect labels and boxes around the two cats](images/sim_pc_detection.png) | ![Colored motion vectors over the left cat while the background and right cat stay black](images/sim_pc_motion.png) |
| The detector marks both cats with boxes and confidence scores. | Only the moving kitten produces a signal. |

#### 2.5.1 Use Another Image or Model Directory

<a id="461-use-another-image-or-model-directory"></a>

To try another pair, replace `camera.bmp` and `camera2.bmp` in `SW/sim_pc` and restart. The simulator loads both files once. Use 640 × 480, 24-bit BMPs to avoid scaling.

To hold a single picture still, run `sim_pc image.bmp [model-directory]`. Supplying a BMP disables **F2**. The second argument selects a directory containing both PC ZUF files. Paths are relative to the launch directory. These examples start in `SW/sim_pc`.

**Windows PowerShell**

```powershell
.\build\windows\RelWithDebInfo\sim_pc.exe camera.bmp ..\apps\llm\models\generated_pc
```

**Linux shell**

```bash
./build/linux/sim_pc camera.bmp ../apps/llm/models/generated_pc
```

#### 2.5.2 Ask the Chatbot About a Picture

<a id="462-ask-the-chatbot-about-a-picture"></a>

After [generating both PC models](#26-export-the-optional-chatbot-models), restart the simulator. When the **Chatbot** cursor appears, type `$IMAGE` in the display window and press **Enter**. The color node crops and pads the input to 512 × 512 and converts it to signed pixels for the vision encoder.

Wait for `Ask something about the image`. Type `How many cats are there?` and press **Enter**. The screen below shows a response from the Linux simulator.

![Chatbot showing the two cats, the question How many cats are there and the answer 2](images/sim_pc_chatbot.png)

You can ask more questions about the same capture. After switching pictures with **F2**, enter `$IMAGE` again to process the new frame. **F1** leaves the chatbot. Cycle back to start a fresh session.

### 2.6 Export the optional chatbot models

<a id="42-generate-the-pc-zuf-files"></a>

**Chatbot only.** To try the vision demos first, go straight to the [Windows build](#22-build-on-windows) or [Linux build](#23-build-on-linux).

The chatbot loads **both** the text and vision models at startup, even for a text-only question. If you already have the two PC files listed below, reuse them and skip the export. Rebuilding the C++ program does not require regenerating the models.

Use **`--target sim_pc`** on Windows and Linux. The [generator](../SW/apps/llm/models/generate_zuf.py) keeps the matrix weights and scales in row-major order for the reference kernels. The [FPGA export](GettingStarted.md#35-demo-preparation) generates packed weights for the FPGA. Renaming those files will not convert them.

For SmolVLM2-256M, a practical starting point is **8 GB of RAM and 4 GB of free disk space**. The first export downloads about 1 GB of model data and produces about 227 MB of ZUF files. You can run offline after the export.

Run **one** of the following blocks from the repository root. The commands create an isolated Python environment and use its interpreter directly, so no activation step is needed. The first export downloads the pinned `HuggingFaceTB/SmolVLM2-256M-Video-Instruct` checkpoint from Hugging Face.

If you already downloaded the checkpoint, append `--checkpoint "PATH_TO_CHECKPOINT"` to the `generate_zuf.py` command. Supply the directory containing the model weights and JSON files. See the [model generator instructions](../SW/apps/llm/models/README.md) for the required filenames.

#### 2.6.1 Windows PowerShell

<a id="421-windows-powershell"></a>

Install [64-bit Python 3.12](https://www.python.org/downloads/windows/) with the Python launcher and pip. Check that `py -3.12 --version` works in PowerShell.

```powershell
Push-Location SW\apps\llm\models
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
Pop-Location
```

#### 2.6.2 Linux Shell

<a id="422-linux-shell"></a>

On Ubuntu 24.04, install the Python tools with `sudo apt install python3 python3-venv python3-pip`. Check that `python3 --version` reports Python 3.11 or later.

```bash
cd SW/apps/llm/models
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
cd ../../../..
```

#### 2.6.3 Verify the Export

<a id="423-verify-the-export"></a>

Keep the defaults for INT8 token embeddings and disabled FP16 subnormals. With `--verify-known`, the generator checks the SHA-256 digest of each output against the expected PC model. Wait for `Completed. Report:` and check `SW/apps/llm/models/generated_pc/`.

| File | Purpose |
| --- | --- |
| `VISION_SIM_PC.ZUF` | Vision encoder and projector, 105,502,337 bytes |
| `TEXT_SIM_PC.ZUF` | Language model, token embeddings and tokenizer, 121,099,489 bytes |
| `build_report.json` | Export settings, file hashes and verification results |

The report should show `"target": "sim_pc"` and `"requested_comparisons_passed": true`. Generate the files once and reuse them on both operating systems. Keep them in the directory above or pass their directory when launching the chatbot. Return to [the image example](#252-ask-the-chatbot-about-a-picture).

### 2.7 Troubleshoot PC simulation

<a id="49-troubleshooting-pc-simulation"></a>

<a id="47-troubleshooting-pc-simulation"></a>

| Symptom | What to check |
| --- | --- |
| CMake treats `windows` as a source directory or cannot find a preset | Run `cmake --version` and check for 3.21 or later. Change to `SW/sim_pc`, then run `cmake --list-presets`. Use `cmake --preset windows` in Windows PowerShell and `cmake --preset linux` in a Linux shell. |
| CMake cannot find a compiler | On Windows, check the Visual Studio 2022 C++ workload and reopen Developer PowerShell. On Ubuntu, install `build-essential` and check `g++ --version`. |
| The generator reports `Output already exists` | Reuse the verified files or choose a fresh `--out-dir` and pass that directory to the executable. The generator protects existing output files, including the report. |
| The chatbot is skipped | This is expected without the optional models. For the chatbot, check both `*_SIM_PC.ZUF` files under `SW/apps/llm/models/generated_pc`. The initial messages show the board's requested filenames. The simulator maps them to the PC files. |
| Cannot load camera bitmap | Check that `SW/sim_pc` contains both `camera.bmp` and `camera2.bmp`. A custom BMP path is relative to the directory where you launch the executable. |
| F2 does nothing | Start without a BMP argument, click the simulator window and press F2 once. The difference is easiest to see in the motion view. |
| Missing board asset or font | Keep `detect.tflite`, `labelmap.txt` and `alphabet2.bmp` in `SW/fs`. After moving the checkout, configure and build again in a new build directory. |
| No display window | Run in a graphical desktop session. On Linux, install `libsdl2-dev` before configuring and use a fresh build directory if necessary. |
| Processing the image takes a long time | Use **RelWithDebInfo**. CPU reference kernels can take time to complete. Wait for the next prompt before typing. |

## 3. Build the C++ application

<a id="47-develop-an-application-on-the-pc"></a>

Start with a working CPU implementation of **every kernel** in your graph. This lets you debug image layout, numerical results and the application itself before writing accelerator code. Keep each reference function as the expected result for later tests.

### 3.1 Follow a frame through the graph

<a id="471-follow-a-frame-through-the-graph"></a>

The simulator's [main.cpp](../SW/sim_pc/main.cpp) initializes the PC devices and graphics, then calls `ztachip_demo()`. The board and the PC share [vision_ai.cpp](../SW/src/vision_ai.cpp). Look for `TestCaseEdgeDetection` inside `vision()` to see a complete example.

| Stage | What happens to one frame |
| --- | --- |
| Camera | `tensorInput.Alias()` points to the current interleaved RGB camera buffer. |
| `nodeInput` | The color node separates the red, green and blue planes. |
| `nodeConvert2Mono` | The three planes become a single unsigned 8-bit grayscale image. |
| `nodeCanny` | The kernel reads the grayscale image and produces an edge map. Edge pixels are 255 and all other pixels are 0. |
| `nodeOutput` | The output node writes the display format into the buffer returned by `DisplayGetBuffer()`. |

The graph adds nodes in that order and calls `Verify()` once. For each ready frame, the application points the input and output tensors at the current device buffers, calls `Prepare()` and `RunUntilCompletion()`, then calls `DisplayUpdateBuffer()`. The camera and display own their buffers. The tensors borrow them.

**Try one change.** Ask the agent to raise the thresholds in the standalone **EdgeDetect** demo from 81 and 100 to 160 and 220. Keep the four-panel demo unchanged. Rebuild, select EdgeDetect with **F1** and compare the two views of `camera.bmp`.

| Original thresholds, 81 and 100 | Higher thresholds, 160 and 220 |
| --- | --- |
| ![Canny edges showing fine fur and texture on the sofa](images/sim_pc_canny.png) | ![Canny edges after raising both thresholds, with less fine texture](images/sim_pc_canny_high.png) |

The higher thresholds suppress much of the fine texture on the sofa. The outlines of the cats and remote controls remain visible. Restore the original thresholds before comparing with the original demo.

**For your own application**, let the agent assemble the graph from existing nodes first. Keep the graph and frame loop in a shared C++ entry point. Leave device initialization to each platform. Select the shared application in both [the PC build](../SW/sim_pc/CMakeLists.txt) and [the board build](../SW/makefile). This lets you change the device or the execution backend without changing how the graph processes a frame.

### 3.2 Add a graph node and reference kernel

<a id="472-add-a-graph-node-and-reference-kernel"></a>

When a needed operation is missing, use [GraphNodeCanny](../SW/apps/canny/canny.cpp) as the model. Describe the node’s contract before asking the agent to implement it.

- **Inputs and outputs.** Specify the data type, dimensions, channel order, row stride and ownership of each buffer. Define how to handle borders, rounding and saturation.
- **Graph lifecycle.** During creation, record the tensors and parameters. During verification, check input shapes and allocate output and temporary storage. During execution, pass the current buffers to the kernel.
- **Reference behavior.** Supply a synchronous CPU reference that returns with the output ready. Preserve the argument order and use pointer-sized addresses on a 64-bit host.
- **Platform selection.** Follow the [Canny kernel header](../SW/apps/canny/kernels/canny.h). The PC build defines `ZTA_SIM` and routes the call to the reference. The board build leaves it undefined. The graph calls the same interface in both cases.

Add the node and its reference to the [simulator build](../SW/sim_pc/CMakeLists.txt). Connect the node before its consumer, verify the graph again and inspect the output before starting acceleration.

### 3.3 Save a repeatable test

<a id="473-save-a-repeatable-test"></a>

Run the full application on the PC. Set breakpoints in `GraphNodeCanny::Execute()` and `kernel_ref_canny_exe()` to see how a graph call reaches the CPU code. For a new kernel, save a fixed input, the parameters and the expected output. Include zero input, border pixels and a size that leaves a partial tile.

For example, [test_canny()](../SW/src/test.cpp) uses [canny_200_in.bin](../SW/fs/canny_200_in.bin) and [canny_200_out.bin](../SW/fs/canny_200_out.bin). Each holds 40,000 bytes for a 200 × 200 grayscale image. This test uses the node defaults **81 and 163**, whereas the interactive demo uses **81 and 100**. Use the same thresholds on both sides of a comparison.

On the PC, the graph and the reference call resolve to the same CPU function. A stored result or an independently calculated example can detect an error that comparing those two calls would miss.

**What to record.** For the supplied Canny test at 81 and 163, the CPU reference matches all 40,000 saved bytes, with 4,518 edge pixels. The count is a quick check. Only a pixel-by-pixel comparison shows that all the edges are in the right places. Record the first mismatch with its coordinates, expected value and actual value.

## 4. Accelerate one kernel

<a id="48-accelerate-one-kernel-at-a-time"></a>

Keep the PC build working as you develop the FPGA version. Choose one expensive operation, preserve its inputs and outputs, implement its parallel version, then validate it on the target before moving to the next operation. An AI agent can draft the two kernel source files. You can review the tiling and arithmetic before running them. The compiler takes those files as input and generates the target code.

### 4.1 Map the reference algorithm to the accelerator

<a id="481-map-the-reference-algorithm-to-the-accelerator"></a>

For Canny, [canny_ref.c](../SW/apps/canny/reference/canny_ref.c) defines the expected result. [canny.m](../SW/apps/canny/kernels/canny.m) schedules the work and transfers data. [canny.p](../SW/apps/canny/kernels/canny.p) performs the parallel pixel operations.

| CPU reference stage | PCORE operation | Result to compare |
| --- | --- | --- |
| `canny_phase_0` | `canny::calc_gradient` | Gradient magnitude and direction |
| `canny_phase_1` | `canny1::calc_maxima` | Local maxima after suppressing weaker neighbors |
| `canny_phase_2` | `canny2::threshold_hysteris` | Final 8-bit edge map |

In the `.p` file, implement the per-pixel arithmetic with the same integer widths and rounding as the reference. In the `.m` file, divide the image into tiles, load the neighboring pixels required by each tile, launch the PCORE operations and store the valid output region. For example, the Canny gradient uses a 3 × 3 neighborhood. A tile boundary inside the image needs real neighboring pixels. Only the outer image boundary uses zero padding.

**Review one border pixel with the agent.** Follow its neighbors through the three passes. Check where each intermediate result is stored, how the next tile picks it up and how a partial tile writes only valid pixels. Leave the reference and saved output unchanged throughout this review.

### 4.2 Build the debug firmware

<a id="482-build-and-check-the-target-version"></a>

Install the [target software tools](GettingStarted.md#1-software-build-procedure). For a new node, register the kernel pair in [the kernel build](../SW/makefile.kernels) and include the graph node, generated kernel and CPU reference in [the firmware build](../SW/makefile).

For the existing Canny example, all files are already registered. From the repository root on Linux, use a shell with the RISC-V toolchain, the Ubuntu build prerequisites and NumPy. Keep `LOG_ENABLED` set to `1` in [config.h](../SW/base/config.h) for source tags. Run these commands in a checkout where you can replace the generated build outputs.

```bash
export PATH=/opt/riscv/bin:$PATH
make -C SW/compiler clean all
(cd SW/fs && python3 bin2c.py)
make -C SW clean
make -C SW -j4 UNIT_TEST=yes DEBUG=yes all
readelf -SW SW/build/ztachip.elf | grep -F .zta.
```

**The normal build uses `UNIT_TEST=no`.** The test build overrides the default for one build, and `DEBUG=yes` keeps source locations and variables easier to inspect. Clean the firmware build when changing either flag. The build automatically generates the C file, header and PCORE image for each kernel pair.

Check the ELF for `.zta.trace` (source tags), `.zta.symbols` (PCORE memory and accumulator names) and `.zta.iregs` (integer and pointer registers). Keep the debug ELF, generated C and source together. The maps live on the host. The board runs the matching firmware.

### 4.3 Compare the target with the reference

With `UNIT_TEST=yes`, [main.cpp](../SW/src/main.cpp) repeatedly runs the tests. Follow `test_canny()` in [test.cpp](../SW/src/test.cpp) when adding your own test to `test()`.

- Give the graph and the reference identical input and parameters. Use separate output buffers.
- Follow the test's `FLUSH_DATA_CACHE()` calls before and after the accelerator run. Wait for `RunUntilCompletion()` before reading the result.
- Compare the accelerator output with the stored result and the CPU reference. For Canny, all 40,000 output bytes must match. If they differ, check magnitude, direction and maxima in stage order to locate the first mismatch.
- Once the results agree, measure the kernel on the target, then select the next kernel. Keep the test so later optimizations can be checked against it.

The test compares the FPGA output with the saved image first. It then reuses that buffer for the CPU reference. [Check the result in GDB](#53-verify-the-canny-result) to distinguish the two failure paths from a pass.

For implementation details, see the [VisionAI application guide](visionai_programmer_guide.md) and the [ztachip programming guide](ztachip_programmer_guide.md).

## 5. Debug on the FPGA

**Developers inspect the application in VS Code. AI agents can issue the same GDB commands directly.** Both use the same firmware, source files and symbol maps. Use one active debugger per board. An agent can save the commands, selected context and results so you can repeat its investigation.

![A developer in VS Code or an agent in a shell uses GDB. GDB reads symbols from the local ELF and accesses the FPGA through OpenOCD and JTAG.](images/ai_debug.svg)

### 5.1 Connect to the board

- Build the [debug test image](#42-build-the-debug-firmware). [Program the FPGA](GettingStarted.md#2-fpga-build-procedure) with `LOG_ENABLED` set to `TRUE` in [config.vhd](../HW/src/config.vhd). Use matching hardware and software revisions. For the Verilog flow, regenerate the RTL before synthesis.
- [Set up OpenOCD](GettingStarted.md#33-download-and-build-openocd) and [start it](GettingStarted.md#34-launch-openocd). Leave it running. It connects GDB to the board over JTAG.
- Open the repository root in VS Code. Use **Terminal > New Terminal** for the board session. An AI agent can use a shell at the same location. The provided [F5 profiles](../SW/sim_pc/.vscode/launch.json) are for the PC simulator.
- Start a Python-enabled GDB with RV32 support. The following command uses Ubuntu’s `gdb-multiarch` package. You can also use the RISC-V toolchain’s GDB if its Python support works on your host.

```bash
cd SW/build
gdb-multiarch -nx ztachip.elf
```

If you already have a C/C++ GDB session connected to the FPGA through VS Code, use its [Debug Console](https://code.visualstudio.com/docs/cpp/cpp-debug) for individual GDB commands with the `-exec` prefix. Skip the second connection. The integrated terminal takes plain GDB commands exactly as shown below.

### 5.2 Check a Canny tile in GDB

**Question to investigate.** Did the accelerator receive the same thresholds as the CPU reference, and did it produce a valid edge mask?

In the Canny test, [line 323 of canny.m](../SW/apps/canny/kernels/canny.m#L323) launches the threshold operation. Line 328 submits the output transfer. Stop at line 328 so you can inspect the tile before the CPU issues that transfer.

Use the following commands one line at a time for a fresh test run with OpenOCD on this machine. Reset and load replace the running program. Omit those two steps if the correct firmware is already loaded and you need to keep its state. At `zta status`, look for **recording** and **snapshot reads**. If capture is stopped, issue `zta log on` before continuing.

```gdb
set pagination off
set remotetimeout 60
set arch riscv:rv32
target remote localhost:3333
monitor reset halt
load
source ../../tools/gdb/zta.py
zta status
zta break canny.m:328
continue
```

The unit tests run in sequence, so earlier tests may take time. When GDB stops, inspect the recent events.

```gdb
zta where
zta log 30
zta symbols canny2
```

- **Location.** Confirm that the stop maps to `canny.m:328`. The CPU has reached the transfer instruction. The transfer itself may not yet appear in the trace.
- **Context.** Find the relevant `canny.m:323` PCORE launch in the log and note its VM, the hardware execution context. The following reads assume VM0 and core 0. Select VM1 if that is where your tile ran.
- **Timing.** The CPU breakpoint does not freeze the accelerator. Halt all CPU threads and let queued work finish. If the debugger reports a busy accelerator, wait and retry. Memory and registers show current contents. The trace only preserves events.

```gdb
zta vm 0
zta core 0
zta print canny2::threshold_lo
zta print canny2::threshold_hi
zta print canny2::output[0] x16
```

### 5.3 Verify the Canny result

| Check | Expected result | If it differs |
| --- | --- | --- |
| Thresholds | **81 and 163** for the unit test | Verify the test image, VM and graph parameters. The demo uses 81 and 100. |
| First output vector | Each valid lane holds `0x0000` or `0x00ff`. | Confirm this tile still occupies the selected core. Check the threshold stage and its input. |
| Full image | All 40,000 bytes agree with the stored image and the CPU reference. | Identify the first differing pixel. Compare the gradient, direction and suppressed maxima in order. |

Use `info breakpoints` to find the transfer breakpoint. Disable it to avoid stopping at every tile. In [test_canny](../SW/src/test.cpp#L789), catch the two mismatch exits and the successful path. This session assumes the transfer breakpoint is number 1. Substitute the number GDB reported.

```gdb
disable 1
tbreak test.cpp:790
tbreak test.cpp:803
tbreak test.cpp:805
continue
```

At this revision, line 790 means the saved image differs and line 803 means the CPU reference differs. Reaching `free(buf)` at line 805 confirms both comparisons passed. One mismatch branch calls `exit(0)`, so a zero exit status alone cannot establish success. If line numbers move, use the same statements in your checkout.

If a comparison fails, ask the agent to find the first difference between `buf` and `output` while both buffers are valid. Record the coordinates, expected and actual values, selected VM and trace. Keep the reference and test data fixed while it investigates.

## 6. Measure, improve and deploy

Capture a continuous run of the workload between stops. Start with `zta profile` to see which engines were active, then look at overlap and idle periods. Use the same image, application build, target clock and measurement boundaries on every run.

![Illustrative trace of a DDR read from cycles 0 to 40, PCORE computation from 20 to 80 and a DDR write from 70 to 100. Compute and DDR overlap for 30 cycles.](images/ai_trace.svg)

**Reading the diagram.** In this illustrative 100-cycle window, PCORE works for 60 cycles and DDR for 70. The read overlaps 20 cycles of computation and the write overlaps another 10. Adding 60 and 70 counts those 30 cycles twice. An idle period is a reason to inspect the transfer schedule. The trace alone cannot prove why an engine waited.

Ask the agent to change one operation at a time. Compare the output again before accepting the timing result. Measure the full application on the target too. A short trace covers only the captured interval, and the PC simulator measures the host CPU.

**Return to the normal application.** From the repository root, clean the test build and rebuild with the defaults `UNIT_TEST=no` and `DEBUG=no`.

```bash
make -C SW clean
make -C SW -j4 all
```

[Load the new application ELF](GettingStarted.md#36-upload-the-software-image-with-gdb) and [run the demos](GettingStarted.md#38-run-the-program). For the chatbot, use the [packed FPGA models](GettingStarted.md#35-demo-preparation). Keep the PC reference and regression test for the next kernel.

## 7. Work in progress

| Feature | Planned workflow | What you can use today |
| --- | --- | --- |
| **Verilator — Work in progress** | Run accelerator RTL with a simulated memory system and connect GDB on a PC. This would let an agent exercise accelerated kernels before a board is available. | Run CPU references in [the PC simulator](#2-run-the-pc-simulator). The [existing RTL simulation](GettingStarted.md#6-running-ztachip-in-rtl-simulation) exercises separate hardware tests. Use an FPGA for the GDB walkthrough. |
| **Dedicated ztachip VS Code extension — Work in progress** | Inspect the execution timeline, PCORE registers, tensors and differences between reference and target output in graphical views. | Use the supplied PC launch profiles and a VS Code terminal for the target GDB session. |
| **Automated optimization — Work in progress** | Let an agent repeatedly build, run, compare and profile a kernel under developer review. | Give an agent with shell access the procedure and expected result. Ask it to report which checks actually ran and leave hardware results unconfirmed when no board is available. |

## 8. GDB command reference

This lookup covers the commands registered by [zta.py](../tools/gdb/zta.py). Use them from the same session as the [Canny example](#52-check-a-canny-tile-in-gdb). In the syntax column, brackets enclose optional arguments. `N` after a log or profile command selects the newest 1–127 records and defaults to all retained records.

### 8.1 Navigation and tracing

| Syntax | Purpose |
| --- | --- |
| `zta` | Show a compact command list. GDB’s `help zta` lists subcommands and `help zta COMMAND` gives details. |
| `zta status` | Show free DP instruction slots, pending indications and trace state without consuming either queue. All 127 slots free means the queue is empty. Engines may still be active. |
| `zta break FILE.m:LINE` | Find the enclosing `>` instruction, map its generated `.m.c` macro to the ELF and set a RISC-V breakpoint. A multi-line instruction maps to its first line. A missing exact location can indicate an optimized or stale build. |
| `zta where` | Show the selected CPU frame, program counter and original `.m` instruction if mapped. Ordinary C/C++ frames retain their own location. |
| `zta log [N]` | Show the selected records oldest first. Read cycle, VM, event and source. Snapshot reads preserve the trace. Legacy FIFO reads may consume it. |
| `zta log on` | Start or resume recording. On snapshot hardware existing records remain until overwritten. |
| `zta log off` | Pause capture while keeping the recorded history available. |
| `zta log clear` | Discard all captured records without changing the recording state. Save anything you need first. |

On snapshot hardware the newest 127 records survive a wrap. One record may produce several rows. The first displayed timed record sets cycle zero. Transfers show their endpoints, vector width (`V`) and precision multiplier (`X`). Shared DDR activity can cover several transfers. A `PCORE idle` row may close a group of overlapping launches. `PRINT` records carry data in place of a timestamp.

### 8.2 Profiling

| Syntax | Purpose |
| --- | --- |
| `zta profile [N]` | Measure busy cycles and percentages for PCORE, FPU, DDR and local memory activity across both VMs. Overlapping rows can sum to more than 100%. |
| `zta profile source [N]` | Group complete PCORE and FPU intervals by source. Show count, minimum, maximum, mean and total cycles. Partial, overlapping and untagged intervals are excluded. Transfers are counted at issue. |
| `zta profile overlap [N]` | Measure concurrent PCORE, FPU and DDR activity in pairs, simultaneous VM activity and time when all monitored units were idle. |
| `zta profile stalls [N]` | Locate compute idle gaps and report what else was active during each gap. A gap at a window boundary can be incomplete. |
| `zta profile all [N]` | Run all four reports on one snapshot so their time windows agree. |

Profiling requires snapshot support and at least two timed records at different cycles. The 17-bit timestamp wraps every 131,072 clocks. Longer gaps, including time stopped in GDB, can make timing ambiguous. The script uses `main_clock_c` from the local FPGA configuration or assumes 125 MHz. Verify that frequency before using microseconds.

### 8.3 Symbolic inspection

| Syntax | Purpose |
| --- | --- |
| `zta vm [N]` | Show the selection or set the accelerator context to 0 or 1. Use the VM shown by the relevant launch. |
| `zta core [N]` | Show or select the physical PCORE. Selectors accept 0–31. Hardware reads validate the actual core count. |
| `zta thread [N]` | Show or select a PCORE thread from 0–15. Symbolic reads respect the kernel’s thread count. Shared variables ignore the thread. |
| `zta symbols [TEXT]` | List the loaded ELF’s class variables, optionally filtered by a case-sensitive substring. Entries identify storage, shape, lane width and physical offset or slot. |
| `zta fields PTR` or `zta fields TYPE@OFFSET` | List top-level SRAM workspace fields with their types and byte offsets. Use the selected CPU frame’s pointer or a known structure type and base. |
| `zta print EXPR [TYPE]` | Read `CLASS::NAME` at the selected VM, core and thread, or `PTR->FIELD` in SRAM. Qualify ambiguous symbols with `MODULE.m!`. A known `TYPE@OFFSET` can replace an unavailable pointer. Append array indices to narrow a selection. The last vector index selects a lane. |

Selections start at zero and affect symbolic PCORE reads only. Named integer and pointer registers follow the compiler’s allocation. A pointer reports its location and element index. Read the data separately. SRAM fields use their declared types unless a naturally aligned override fits exactly. A symbolic read shows at most 256 elements.

### 8.4 Direct memory and register inspection

Halt all RISC-V threads and wait for the accelerator to become idle. Use a single debugger. Read selectors can be interrupted by new work. Recheck the current context if a read fails. Physical slots may contain values left by an earlier kernel.

| Syntax | Units and limits |
| --- | --- |
| `zta sram BYTE_OFFSET [COUNT [TYPE]]` | Read the 32 KiB scratch memory by byte offset or absolute address `0x40000000`–`0x40007fff`. Default is eight `x32` words. Use natural alignment. |
| `zta pcore VM CORE THREAD [INDEX [COUNT [TYPE]]]` | Read 16-bit elements starting at index 0 by default. Default count is eight, type `i16`. Use threads 0–15 with 128 elements each, `T/8` for compact threads 0–7 with 256 each, or `shared` for 2,048 shared elements. |
| `zta xreg VM CORE THREAD SLOT [TYPE]` | Read eight 32-bit accumulator lanes. Normal threads have slots 0–7. Compact `T/8` threads have slots 0–15. Choose `i32` (default), `u32` or `x32`. |
| `zta ireg VM CORE THREAD [SLOT [TYPE]]` | Read I0–I3 as signed 13-bit integers by default. Specify slot 0–3 for one register. |
| `zta preg VM CORE THREAD [SLOT [TYPE]]` | Read P0–P3 in hexadecimal by default or select one slot. For a pointer, bit 12 selects shared storage when set. The lower 12 bits index scalars or vectors according to the declared type. |

- **SRAM and PCORE memory** accept counts of 1–256 elements within the selected area. `i` means signed, `u` unsigned and `x` hexadecimal. SRAM accepts 8-, 16- and 32-bit integers, `fp16`, `bf16` and `fp32`. PCORE memory accepts 16-bit integers, `fp16` and `bf16`.
- **Integer and pointer registers** use numeric threads 0–15. Specify `i13`, `u13` or `x13` after a slot. Their `i16`, `u16` and `x16` aliases keep the 13-bit interpretation. A vector pointer counts whole vectors. Multiply its index by the declared lane count to locate the first element.
- **Missing names or locations** usually call for checking the matching ELF and generated files. If the script reports an unsupported read, confirm that the FPGA image includes that inspection capability. A software rebuild alone cannot add a hardware inspection port.

[Back to the workflow](#1-how-to-work-with-an-ai-agent) · [FPGA setup](GettingStarted.md) · [VisionAI guide](visionai_programmer_guide.md) · [Kernel programming guide](ztachip_programmer_guide.md)
