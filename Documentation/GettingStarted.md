[&#8592; Home](index.md)

# Getting Started with ztachip on an FPGA or PC

<a id="getting-started-running-a-visionai-demo-on-artix-7-fpga"></a>

<details>
<summary><b>Contents</b></summary>

- [1. Software Build Procedure](#1-software-build-procedure)
  - [1.1 Prerequisites (Ubuntu)](#11-prerequisites-ubuntu)
  - [1.2 Download and Build the RISC-V Toolchain](#12-download-and-build-the-risc-v-toolchain)
    - [1.2.1 Option 1: Use the Prebuilt Toolchain](#121-option-1-use-the-prebuilt-toolchain)
    - [1.2.2 Option 2: Build the Toolchain from Source](#122-option-2-build-the-toolchain-from-source)
  - [1.3 Download ztachip](#13-download-ztachip)
  - [1.4 Build ztachip](#14-build-ztachip)
  - [1.5 MicroPython Integration (Recommended)](#15-micropython-integration-recommended)
- [2. FPGA Build Procedure](#2-fpga-build-procedure)
  - [2.1 Installing Vivado WebPACK Edition](#21-installing-vivado-webpack-edition)
  - [2.2 Create the Project File](#22-create-the-project-file)
  - [2.3 Build and Flash the FPGA Image](#23-build-and-flash-the-fpga-image)
  - [2.4 Support for Open-Source Toolchains](#24-support-for-open-source-toolchains)
- [3. Running the Demos](#3-running-the-demos)
  - [3.1 Preparing the Hardware](#31-preparing-the-hardware)
  - [3.2 Open the Serial Port](#32-open-the-serial-port)
  - [3.3 Download and Build OpenOCD](#33-download-and-build-openocd)
  - [3.4 Launch OpenOCD](#34-launch-openocd)
  - [3.5 Demo Preparation](#35-demo-preparation)
  - [3.6 Upload the Software Image with GDB](#36-upload-the-software-image-with-gdb)
    - [3.6.1 Bare-Metal Mode](#361-bare-metal-mode)
    - [3.6.2 MicroPython Mode (Recommended)](#362-micropython-mode-recommended)
  - [3.7 Start the Image Transfer](#37-start-the-image-transfer)
  - [3.8 Run the Program](#38-run-the-program)
  - [3.9 Benchmark](#39-benchmark)
    - [3.9.1 Benchmark Results](#391-benchmark-results)
    - [3.9.2 Conclusion](#392-conclusion)
- [4. Running ztachip in PC Simulation Mode](#4-running-ztachip-in-pc-simulation-mode)
  - [4.1 PC Requirements and Setup](#41-pc-requirements-and-setup)
    - [4.1.1 Windows Setup](#411-windows-setup)
    - [4.1.2 Linux Setup](#412-linux-setup)
    - [4.1.3 Get the Source Code](#413-get-the-source-code)
  - [4.2 Generate the PC ZUF Files](#42-generate-the-pc-zuf-files)
    - [4.2.1 Windows PowerShell](#421-windows-powershell)
    - [4.2.2 Linux Shell](#422-linux-shell)
    - [4.2.3 Verify the Export](#423-verify-the-export)
  - [4.3 Create and Build the Windows Project](#43-create-and-build-the-windows-project)
  - [4.4 Create and Build the Linux Project](#44-create-and-build-the-linux-project)
  - [4.5 Build and Debug with VS Code](#45-build-and-debug-with-vs-code)
  - [4.6 Test the Chatbot](#46-test-the-chatbot)
    - [4.6.1 Use Another Image or Model Directory](#461-use-another-image-or-model-directory)
  - [4.7 Troubleshooting PC Simulation](#47-troubleshooting-pc-simulation)
- [5. Porting ztachip to Other FPGAs, ASICs, and SoCs](#5-porting-ztachip-to-other-fpgas-asics-and-socs)
  - [5.1 Porting the Hardware Stack](#51-porting-the-hardware-stack)
  - [5.2 Porting the Software Stack](#52-porting-the-software-stack)
- [6. Running ztachip in RTL Simulation](#6-running-ztachip-in-rtl-simulation)
  - [6.1 Build the Simulation Image](#61-build-the-simulation-image)
  - [6.2 Compile and Run the RTL](#62-compile-and-run-the-rtl)

</details>

Use Sections 1–3 to build and run the vision and AI demos on a Digilent Arty A7 board and review the benchmark results.

**Running on a PC?** Go directly to [Section 4](#4-running-ztachip-in-pc-simulation-mode) to run the vision demos on Windows or Linux, generate the optional chatbot models and ask questions about a local image.

[Section 5](#5-porting-ztachip-to-other-fpgas-asics-and-socs) covers porting ztachip to another FPGA, ASIC or SoC. [Section 6](#6-running-ztachip-in-rtl-simulation) describes how to simulate the hardware design.

## 1. Software Build Procedure

### 1.1 Prerequisites (Ubuntu)

Install the required Ubuntu packages:

```bash
sudo apt-get install autoconf automake autotools-dev curl python3 \
    libmpc-dev libmpfr-dev libgmp-dev gawk build-essential \
    bison flex texinfo gperf libtool patchutils bc \
    zlib1g-dev libexpat-dev python3-pip

pip3 install numpy
```

### 1.2 Download and Build the RISC-V Toolchain

#### 1.2.1 Option 1: Use the Prebuilt Toolchain

Download the prebuilt RISC-V [toolchain](https://github.com/ztachip/ztachip/releases/download/AI_agents/riscv.tar.gz).

Then extract it into `/opt`:

```bash
sudo tar -xzvf riscv.tar.gz -C /
```

The toolchain will be installed under:

```text
/opt/riscv
```

#### 1.2.2 Option 2: Build the Toolchain from Source

If you prefer to build the RISC-V GNU toolchain yourself:

```bash
export PATH=/opt/riscv/bin:$PATH

git clone https://github.com/riscv/riscv-gnu-toolchain
cd riscv-gnu-toolchain

./configure --prefix=/opt/riscv --with-arch=rv32im --with-abi=ilp32

sudo make
```

### 1.3 Download ztachip

Clone the ztachip repository:

```bash
git clone https://github.com/ztachip/ztachip.git
```

### 1.4 Build ztachip

Add the RISC-V toolchain to your path and build the ztachip compiler, file system, kernels, and software image:

```bash
export PATH=/opt/riscv/bin:$PATH

cd ztachip

cd SW/compiler
make clean all

cd ../fs
python3 bin2c.py

cd ..
make clean all -f makefile.kernels
make clean all
```

### 1.5 MicroPython Integration (Recommended)

ztachip can run under MicroPython, providing a Python programming interface for accessing ztachip functionality.

See the [MicroPython Programmer's Guide](../micropython/MicropythonUserGuide.md) for more information.

To build ztachip with MicroPython:

```bash
git clone https://github.com/micropython/micropython.git

cd micropython/ports

cp -avr <ztachip installation folder>/micropython/ztachip_port .

cd ztachip_port

export PATH=/opt/riscv/bin:$PATH
export ZTACHIP=<ztachip installation folder>

make clean
make
```

## 2. FPGA Build Procedure

The reference FPGA implementation uses Xilinx Vivado. The steps below create the
Vivado project, build the FPGA image, and program it into the board's flash.

### 2.1 Installing Vivado WebPACK Edition

Vivado WebPACK edition is a free IDE for the Artix-7 FPGA family.

[Installing Vivado WebPACK edition](https://www.xilinx.com/support/download.html)

### 2.2 Create the Project File

Launch Vivado.

On the TCL console command line, issue the following commands:

```tcl
cd <ztachip installation folder>/HW/examples/GHRD
set argv linux # For Linux Only
source create_project.tcl
```

A project file `ztachip.xpr` should be created after `create_project.tcl` has finished executing.

### 2.3 Build and Flash the FPGA Image

Open the Vivado project file `ztachip/HW/examples/GHRD/ztachip.xpr`.

Then start with the synthesis step as shown below.

![vivado step1](images/vivado_step1.bmp)

After the synthesis step has been completed, Vivado will prompt you to continue with the implementation step. Choose the option and click OK.

![vivado step2](images/vivado_step2.bmp)

After the implementation step has been completed, Vivado will prompt you to continue with the bitstream generation step. Choose the option and click OK.

![vivado step3](images/vivado_step3.bmp)

After the bitstream generation step has been completed, Vivado will prompt you to open the Hardware Manager. Choose the option and click OK.

![vivado step4](images/vivado_step4.bmp)

Make sure your board is connected to the PC with the USB cable provided in the Arty development package.

From the Hardware Manager, connect to the target as shown below.

![vivado step5](images/vivado_step5.bmp)

On the left panel, click on the "Add Configuration Memory Device" menu option, then choose to create the flash device as shown below.

![vivado step5_1](images/vivado_step5_1.bmp)

Then program the board as shown below. The image to be flashed is `ztachip/HW/examples/GHRD/ztachip.runs/impl_1/main.bin`.

If the file is not there, verify that the `-bin` option is selected under Project Settings/Bitstream, then rerun the bitstream generation step.

![vivado step7](images/vivado_step7.bmp)

That's it. Your board's FPGA will be programmed with the new image automatically after a power reboot.

### 2.4 Support for Open-Source Toolchains

Open-source toolchains normally support only Verilog.

You can convert the ztachip RTL to Verilog using GHDL.

Install [GHDL](https://github.com/ghdl/ghdl).

Then convert the RTL code from VHDL to Verilog with the command below.

```bash
cd <ztachip folder>/tools/ghdl
./convert.sh
```

All VHDL code will be converted and combined into a single file, `tools/ghdl/soc.v`.

As an example of an all-Verilog project, create the Vivado project using [create_project2.tcl](../HW/examples/GHRD/create_project2.tcl) instead.

## 3. Running the Demos

### 3.1 Preparing the Hardware

The reference design requires the following hardware components:

- [Digilent Arty A7-100T development board](https://digilent.com/shop/arty-a7-artix-7-fpga-development-board/)
- [Digilent Pmod VGA module](https://digilent.com/shop/pmod-vga-video-graphics-array/)
- [Camera module](https://www.aliexpress.com/item/1005009373256992.html)

Attach the VGA and camera modules to the Arty A7 board as shown below.

![Arty A7 Board](images/arty_board.bmp)

Connect the camera module to the Arty A7 board as shown below.

![Camera connected to Arty A7](images/camera_and_arty_connect.bmp)

### 3.2 Open the Serial Port

Both demos accept input through the Arty A7 USB serial port. For MicroPython, configure Enter to send only a carriage return (CR).

Serial-port flow control must be disabled.

For example:

```bash
sudo minicom -w -D /dev/ttyUSB1
```

> **Note:** After connecting to the serial port for the first time, reset the board by pressing the button next to the USB port. Wait for the green LED to turn on. The USB serial interface must be the first device to connect to USB before ztachip.

### 3.3 Download and Build OpenOCD

OpenOCD provides the JTAG connection used by the GDB debugger.

In this example, the program is loaded onto the board using **GDB + JTAG**.

Install the required packages:

```bash
sudo apt-get install libtool automake libusb-1.0.0-dev \
    texinfo libusb-dev libyaml-dev pkg-config
```

Download and build OpenOCD:

```bash
git clone https://github.com/SpinalHDL/openocd_riscv

cd openocd_riscv

./bootstrap
./configure --enable-ftdi --enable-dummy

make
```

Copy the ztachip OpenOCD configuration files into the OpenOCD directory:

```bash
cp <ztachip installation folder>/tools/openocd/soc_init.cfg .
cp <ztachip installation folder>/tools/openocd/usb_connect.cfg .
cp <ztachip installation folder>/tools/openocd/xilinx-xc7.cfg .
cp <ztachip installation folder>/tools/openocd/jtagspi.cfg .
cp <ztachip installation folder>/tools/openocd/cpu0.yaml .
```

### 3.4 Launch OpenOCD

Make sure the **green LED below the reset button near the USB connector is on**. This indicates that the FPGA has been configured correctly.

Then launch OpenOCD to provide the JTAG connection for GDB:

```bash
cd <openocd_riscv installation folder>

sudo src/openocd \
    -f usb_connect.cfg \
    -c 'set MURAX_CPU0_YAML cpu0.yaml' \
    -f soc_init.cfg
```

Keep OpenOCD running while using GDB.

### 3.5 Demo Preparation

The chatbot loads two ZUF files over Ethernet. On the host PC, start in the repository root with 64-bit Python 3.11 or later. Use a fresh output directory.

```bash
cd SW/apps/llm/models
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r requirements.txt
python generate_zuf.py --out-dir generated --embedding INT8 --fp16-subnormals off
```

The [generator](../SW/apps/llm/models/generate_zuf.py) downloads a pinned revision of `HuggingFaceTB/SmolVLM2-256M-Video-Instruct` from Hugging Face. The defaults match the demo firmware. The text model uses INT8 token embeddings, and the generator sets FLOAT16 subnormals to zero in both models because the target FPU does not support them. See the [model instructions](../SW/apps/llm/models/README.md) for Windows setup or a local checkpoint.

Set the PC Ethernet interface connected to the board to `10.10.10.10`. Copy these files directly into the TFTP server's root directory, preserving the filenames and case.

- `generated/TEXT_ZTA.ZUF` contains the language model and tokenizer.
- `generated/VISION_ZTA_Z.ZUF` contains the vision encoder and projector.

Start the TFTP server on that interface and keep it running while the board downloads the models.

### 3.6 Upload the Software Image with GDB

#### 3.6.1 Bare-Metal Mode

To run ztachip without MicroPython integration, open another terminal and start GDB with the standalone ztachip software image:

```bash
export PATH=/opt/riscv/bin:$PATH

cd <ztachip installation folder>/SW/src

riscv32-unknown-elf-gdb ../build/ztachip.elf
```

#### 3.6.2 MicroPython Mode (Recommended)

To run ztachip with MicroPython integration, open another terminal and start GDB with the MicroPython firmware image:

```bash
export PATH=/opt/riscv/bin:$PATH

cd <MicroPython installation folder>/ports/ztachip_port

riscv32-unknown-elf-gdb ./build/firmware.elf
```

### 3.7 Start the Image Transfer

From the GDB prompt, enter:

```gdb
set pagination off
target remote localhost:3333
set remotetimeout 60
set arch riscv:rv32
monitor reset halt
load
```

### 3.8 Run the Program

After GDB finishes loading the program, resume execution at the GDB prompt.

```gdb
continue
```

- **Bare metal** starts in chatbot mode. Press a board button to cycle through the demos.
- **MicroPython** starts at the serial console. Press **Ctrl+E**, paste [chatbot.py](../micropython/examples/chatbot.py), then press **Ctrl+D** to run it. A board button returns you to the console.

Wait for the models to download and the input cursor to appear on the display. For text-only chat, type a question in the serial terminal and press Enter.

To ask about the camera image, enter `$IMAGE` on a line by itself. Wait for `Ask something about the image`, then enter a question such as `What do you see?`

The first question processes the image tokens. Later questions reuse the same image, but each starts without the previous questions and answers. Enter `$IMAGE` again to capture a new frame.

**Any key cancels image processing or answer generation.** Wait for the cursor before typing the next command.

[Demo video](https://www.youtube.com/watch?v=032UpIU4tdA) · [More MicroPython examples](../micropython/examples)

### 3.9 Benchmark

Small LLM inference performance on edge devices is largely constrained by **memory bandwidth**. In these scenarios, additional compute capability provides limited benefit when processing cores spend most of their time waiting for model data to be transferred from memory.

For this reason, a useful metric for comparing edge LLM implementations is:

**Tokens per second (TPS) per GB/s of memory bandwidth**

#### 3.9.1 Benchmark Results

The following results compare **ztachip running on the Arty platform** with the Raspberry Pi 4 and Raspberry Pi 5.

LLM inference performance can be divided into two main components:

- **Fixed component:** Dominated by matrix multiplication and model-weight transfers. This represents the primary bottleneck and cost for many edge AI applications, where long chat histories and large context windows are less common.

- **Variable component:** Dominated by attention mechanisms and softmax calculations across the context window. ztachip includes a dedicated FPU compute unit capable of processing context operations at rates that match the available DDR memory-transfer bandwidth, keeping this component primarily memory-bound.

The comparison below focuses on the **fixed-cost component** by using shorter prompts and questions.

*Raspberry Pi benchmark data sourced from [arXiv:2511.07425v1](https://arxiv.org/html/2511.07425v1).*

| Platform | Performance | Memory Bandwidth | Efficiency |
| :--- | ---: | ---: | ---: |
| **Raspberry Pi 4** | 11 TPS | 12 GB/s | 0.92 TPS/(GB/s) |
| **Raspberry Pi 5** | 32 TPS | 17 GB/s | 1.88 TPS/(GB/s) |
| **ztachip (Arty)** | 8 TPS | 1.2 GB/s | **6.70 TPS/(GB/s)** |

#### 3.9.2 Conclusion

The Raspberry Pi platforms achieve higher raw token-generation rates because they provide substantially higher overall hardware and memory-bandwidth resources.

However, **ztachip achieves significantly higher utilization of the available memory bandwidth**:

- **7.2× more efficient** than the Raspberry Pi 4
- **3.5× more efficient** than the Raspberry Pi 5

This efficiency is particularly important for low-cost and resource-constrained edge AI platforms, where memory bandwidth and power are often more limited than compute capability.

## 4. Running ztachip in PC Simulation Mode

Run the [board demo](../SW/src/vision_ai.cpp) on a Windows or Linux desktop. **You can skip Sections 1–3.** The simulated camera starts with [camera.bmp](../SW/sim_pc/camera.bmp). Press **F2** to switch to [camera2.bmp](../SW/sim_pc/camera2.bmp) and press it again to switch back. A resizable window shows the board's display buffer, including the image, text and detection boxes. No FPGA, GPU, camera, RISC-V toolchain, Vivado, OpenOCD or TFTP server is required.

The [PC project](../SW/sim_pc/README.md) calls `ztachip_demo()`. CMake sets `ZTA_SIM=1` to select the CPU reference kernels. Execution time depends on the PC. For RTL simulation, see [Section 6](#6-running-ztachip-in-rtl-simulation).

For a first run, [install the tools](#41-pc-requirements-and-setup), then build on [Windows](#43-create-and-build-the-windows-project) or [Linux](#44-create-and-build-the-linux-project). Object detection, edge detection, Harris corners, optical flow and the four-panel view use the files included in the repository. [Generate the PC ZUF files](#42-generate-the-pc-zuf-files) to enable the chatbot.

### 4.1 PC Requirements and Setup

Use a 64-bit PC. For the supplied SmolVLM2-256M example, a practical starting point is **8 GB of RAM and 4 GB of free disk space** after installing the development tools. The first export downloads about 1 GB of model data and writes about 227 MB of ZUF files. Once the files are available, inference runs locally without an Internet connection.

| Component | Windows x64 | Linux x86-64 |
| --- | --- | --- |
| C11 and C++17 build tools | Visual Studio 2022, MSVC v143 x64/x86 tools and Windows SDK | GCC with G++ and GNU Make |
| Project generator | CMake 3.21 or later on PATH | CMake 3.21 or later on PATH |
| Graphics and keyboard | CMake fetches SDL2 if needed | Graphical desktop and SDL2 development package |
| Model generation only | 64-bit Python 3.12 with the `py` launcher, pip and venv | 64-bit Python 3.11 or later with pip and venv, preferably 3.12 |
| Optional tools | Git for cloning, VS Code for editing and debugging | Git for cloning, VS Code and GDB for debugging |

CMake looks for SDL2 2.0.18 or newer. If unavailable, the first configure downloads a pinned SDL2 source archive and builds it with the simulator. For an offline build, install SDL2 or pass `-DFETCHCONTENT_SOURCE_DIR_SDL2=PATH_TO_SDL2_SOURCE` when configuring.

#### 4.1.1 Windows Setup

Install [Visual Studio 2022](https://visualstudio.microsoft.com/vs/older-downloads/). In Visual Studio Installer, select **Modify** and enable [Desktop development with C++](https://learn.microsoft.com/en-us/cpp/build/vscpp-step-0-installation?view=msvc-170). Include MSVC v143, a Windows SDK and **C++ CMake tools for Windows**. You can also install [CMake](https://cmake.org/download/) separately and add it to PATH.

To generate the models, install [Python for Windows](https://www.python.org/downloads/windows/) with the 64-bit Python 3.12 runtime and the `py` launcher. If you use the Python install manager, run `pymanager install 3.12`. Install [Git for Windows](https://git-scm.com/downloads/win) if you plan to clone the repository. Open **Developer PowerShell for VS 2022** from the Start menu and check the tools. Skip the Python check if you already have the PC ZUF files.

```powershell
Get-Command cl.exe
cmake --version
py -3.12 --version
```

#### 4.1.2 Linux Setup

On Ubuntu 24.04, install the following packages. On another distribution, install the equivalent packages and check the versions against the table above.

```bash
sudo apt update
sudo apt install git build-essential cmake libsdl2-dev python3 python3-venv python3-pip
g++ --version
cmake --version
python3 --version
```

For VS Code debugging on Ubuntu, also run `sudo apt install gdb`. If your distribution supplies an older CMake, install [CMake 3.21 or later](https://cmake.org/download/) and check that `cmake --version` finds it.

#### 4.1.3 Get the Source Code

If you already have ztachip, open a terminal at the repository root, the directory containing `SW` and `HW`. Otherwise, run these commands in PowerShell or a Linux shell.

```text
git clone https://github.com/ztachip/ztachip.git
cd ztachip
```

Check that your checkout contains `SW/sim_pc/CMakePresets.json` and that `SW/apps/llm/models/generate_zuf.py` supports `--target sim_pc`. If you received the PC simulator as a separate update, apply it at the repository root before continuing.

### 4.2 Generate the PC ZUF Files

Skip this section if you only want the other demos. The chatbot loads **both** the text and vision models at startup, even for a text-only question. If you already have the two PC files listed below, reuse them and skip the export. Rebuilding the C++ program does not require regenerating the models.

Use **`--target sim_pc`** on Windows and Linux. The [generator](../SW/apps/llm/models/generate_zuf.py) keeps the matrix weights and scales in row-major order for the reference kernels. Section 3.5 generates packed weights for the FPGA. Renaming those files will not convert them.

Run **one** of the following blocks from the repository root. The commands create an isolated Python environment and use its interpreter directly, so no activation step is needed. The first export downloads the pinned `HuggingFaceTB/SmolVLM2-256M-Video-Instruct` checkpoint from Hugging Face.

If you already downloaded the checkpoint, append `--checkpoint "PATH_TO_CHECKPOINT"` to the `generate_zuf.py` command. Supply the directory containing the model weights and JSON files. See the [model generator instructions](../SW/apps/llm/models/README.md) for the required filenames.

#### 4.2.1 Windows PowerShell

```powershell
Push-Location SW\apps\llm\models
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
Pop-Location
```

#### 4.2.2 Linux Shell

```bash
cd SW/apps/llm/models
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
cd ../../../..
```

#### 4.2.3 Verify the Export

Keep the defaults for INT8 token embeddings and disabled FP16 subnormals. With `--verify-known`, the generator checks the SHA-256 digest of each output against the expected PC model. Wait for `Completed. Report:` and check `SW/apps/llm/models/generated_pc/`.

| File | Purpose |
| --- | --- |
| `VISION_SIM_PC.ZUF` | Vision encoder and projector, 105,502,337 bytes |
| `TEXT_SIM_PC.ZUF` | Language model, token embeddings and tokenizer, 121,099,489 bytes |
| `build_report.json` | Export settings, file hashes and verification results |

The report should show `"target": "sim_pc"` and `"requested_comparisons_passed": true`. Generate the files once and reuse them on both operating systems. Keep them in the directory above or pass their directory when launching the chatbot.

### 4.3 Create and Build the Windows Project

In **Developer PowerShell for VS 2022**, start at the repository root. Run these commands on the Windows host, including when the source folder is shared with a Linux VM.

```powershell
Set-Location SW\sim_pc
cmake --list-presets
cmake --preset windows
cmake --build --preset windows
.\build\windows\RelWithDebInfo\sim_pc.exe
```

The `windows` preset generates an x64 Visual Studio 2022 solution under `build\windows`. The build uses **RelWithDebInfo** for optimized CPU inference with debug symbols. When the display window opens, continue with [Section 4.6](#46-test-the-chatbot).

**To work in Visual Studio**, open `build\windows\ztachip_sim_pc.sln` after the configure step. Select **RelWithDebInfo** and **x64**. If needed, right-click **sim_pc** and choose **Set as Startup Project**. Press **Ctrl+Shift+B** to build and **F5** to run. CMake sets the debugger working directory to `SW\sim_pc`.

For unoptimized single-stepping, select **Debug** in Visual Studio or run the following commands from `SW\sim_pc`. Image processing will be slower in this configuration.

```powershell
cmake --build build\windows --config Debug
.\build\windows\Debug\sim_pc.exe
```

### 4.4 Create and Build the Linux Project

In a Linux terminal, start at the repository root. Use this procedure inside an Ubuntu VM, even if Windows hosts the VM.

```bash
cd SW/sim_pc
cmake --list-presets
cmake --preset linux
cmake --build --preset linux
./build/linux/sim_pc
```

The `linux` preset creates Makefiles in `build/linux` and builds the optimized **RelWithDebInfo** executable. Windows and Linux use different build directories, so the source tree and PC models can be shared. When the display window opens, continue with [Section 4.6](#46-test-the-chatbot).

For unoptimized single-stepping, create a separate Debug build from `SW/sim_pc`.

```bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug -j 4
./build/debug/sim_pc
```

### 4.5 Build and Debug with VS Code

[Visual Studio Code](https://code.visualstudio.com/download) is optional. Install the compiler and CMake for your operating system as described in [Section 4.1](#41-pc-requirements-and-setup). Generate the PC models before debugging the chatbot.

- Choose **File > Open Folder** and open `SW/sim_pc`. This folder contains the CMake presets, build tasks and launch profiles.
- Install the Microsoft **C/C++** and **CMake Tools** extensions recommended by the workspace. Linux debugging also requires GDB.
- Press **Ctrl+Shift+B** to configure and build with the host preset.
- Open **Run and Debug**. Select **Vision AI (Windows MSVC)** on Windows or **Vision AI (Linux GDB)** on Linux.
- Press **F5** and click the display window. Set a breakpoint in `CameraGetCapture` in `base/sim_pc.c` to inspect the input or in `ztachip_demo` in `SW/src/vision_ai.cpp` to follow the demo loop.

### 4.6 Test the Chatbot

**Type in the display window.** The simulator forwards keystrokes to the board UART. The terminal shows model-loading messages and a copy of the chatbot response. The original application tries the chatbot first. If the ZUF files are missing it reports a model-loading error and continues to the four-panel demo automatically.

| Input | Effect |
| --- | --- |
| F1 | Press the board button once to switch demos. |
| F2 | Switch the camera picture once per press. The selection stays active across demos. |
| Enter / Backspace | Submit a question or edit the input line. |
| Ctrl+C in the window | Interrupt the current chatbot operation. |
| Esc or close window | Exit the simulator. |

Press **F1** to cycle through Chatbot, MultiTasking, ObjectDetect, EdgeDetect, PointOfInterest and MotionDectect. In the last view, press **F2** to see a brief optical flow signal across the kitten on the left. The kitten moves six pixels horizontally between pictures. The motion view returns to black while the picture is still.

When the chatbot displays the input cursor, enter `$IMAGE` and press Enter. Wait for `Ask something about the image`. Then enter `What do you see?` and wait for the response before asking `How many cats are there?`. The example has two cats. Typing during inference can interrupt the response. Switch away and back with F1 for a fresh chatbot session.

#### 4.6.1 Use Another Image or Model Directory

Run `sim_pc` without arguments to enable **F2**. The simulator loads both camera files from `SW/sim_pc` once at startup and repeats the selected picture until you press **F2** again. In the chatbot, enter `$IMAGE` after switching to analyze the new picture. To test another pair, replace `camera.bmp` and `camera2.bmp` and restart the simulator. Use 640 × 480, 24-bit BMPs to avoid scaling.

Run `sim_pc image.bmp [model-directory]` to repeat a single frame with **F2** disabled. The board color node handles the 512 × 512 crop, padding and signed conversion for `$IMAGE`. These examples run from `SW/sim_pc` and hold the first frame still. The optional second argument selects the folder containing both SIM_PC ZUF files.

**Windows PowerShell**

```powershell
.\build\windows\RelWithDebInfo\sim_pc.exe camera.bmp ..\apps\llm\models\generated_pc
```

**Linux shell**

```bash
./build/linux/sim_pc camera.bmp ../apps/llm/models/generated_pc
```

### 4.7 Troubleshooting PC Simulation

| Symptom | What to check |
| --- | --- |
| CMake treats `windows` as a source directory or cannot find a preset | Run `cmake --version` and check for 3.21 or later. Change to `SW/sim_pc`, then run `cmake --list-presets`. Use `cmake --preset windows` in Windows PowerShell and `cmake --preset linux` in a Linux shell. |
| CMake cannot find a compiler | On Windows, check the Visual Studio 2022 C++ workload and reopen Developer PowerShell. On Ubuntu, install `build-essential` and check `g++ --version`. |
| The generator reports `Output already exists` | Reuse the verified files or choose a fresh `--out-dir` and pass that directory to the executable. The generator protects existing output files, including the report. |
| The chatbot is skipped | Check both `*_SIM_PC.ZUF` files under `SW/apps/llm/models/generated_pc`. The initial messages show the board's requested filenames. The simulator maps them to the PC files. |
| Cannot load camera bitmap | Check that `SW/sim_pc` contains both `camera.bmp` and `camera2.bmp`. A custom BMP path is relative to the directory where you launch the executable. |
| No display window | Run in a graphical desktop session. On Linux, install `libsdl2-dev` before configuring and use a fresh build directory if necessary. |
| Processing the image takes a long time | Use **RelWithDebInfo**. CPU reference kernels can take time to complete. Wait for the next prompt before typing. |

## 5. Porting ztachip to Other FPGAs, ASICs, and SoCs

<a id="4-porting-ztachip-to-other-fpgas-asics-and-socs"></a>

ztachip is designed so that the architecture and its applications can be ported to other hardware platforms.

The example provided with this repository is a reference design, implemented on the Arty A7 development kit from Digilent and based on the Xilinx Artix-7 FPGA. However, ztachip — both the software and the hardware stack — can be ported to any FPGA, ASIC or SoC platform by following the procedure described below.

### 5.1 Porting the Hardware Stack

<a id="41-porting-the-hardware-stack"></a>

- Update [HW/src/config.vhd](../HW/src/config.vhd) to match your platform or FPGA capabilities, such as resource availability, memory block size and SDRAM bus width.

- Compile all files under [HW/src](../HW/src). They are generic VHDL code without any special primitives, so they are ready to be ported to any FPGA or ASIC.

- Have a version of the [wrapper library](../HW/platform) for your FPGA or ASIC. There are 6 components that you need to map to your FPGA or ASIC library. They are mostly basic memory block primitives, so any FPGA or ASIC toolchain will have them. There is also a [wrapper version for simulation](../HW/platform/simulation) that you can reference for the expected behaviour.

- Reference [HW/examples/GHRD/main.v](../HW/examples/GHRD/main.v). This is the top component of the reference design. Base the top component of your own design on this example.

### 5.2 Porting the Software Stack

<a id="42-porting-the-software-stack"></a>

- Update `NUM_PCORE` in [SW/base/zta.h](../SW/base/zta.h) to be 8 for the large version and 4 for the small version. This must be the same value as `pid_gen_max_c` configured in [HW/src/config.vhd](../HW/src/config.vhd).

- Update the linker file [SW/linker.ld](../SW/linker.ld) to match your SoC's DDR memory size. The important parameters are `RAM`, `_heap_size` and `_stack_size`.

- Update the boot loader [SW/base/crt.S](../SW/base/crt.S) if your SoC has any special boot-loading method. In the provided example, the boot loader is simple, since it expects code and data to be loaded by JTAG before execution begins.

- Your SoC may have different peripherals, with new drivers to be implemented. All peripheral drivers are implemented in [SW/src/soc.cpp](../SW/src/soc.cpp).

- Refer [here](../HW/riscv/README.md) if you would like to use a different RISC-V implementation. ztachip uses [VexRiscv](https://github.com/SpinalHDL/VexRiscv) by default.

## 6. Running ztachip in RTL Simulation

<a id="5-running-ztachip-in-simulation"></a>

ztachip can also be run under an RTL simulator, without any board. The example
test programs exercise the tensor processor and report their results by blinking
a simulated LED.

### 6.1 Build the Simulation Image

<a id="51-build-the-simulation-image"></a>

First, build the example test program used for simulation.

The example test applications are located under:

```text
SW/apps/test
SW/sim
```

Build the simulation image:

```bash
export PATH=/opt/riscv/bin:$PATH

cd ztachip

cd SW/compiler
make clean all

cd ..
make clean all -f makefile.kernels
make clean all -f makefile.sim
```

The generated simulation memory image is:

```text
<ztachip>/SW/build/ztachip_sim.hex
```

Copy this file into the directory where you run your simulator.

The image will be loaded into the simulated memory.

### 6.2 Compile and Run the RTL

<a id="52-compile-and-run-the-rtl"></a>

Compile the RTL sources from the following directories:

```text
HW/src
HW/platform/simulation
HW/simulation
HW/riscv/sim
```

The top-level simulation component is:

```text
HW/simulation/main.vhd
```

Provide a clock to:

```text
main:clk
```

The following output should blink each time a test successfully passes:

```text
main:led_out
```
