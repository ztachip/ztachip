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
  - [4.6 Run the Simulator Demos](#46-run-the-simulator-demos)
    - [4.6.1 Use Another Image or Model Directory](#461-use-another-image-or-model-directory)
    - [4.6.2 Ask the Chatbot About a Picture](#462-ask-the-chatbot-about-a-picture)
  - [4.7 Develop an Application on the PC](#47-develop-an-application-on-the-pc)
    - [4.7.1 Follow a Frame Through the Graph](#471-follow-a-frame-through-the-graph)
    - [4.7.2 Add a Graph Node and Reference Kernel](#472-add-a-graph-node-and-reference-kernel)
    - [4.7.3 Save a Repeatable Test](#473-save-a-repeatable-test)
  - [4.8 Accelerate One Kernel at a Time](#48-accelerate-one-kernel-at-a-time)
    - [4.8.1 Map the Reference Algorithm to the Accelerator](#481-map-the-reference-algorithm-to-the-accelerator)
    - [4.8.2 Build and Check the Target Version](#482-build-and-check-the-target-version)
  - [4.9 Troubleshooting PC Simulation](#49-troubleshooting-pc-simulation)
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

**You can start here with just a Windows or Linux PC.** The [ztachip PC Simulator](../SW/sim_pc/README.md) runs the same [C++ application](../SW/src/vision_ai.cpp) as the board. Your CPU runs the reference kernels, two BMP files supply the camera images, and an SDL2 window displays the result. You can skip Sections 1–3 until you are ready to use an FPGA.

**First run.** [Install the tools and clone the repository](#41-pc-requirements-and-setup), then [build on Windows](#43-create-and-build-the-windows-project) or [build on Linux](#44-create-and-build-the-linux-project). Start the program without arguments. The vision demos use the files in the repository. Only the chatbot needs the [optional ZUF models](#42-generate-the-pc-zuf-files).

![MultiTasking on Linux with boxes around both cats, edges, red corner markers and motion on the left kitten](images/sim_pc_overview.png)

**The four-panel view after pressing F2.** Clockwise from the top left, the panels show object detection, Canny edges, optical flow and Harris corners. The motion panel goes black again once the image stops changing.

**Building your own application?** [Run the entire graph with CPU reference kernels](#47-develop-an-application-on-the-pc) first. Then [accelerate one kernel at a time](#48-accelerate-one-kernel-at-a-time), comparing each result against the reference. PC timing measures your host CPU. See [Section 6](#6-running-ztachip-in-rtl-simulation) for RTL simulation.

### 4.1 PC Requirements and Setup

Use a 64-bit PC with a graphical desktop. The PC build needs no FPGA, RISC-V toolchain, Vivado, OpenOCD, TFTP server, physical camera or GPU. You can build and run from a terminal without VS Code.

| Component | Windows x64 | Linux x86-64 |
| --- | --- | --- |
| C11 and C++17 build tools | Visual Studio 2022, MSVC v143 x64/x86 tools and a Windows SDK | GCC, G++ and GNU Make |
| Project generator | CMake 3.21 or later on PATH | CMake 3.21 or later on PATH |
| Display and keyboard | CMake can fetch SDL2 during configuration | SDL2 development package |
| Optional tools | Git for cloning, VS Code for debugging | Git for cloning, VS Code and GDB for debugging |
| Chatbot model export only | 64-bit Python 3.12 with the `py` launcher, pip and venv | Python 3.11 or later with pip and venv, preferably 3.12 |

CMake looks for SDL2 2.0.18 or newer. If it cannot find SDL2, the first configuration downloads and builds a pinned version. For an offline build, install SDL2 locally or add `-DFETCHCONTENT_SOURCE_DIR_SDL2=PATH_TO_SDL2_SOURCE` to the configure command, using the path to an extracted SDL2 source tree.

#### 4.1.1 Windows Setup

In [Visual Studio 2022](https://visualstudio.microsoft.com/vs/older-downloads/), open Visual Studio Installer, select **Modify** and choose [Desktop development with C++](https://learn.microsoft.com/en-us/cpp/build/vscpp-step-0-installation?view=msvc-170). Include MSVC v143, a Windows SDK and **C++ CMake tools for Windows**. You can also install [CMake](https://cmake.org/download/) separately and add it to PATH.

Install [Git for Windows](https://git-scm.com/downloads/win) to clone the repository. Open **Developer PowerShell for VS 2022** and check the tools.

```powershell
Get-Command cl.exe
cmake --version
git --version
```

#### 4.1.2 Linux Setup

On Ubuntu 24.04, use a terminal in a graphical session. On other distributions, install the equivalent packages.

```bash
sudo apt update
sudo apt install git build-essential cmake libsdl2-dev
g++ --version
cmake --version
```

For VS Code debugging, also run `sudo apt install gdb`. If your distribution supplies an older CMake, install [CMake 3.21 or later](https://cmake.org/download/).

#### 4.1.3 Get the Source Code

If you already have ztachip, open a terminal at the repository root, the directory containing `SW` and `HW`. Otherwise, run these commands in PowerShell or a Linux shell.

```text
git clone https://github.com/ztachip/ztachip.git
cd ztachip
```

The simulator project starts at `SW/sim_pc`. Keep the source tree in place when you run the executable. CMake records the path to `SW/fs` for the font, SSD model and labels. The program finds the two camera images in `SW/sim_pc`. If you move the checkout, configure a fresh build in its new location.

Continue with [Windows](#43-create-and-build-the-windows-project) or [Linux](#44-create-and-build-the-linux-project) for the vision demos. You can add the chatbot later.

### 4.2 Generate the PC ZUF Files

**Chatbot only.** To try the vision demos first, go straight to the [Windows build](#43-create-and-build-the-windows-project) or [Linux build](#44-create-and-build-the-linux-project).

The chatbot loads **both** the text and vision models at startup, even for a text-only question. If you already have the two PC files listed below, reuse them and skip the export. Rebuilding the C++ program does not require regenerating the models.

Use **`--target sim_pc`** on Windows and Linux. The [generator](../SW/apps/llm/models/generate_zuf.py) keeps the matrix weights and scales in row-major order for the reference kernels. Section 3.5 generates packed weights for the FPGA. Renaming those files will not convert them.

For SmolVLM2-256M, a practical starting point is **8 GB of RAM and 4 GB of free disk space**. The first export downloads about 1 GB of model data and produces about 227 MB of ZUF files. You can run offline after the export.

Run **one** of the following blocks from the repository root. The commands create an isolated Python environment and use its interpreter directly, so no activation step is needed. The first export downloads the pinned `HuggingFaceTB/SmolVLM2-256M-Video-Instruct` checkpoint from Hugging Face.

If you already downloaded the checkpoint, append `--checkpoint "PATH_TO_CHECKPOINT"` to the `generate_zuf.py` command. Supply the directory containing the model weights and JSON files. See the [model generator instructions](../SW/apps/llm/models/README.md) for the required filenames.

#### 4.2.1 Windows PowerShell

Install [64-bit Python 3.12](https://www.python.org/downloads/windows/) with the Python launcher and pip. Check that `py -3.12 --version` works in PowerShell.

```powershell
Push-Location SW\apps\llm\models
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
Pop-Location
```

#### 4.2.2 Linux Shell

On Ubuntu 24.04, install the Python tools with `sudo apt install python3 python3-venv python3-pip`. Check that `python3 --version` reports Python 3.11 or later.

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

From the repository root, open **Developer PowerShell for VS 2022** on Windows. Use [Section 4.4](#44-create-and-build-the-linux-project) if the shell is inside a Linux VM.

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

Click the window and follow [Section 4.6](#46-run-the-simulator-demos). Close it with **Esc** before rebuilding. After a source edit, run `cmake --build --preset windows` again. To recompile everything, append `--clean-first`. The ZUF files stay in place.

**Visual Studio 2022.** Open `build\windows\ztachip_sim_pc.sln`, select **RelWithDebInfo** and **x64**, then set **sim_pc** as the startup project if necessary. Press **Ctrl+Shift+B** to build and **F5** to run.

For unoptimized single-stepping, select **Debug** in Visual Studio or run the following commands from `SW\sim_pc`.

```powershell
cmake --build build\windows --config Debug
.\build\windows\Debug\sim_pc.exe
```

### 4.4 Create and Build the Linux Project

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

Click the window and follow [Section 4.6](#46-run-the-simulator-demos). Close it with **Esc** before rebuilding. After a source edit, run `cmake --build --preset linux` again. To recompile everything, append `--clean-first`. See [Troubleshooting](#49-troubleshooting-pc-simulation) if GCC reports an undeclared `memset`.

The preset builds **RelWithDebInfo**, which enables optimization and debug symbols. For easier single-stepping, create a separate Debug build from `SW/sim_pc`.

```bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug -j 4
./build/debug/sim_pc
```

### 4.5 Build and Debug with VS Code

[Visual Studio Code](https://code.visualstudio.com/download) is optional. Install the compiler and CMake for your operating system as described in [Section 4.1](#41-pc-requirements-and-setup).

- Choose **File > Open Folder** and open `SW/sim_pc`. This folder contains the CMake presets, build tasks and launch profiles.
- Install the Microsoft **C/C++** and **CMake Tools** extensions recommended by the workspace. Linux debugging also requires GDB.
- Press **Ctrl+Shift+B** to configure and build with the host preset.
- Open **Run and Debug**. Select the **Windows MSVC** or **Linux GDB** profile for your host.
- Press **F5**. Set a breakpoint in `CameraGetCapture()` in [sim_pc.c](../SW/sim_pc/base/sim_pc.c) to inspect the input pixels. To follow the application, break at `ztachip_demo()` in [vision_ai.cpp](../SW/src/vision_ai.cpp).

### 4.6 Run the Simulator Demos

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

#### 4.6.1 Use Another Image or Model Directory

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

#### 4.6.2 Ask the Chatbot About a Picture

After [generating both PC models](#42-generate-the-pc-zuf-files), restart the simulator. When the **Chatbot** cursor appears, type `$IMAGE` in the display window and press **Enter**. The color node crops and pads the input to 512 × 512 and converts it to signed pixels for the vision encoder.

Wait for `Ask something about the image`. Type `How many cats are there?` and press **Enter**. The screen below shows a response from the Linux simulator.

![Chatbot showing the two cats, the question How many cats are there and the answer 2](images/sim_pc_chatbot.png)

You can ask more questions about the same capture. After switching pictures with **F2**, enter `$IMAGE` again to process the new frame. **F1** leaves the chatbot. Cycle back to start a fresh session.

### 4.7 Develop an Application on the PC

Start with a working CPU implementation of **every kernel** in your graph. This lets you debug image layout, numerical results and the application itself before writing accelerator code. Keep each reference function as the expected result for later tests.

#### 4.7.1 Follow a Frame Through the Graph

The simulator's [main.cpp](../SW/sim_pc/main.cpp) initializes the PC devices and graphics, then calls `ztachip_demo()`. The board and the PC share [vision_ai.cpp](../SW/src/vision_ai.cpp). Look for `TestCaseEdgeDetection` inside `vision()` to see a complete example.

| Stage | What happens to one frame |
| --- | --- |
| Camera | `tensorInput.Alias()` points to the current interleaved RGB camera buffer. |
| `nodeInput` | The color node separates the red, green and blue planes. |
| `nodeConvert2Mono` | The three planes become a single unsigned 8-bit grayscale image. |
| `nodeCanny` | The kernel reads the grayscale image and produces an edge map. Edge pixels are 255 and all other pixels are 0. |
| `nodeOutput` | The output node writes the display format into the buffer returned by `DisplayGetBuffer()`. |

The graph adds nodes in that order and calls `Verify()` once. For each ready frame, the application points the input and output tensors at the current device buffers, calls `Prepare()` and `RunUntilCompletion()`, then calls `DisplayUpdateBuffer()`. The camera and display own their buffers. The tensors borrow them.

**Try one change.** In the `TestCaseEdgeDetection` branch, change `nodeCanny.SetThreshold(81,100);` to `nodeCanny.SetThreshold(160,220);`. Leave the second occurrence in the four-panel demo unchanged. Rebuild, restart and select **EdgeDetect** with **F1**. Both captures below use the same `camera.bmp`.

| Original thresholds, 81 and 100 | Higher thresholds, 160 and 220 |
| --- | --- |
| ![Canny edges showing fine fur and texture on the sofa](images/sim_pc_canny.png) | ![Canny edges after raising both thresholds, with less fine texture](images/sim_pc_canny_high.png) |

The higher thresholds suppress much of the fine texture on the sofa. The outlines of the cats and remote controls remain visible. Restore the original thresholds before comparing with the original demo.

**Build your own standalone application.** If you only need existing nodes, you can build a new graph without writing any kernels. Keep the device setup in the two platform entry points and put the graph and frame loop in one shared source file.

- Create `SW/src/my_app.cpp` and define `void ztachip_demo()` there. Use the edge detection example above as a starting point. Keep processing frames inside this function. The PC program exits when it returns.
- In [SW/sim_pc/CMakeLists.txt](../SW/sim_pc/CMakeLists.txt), replace `"${SW}/src/vision_ai.cpp"` with `"${SW}/src/my_app.cpp"` in `add_executable(sim_pc ...)`. Compile only one file defining `ztachip_demo()`. Configure, build and run with the same preset as before.
- When you move to the board, replace `src/vision_ai.cpp` with `src/my_app.cpp` in the `SRCS` list in [SW/makefile](../SW/makefile). Both platforms now call your application without changes to either `main.cpp`.

#### 4.7.2 Add a Graph Node and Reference Kernel

Use [GraphNodeCanny](../SW/apps/canny/canny.cpp) as a template. For a new operation called `filter`, place its files under `SW/apps/filter`.

| File | What to implement |
| --- | --- |
| `filter.h` and `filter.cpp` | Declare a `GraphNode`. In `Create()`, record the tensors and parameters. In `Verify()`, check the input and allocate the output and working buffers. In `Execute()`, call `kernel_filter_exe`. |
| `reference/filter_ref.h` and `reference/filter_ref.c` | Declare and implement `kernel_ref_filter_exe` as a synchronous CPU function. Document the types, shapes, strides, channel order, border rules, rounding and saturation. |
| `kernels/filter.h` | Give the graph one kernel name. Under `ZTA_SIM`, include the reference header and map that name to the CPU function. Keep the accelerator declaration in the other branch. |

The [Canny kernel header](../SW/apps/canny/kernels/canny.h) uses this pattern. The accelerator declaration is abbreviated here.

```c
#ifdef ZTA_SIM
#include "../reference/canny_ref.h"
#define kernel_canny_exe kernel_ref_canny_exe
#else
/* Declare kernel_canny_exe with the argument list from canny.m. */
#endif
```

The [reference header](../SW/apps/canny/reference/canny_ref.h) keeps the same argument order. Use `uintptr_t` for buffer addresses in the graph call and the CPU function so a 64-bit PC pointer stays intact. Keep the job ID, sizes and thresholds in their declared types. The reference returns with all outputs ready.

The [PC build](../SW/sim_pc/base/CMakeLists.txt) defines `ZTA_SIM=1` on both operating systems. Add `filter` to the existing `foreach(node ...)` list in [SW/sim_pc/CMakeLists.txt](../SW/sim_pc/CMakeLists.txt) if you followed the filenames above. This compiles both `filter.cpp` and `reference/filter_ref.c`. Connect the new node to its input and output tensors, add it to the graph before its consumer, and verify the graph again.

#### 4.7.3 Save a Repeatable Test

Run the full application on the PC. Set breakpoints in `GraphNodeCanny::Execute()` and `kernel_ref_canny_exe()` to see how a graph call reaches the CPU code. For a new kernel, save a fixed input, the parameters and the expected output. Include zero input, border pixels and a size that leaves a partial tile.

For example, [test_canny()](../SW/src/test.cpp) uses [canny_200_in.bin](../SW/fs/canny_200_in.bin) and [canny_200_out.bin](../SW/fs/canny_200_out.bin). Each holds 40,000 bytes for a 200 × 200 grayscale image. This test uses the node defaults **81 and 163**, whereas the interactive demo uses **81 and 100**. Use the same thresholds on both sides of a comparison.

On the PC, the graph and the reference call resolve to the same CPU function. A stored result or an independently calculated example can detect an error that comparing those two calls would miss.

### 4.8 Accelerate One Kernel at a Time

Keep the PC build working as you develop the FPGA version. Choose one expensive operation, preserve its inputs and outputs, implement its parallel version, then validate it on the target before moving to the next operation. The translation from C to accelerator code is manual.

#### 4.8.1 Map the Reference Algorithm to the Accelerator

For Canny, [canny_ref.c](../SW/apps/canny/reference/canny_ref.c) defines the expected result. [canny.m](../SW/apps/canny/kernels/canny.m) schedules the work and transfers data. [canny.p](../SW/apps/canny/kernels/canny.p) performs the parallel pixel operations.

| CPU reference stage | PCORE operation | Result to compare |
| --- | --- | --- |
| `canny_phase_0` | `canny::calc_gradient` | Gradient magnitude and direction |
| `canny_phase_1` | `canny1::calc_maxima` | Local maxima after suppressing weaker neighbors |
| `canny_phase_2` | `canny2::threshold_hysteris` | Final 8-bit edge map |

In the `.p` file, implement the per-pixel arithmetic with the same integer widths and rounding as the reference. In the `.m` file, divide the image into tiles, load the neighboring pixels required by each tile, launch the PCORE operations and store the valid output region. For example, the Canny gradient uses a 3 × 3 neighborhood. A tile boundary inside the image needs real neighboring pixels. Only the outer image boundary uses zero padding.

The accelerator entry point `kernel_canny_exe` initializes the PCORE program, schedules the three stages and calls `ztaJobDone(req_id)`. The board build leaves `ZTA_SIM` undefined, so the same graph call reaches this entry point. Defining `ZTA_SIM=0` still selects the CPU branch because the headers use `#ifdef`.

#### 4.8.2 Build and Check the Target Version

This step requires the [target software tools](#1-software-build-procedure). For the example `filter`, register `apps/filter/kernels/filter.m` in [SW/makefile.kernels](../SW/makefile.kernels). Add `apps/filter/filter.cpp`, `apps/filter/kernels/filter.m.c` and `apps/filter/reference/filter_ref.c` to [SW/makefile](../SW/makefile). Keep the reference in the test build for comparison.

From the repository root on Linux, build the compiler and the file system, generate the kernels and build the unit-test image.

```bash
export PATH=/opt/riscv/bin:$PATH
cd SW
make -C compiler clean all
(cd fs && python3 bin2c.py)
make -f makefile.kernels clean all
make clean
make UNIT_TEST=yes
```

The kernel compiler generates `.m.c` and `.p.img` from each `.m` and `.p` pair. Edit the source pair and regenerate these files. Once the compiler is built, you can regenerate just Canny from `SW` with `make -f makefile.kernels apps/canny/kernels/canny.m.c`.

Load `SW/build/ztachip.elf` using the [bare-metal procedure](#361-bare-metal-mode). With `UNIT_TEST=yes`, [main.cpp](../SW/src/main.cpp) enters the test suite. Follow `test_canny()` in [test.cpp](../SW/src/test.cpp) when adding your own test to `test()`.

- Give the graph and the reference identical input and parameters. Use separate output buffers.
- Follow the test's `FLUSH_DATA_CACHE()` calls before and after the accelerator run. Wait for `RunUntilCompletion()` before reading the result.
- Compare the accelerator output with the stored result and the CPU reference. For Canny, all 40,000 output bytes must match. If they differ, check magnitude, direction and maxima in stage order to locate the first mismatch.
- Once the results agree, measure the kernel on the target, then select the next kernel. Keep the test so later optimizations can be checked against it.

After testing, run `make clean` followed by `make UNIT_TEST=no` in `SW` to rebuild the normal application. Run the [board demos](#3-running-the-demos) with the same inputs. For the chatbot, generate the FPGA model files using [Section 3.5](#35-demo-preparation). The accelerated LLM kernels use packed weights.

For more detail, see the [vision application guide](visionai_programmer_guide.md) and the [ztachip programming guide](ztachip_programmer_guide.md).

### 4.9 Troubleshooting PC Simulation

<a id="47-troubleshooting-pc-simulation"></a>

| Symptom | What to check |
| --- | --- |
| CMake treats `windows` as a source directory or cannot find a preset | Run `cmake --version` and check for 3.21 or later. Change to `SW/sim_pc`, then run `cmake --list-presets`. Use `cmake --preset windows` in Windows PowerShell and `cmake --preset linux` in a Linux shell. |
| CMake cannot find a compiler | On Windows, check the Visual Studio 2022 C++ workload and reopen Developer PowerShell. On Ubuntu, install `build-essential` and check `g++ --version`. |
| GCC reports an undeclared `memset` in `equalize_ref.c` | The file needs `<string.h>`. For a checkout missing that include, configure from `SW/sim_pc` with `cmake --preset linux -DCMAKE_C_FLAGS="-include string.h"`, then run `cmake --build --preset linux`. |
| The generator reports `Output already exists` | Reuse the verified files or choose a fresh `--out-dir` and pass that directory to the executable. The generator protects existing output files, including the report. |
| The chatbot is skipped | This is expected without the optional models. For the chatbot, check both `*_SIM_PC.ZUF` files under `SW/apps/llm/models/generated_pc`. The initial messages show the board's requested filenames. The simulator maps them to the PC files. |
| Cannot load camera bitmap | Check that `SW/sim_pc` contains both `camera.bmp` and `camera2.bmp`. A custom BMP path is relative to the directory where you launch the executable. |
| F2 does nothing | Start without a BMP argument, click the simulator window and press F2 once. The difference is easiest to see in the motion view. |
| Missing board asset or font | Keep `detect.tflite`, `labelmap.txt` and `alphabet2.bmp` in `SW/fs`. After moving the checkout, configure and build again in a new build directory. |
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
