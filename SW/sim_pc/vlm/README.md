# ZTACHIP VLM console for Windows and Linux

This example follows `SW/src/vision_ai.cpp::chatbot()`. It runs the shared vision encoder and language model on the CPU. Type a question for text-only inference, or enter `$IMAGE` to process `SW/fs/photo.bmp` before asking about the photo.

## Build and run

Use CMake 3.21 or later. Run the commands below from `SW/sim_pc/vlm`. Each preset uses a separate build directory, so Windows and Linux can share one checkout. Run `cmake --list-presets` to see the preset available on the current host.

If you already have `TEXT_SIM_PC.ZUF` and `VISION_SIM_PC.ZUF` from this example, keep them. Reconfiguring or rebuilding the program does not require another model export.

### Windows x64

Install Visual Studio 2022 with **Desktop development with C++**, the Windows SDK and CMake. In **Developer PowerShell for VS 2022**, run the following commands.

```powershell
cmake --preset windows
cmake --build --preset windows
.\build\windows\RelWithDebInfo\vlm.exe
```

For Visual Studio, open `build\windows\ztachip_vlm.sln` and select **RelWithDebInfo** and **x64**. CMake selects `vlm` as the startup project and uses this source folder as the debugger working directory. Press **F5** to run. For unoptimized stepping, select **Debug** or run `cmake --build build/windows --config Debug`.

### Linux

Install GCC with C++17 support, Make and CMake. In a Linux shell, including an Ubuntu VM, run the following commands.

```sh
cmake --preset linux
cmake --build --preset linux
./build/linux/vlm
```

For unoptimized stepping, run `cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug` and `cmake --build build/debug -j 4`. The executable is `build/debug/vlm`.

### VS Code

Open **SW/sim_pc/vlm** as the workspace folder and install the recommended Microsoft C/C++ and CMake Tools extensions. Press **Ctrl+Shift+B** to build. Choose **VLM (Windows MSVC)** or **VLM (Linux GDB)** in Run and Debug and press **F5**. The Linux profile requires GDB. Both profiles use the integrated terminal and the optimized build with debug information.

## Generate the two PC models on first use

The executable loads both ZUF files at startup. To generate them, change to `SW/apps/llm/models` in a separate terminal. Use 64-bit Python 3.12 and an unused output directory.

**Windows PowerShell**

```powershell
py -3.12 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
.\.venv\Scripts\python.exe generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
```

**Linux**

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python generate_zuf.py --target sim_pc --out-dir generated_pc --verify-known
```

The [generator](../../apps/llm/models/README.md) downloads the pinned SmolVLM2-256M checkpoint or accepts a local directory via `--checkpoint PATH`. Keep the default INT8 token embeddings and disabled FP16 subnormals. The generator writes both models and a verification report to `generated_pc/`.

Use `--target sim_pc` for both operating systems. The PC kernels read row-major values and scales directly from the model buffers. The FPGA export uses a different layout. Renaming an FPGA file leaves the data packed and causes the loader to reject it.

## Check the chatbot

The command syntax is `vlm [model-directory [photo.bmp]]`. The defaults are `../../apps/llm/models/generated_pc` and `../../fs/photo.bmp`, relative to the working directory. In VS Code, alternate paths go in the selected launch configuration's `args` array.

Enter each line at the next prompt. The sample photo shows two cats. The second question reuses the image. After `$CLEAR`, the last question exercises text-only inference.

```text
$IMAGE
What do you see?
How many cats are there?
$CLEAR
What is 2+2?
$QUIT
```

The console streams up to 40 tokens per answer using greedy selection. Ctrl+C during inference requests cancellation at the next graph poll. A CPU kernel can take longer than the poll budget. Exit while idle with `$QUIT` or EOF.

## Where platform selection happens

Linking the [zta_sim_pc CMake target](../base/CMakeLists.txt) propagates `ZTA_SIM=1` to its consumers. The flag selects PC behavior on both operating systems. Leave it undefined for board builds. The application and shared graph nodes use the same calls on each platform.

| Responsibility | PC implementation | Board implementation |
|---|---|---|
| Clock and cache API | [soc.h](../../src/soc.h) selects [sim_pc.h](../base/sim_pc.h) and a monotonic clock | SoC counters and cache instructions |
| Memory, jobs and model input | [sim_pc.cpp](../base/sim_pc.cpp) uses native pointers, synchronous completion and local binary files | Shared memory, hardware queues and TFTP |
| LLM kernel selection | [llm_m.h](../../apps/llm/kernels/llm_m.h) selects [llm_sim.h](../kernels/llm_sim.h) and layout 0 | Accelerator entry points and layout 1 |
| Kernel arithmetic | [llm_ref.c](../../apps/llm/reference/llm_ref.c) implements the CPU functions declared in [llm_ref.h](../../apps/llm/reference/llm_ref.h) | MCORE and PCORE kernels |
| Image source | [photo.cpp](photo.cpp) fills the encoder input from a BMP | The board application prepares a camera frame |

The runtime builds independently of the LLM sources. It supplies the existing functions declared in `base/ztalib.h` and `base/net.h`. For example, `ZUF::Open` calls `NetTftpDownload` twice. The first call reads the header and the second reads the complete file from byte zero. The ZUF reader owns the aligned file buffer. Model tensors borrow it until the model closes.

Keep new CPU math in the corresponding reference module. Put kernel aliases in the appropriate header under `SW/sim_pc/kernels` and include that header only from the matching kernel API. Keep application input formats and console commands in the application directory. A PC application can reuse the base library without linking the VLM.

## Image and conversation lifetime

1. [main.cpp](main.cpp) creates two graphs. The vision graph contains only `GraphNodeVisionEncoder`. The text graph contains only `GraphNodeLLM`.
2. On `$IMAGE`, the application reads an uncompressed 640×480, 24-bit BMP one row at a time. Both BMP row orientations are supported. It keeps columns 64 through 575 and pads 16 black rows above and below. Each signed RGB plane uses `max(-127, pixel - 128)`. An invalid image leaves the previous conversation intact.
3. After a valid read, the decoder releases its workspace. The encoder consumes the application-owned INT8 tensor `[3,512,512]` and produces 64 FP32 embeddings of width 576. The output tensor remains alive when the encoder releases its workspace.
4. The application queues the system prompt and image embeddings. The decoder processes these with the first question. After each answer, `Clear()` rewinds the decoder to the saved prefix. `$CLEAR` calls `Reset()` and queues only the system prompt. Both models keep their weights loaded.

## Generated files

Git ignores local CMake and Visual Studio outputs, private presets, the model generator's `.venv/`, Python cache and `generated_pc/`. The checked-in CMake presets and VS Code profiles remain visible. To rebuild from scratch, remove only the desired `build/windows` or `build/linux` directory and configure that preset again. Existing models and the sample photo remain available.
