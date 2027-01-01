[&#8592; Home](index.md)

<div class="cover">
<div class="cover-copy">
<div class="cover-lead">

# Get started with ZTACHIP

<a id="run-ztachip-on-the-arty-a7-100t"></a>
<a id="getting-started-with-ztachip-on-an-fpga"></a>
<a id="getting-started-with-ztachip-on-an-fpga-or-pc"></a>
<a id="getting-started-running-a-visionai-demo-on-artix-7-fpga"></a>
<a id="getting-started-with-ztachip-on-the-arty-a7-100t"></a>

## Physical AI at the edge

Learn to build devices that sense and respond to their surroundings using AI on low-cost, low-power hardware.

</div>
<div class="cover-concepts">

**From transistors to Python**

You can customize every layer of the ZTACHIP AI stack, including the processor, compiler, kernels and application.

**Build with AI agents**

You define the task and review the results. AI agents can write and test kernels autonomously, then refine the application with your feedback.

</div>
</div>
<div class="photo">
<img src="images/arty/physical-ai.png" width="1254" height="1254" alt="An inventor imagines a self-driving car, a drone and a humanoid robot. Three AI agents write software and work on a chip.">
</div>
</div>

<div class="stack-fig">
<div><h2 class="stack-title"><strong>ZTACHIP</strong> gives you control over every layer</h2></div>
<div class="photo">
<img src="images/arty/ztachip-stack.webp" width="1961" height="802" alt="Customize the hardware for an FPGA or ASIC. Compile accelerated kernels with the ZTACHIP compiler, connect them in a C/C++ graph and run it from MicroPython. Use an AI harness to build a physical AI brain.">
<span class="zoom-cue">Tap the diagram to enlarge it.</span>
</div>
</div>

<div class="chip-options">
<div><strong>FPGA</strong> You can reprogram the chip as your design evolves. This makes it a good fit for prototypes and small production runs.</div>
<div><strong>ASIC</strong> Once the design is stable, you can have it fabricated as a custom chip. At high volumes, this can lower the cost per device.</div>
</div>

<div class="alternatives">
<a href="#1-install-or-update-ztachip">Let’s get started</a>
</div>

## 1. Install or update ZTACHIP

<a id="before-you-start"></a>
<a id="1-what-you-need"></a>
<a id="what-you-need"></a>
<a id="setup"></a>
<a id="1-install-the-tools"></a>
<a id="2-install-the-tools"></a>
<a id="install-the-tools"></a>
<a id="1-install-the-software"></a>
<a id="1-software-build-procedure"></a>
<a id="33-download-and-build-openocd"></a>

<div class="method">

**Which type of installation do you need?**

[First install](#first-install) sets up ZTACHIP on a new computer or VM. Choose this if you have the source but haven’t installed the toolchain.

[Update](#upgrade-only) keeps your existing toolchain and refreshes the model converters and VS Code extensions.

Both options start with a fresh copy from GitHub. Save your work outside `~/ztachip` before you begin.

<div class="alternatives">
<a href="#first-install">First install</a>
<a href="#upgrade-only">Update</a>
</div>
</div>

<div class="method">

<a id="1-install-visual-studio-code-first"></a>

##### First install

Use x86-64 Ubuntu Desktop with Git, [VS Code](https://code.visualstudio.com/download) and internet access. Open Ubuntu Terminal as your regular user and run `cd ~` to start in your home directory.

<div class="note">

**Back up your work first.** The `rm` command deletes `~/ztachip` without confirmation. Push your commits and save local edits and generated models elsewhere. The installer also replaces `/opt/ztachip`.

</div>

```bash
rm -r -f ztachip &&
git clone https://github.com/ztachip/ztachip.git &&
cd ztachip &&
sudo ./install-toolchain.sh
```

The installer sets up the toolchain, model converters and VS Code extensions. [Change installation type](#1-install-or-update-ztachip).

<div class="alternatives">
<a href="#2-hardware-setup-for-the-demo">Set up FPGA</a>
<a href="#4-open-the-ztachip-panel">PC Sim or ready board</a>
</div>
</div>

<div class="method">

<a id="upgrade-only"></a>

##### Update

Close the project in VS Code. Open Ubuntu Terminal as your regular user and run `cd ~` to start in your home directory. The update keeps `/opt/ztachip`.

<div class="note">

**Back up your work first.** The `rm` command deletes `~/ztachip` without confirmation. Push your commits and save local edits and generated models elsewhere.

</div>

```bash
rm -r -f ztachip &&
git clone https://github.com/ztachip/ztachip.git &&
cd ztachip &&
./install-toolchain.sh --update
```

Open the new checkout in VS Code. Rebuild the FPGA image only if the design for your board changed. [Change installation type](#1-install-or-update-ztachip).

<div class="alternatives">
<a href="#4-open-the-ztachip-panel">Open ZTACHIP</a>
<a href="#3-build-and-program-the-fpga">Rebuild FPGA</a>
</div>
</div>

## 2. Hardware setup for the demo

<a id="4-connect-and-program-the-arty"></a>
<a id="4-connect-the-board"></a>
<a id="connect-the-board"></a>
<a id="2-connect-and-program-the-arty"></a>
<a id="31-preparing-the-hardware"></a>

<a id="2-install-ztachip-and-enable-usb-access"></a>

If Ubuntu cannot access the board over USB, follow the [USB access instructions](../tools/toolchain/README.md#connect-the-default-board).

**Gather the parts.** Check that the camera’s pin order matches the wiring photo before you buy it.

| Part | What you need |
| --- | --- |
| FPGA board | [Digilent Arty A7-100T](https://digilent.com/shop/arty-a7-100t-artix-7-fpga-development-board/) and a Micro-USB data cable |
| Camera | [OV7670 camera module](https://www.aliexpress.com/item/1005009373256992.html) with an 18-pin connector and 18 jumper wires |
| Display | [Pmod VGA](https://digilent.com/shop/pmod-vga-video-graphics-array/), a VGA cable and a monitor |

<div class="pair">
<div>

**Disconnect power before wiring.** Use the Pmod labels printed on the Arty.

**1. Connect the display.** Plug the Pmod VGA across **JA and JB**. Connect the monitor and select its VGA input.

**2. Connect the camera.** Wire the OV7670 to **JC and JD**. Match each number in the photo below and check the power pins before switching on.

**3. Attach USB.** Connect **PROG/UART** (J10) to your computer with the data cable.

</div>
<div class="photo">
<img src="images/arty/board.jpg" width="266" alt="Camera wired to the upper headers, VGA attached to the lower headers and USB plugged in below the Arty.">
</div>
</div>

<div class="photo">
<img src="images/arty/wiring.png" width="856" alt="Matching points for all 18 wires on the Arty camera headers and the back of the OV7670 module.">
<span>Connect each yellow number on the Arty (left) to the same number on the back of the camera (right).</span>
</div>

<a id="is-the-ztachip-design-already-on-the-fpga"></a>

Skip the FPGA build only if this board already boots the matching ZTACHIP design. The factory image can also light the **DONE** LED.

<div class="alternatives">
<a href="#3-build-and-program-the-fpga">Build FPGA</a>
<a href="#4-open-the-ztachip-panel">Skip FPGA build</a>
</div>

## 3. Build and program the FPGA

<a id="41-build-and-program-the-fpga"></a>
<a id="2-fpga-build-procedure"></a>
<a id="23-build-and-flash-the-fpga-image"></a>

[FPGA programming procedure](Vivado.md)

## 4. Open the ZTACHIP panel

<a id="3-open-the-ztachip-panel"></a>
<a id="3-install-the-ztachip-extension-and-open-the-project"></a>

The ZTACHIP extension adds a project panel to the left side of VS Code. Use it to build, run and debug applications.

<div class="photo instruction">
<img src="images/arty/vscode-project.png" width="960" data-focus="14 28" alt="Full VS Code window with the ZTACHIP Project panel on the left and the source editor on the right.">
</div>

**1. Open the project folder** from Ubuntu Terminal as your regular user. If VS Code asks about workspace trust, review the folder and confirm you trust it before proceeding.

```bash
code ~/ztachip
```

<div class="action">
<div><strong>2. Click the Z chip.</strong> In the Activity Bar at the far left, click the icon outlined in yellow below. The <strong>ZTACHIP</strong> panel opens.</div>
<img src="images/arty/open-panel.png" data-focus="20 79" width="151" alt="The ZTACHIP chip icon outlined in yellow below the four-square Extensions icon in the Activity Bar.">
</div>

<div class="action">
<div>If the icon is hidden, press <code>Ctrl+Shift+P</code> and run <strong>ZTACHIP: Open Project Panel</strong>.</div>
<img src="images/arty/palette.png" width="410" data-focus="26 44" alt="The ZTACHIP: Open Project Panel command selected in the Command Palette.">
</div>

## 5. Tutorials

<a id="3-running-the-demos"></a>
<a id="prepare-the-models"></a>
<a id="model-tab"></a>
<a id="531-get-the-zuf-files"></a>
<a id="71-get-the-zuf-files"></a>
<a id="71-download-the-zuf-files"></a>
<a id="download-the-zuf-files"></a>
<a id="4-set-up-vlm-and-llm-files-with-tftp"></a>
<a id="35-demo-preparation"></a>
<a id="build-zuf-files-from-hugging-face"></a>
<a id="532-start-the-tftp-server"></a>
<a id="72-start-the-tftp-server"></a>
<a id="start-the-tftp-server"></a>

**1. For FPGA demos, set up a TFTP server at `10.10.10.10`.**

TFTP (Trivial File Transfer Protocol) lets the board download model files from your computer. Install [tftpd-hpa on Linux (Ubuntu)](https://developer.toradex.com/software/development-resources/how-to-setup-networking-for-embedded-linux-application-development/#tftp-server) or [Tftpd64 on Windows](https://pjo2.github.io/tftpd64/). PC Sim reads model files locally, so it doesn’t need a server.

<div class="action">
<div><strong>2. Generate all models.</strong> In VS Code, open <strong>ZTA Control → Model</strong> and select <strong>All models</strong>. For FPGA, check <strong>Copy to TFTP</strong> and choose the folder your TFTP server shares. Click <strong>Generate</strong> and wait for the success message in <strong>Terminal</strong>.</div>
<img src="images/arty/model.png" width="320" data-focus="45 80" alt="ZTA Control on the Model tab with All models selected, Copy to TFTP checked, a server folder and the Generate button.">
</div>

To run just one camera model in C++ or MicroPython, choose its entry in **ZTA Control → Model**.

| Camera task | Select in VS Code | Generated file |
| --- | --- | --- |
| [Image classification](visionai_programmer_guide.md#3102-build-the-camera-graph) with MobileNetV3-Small | **mobilenetv3** | `MOBILENETV3.ZUF` |
| [Object detection](visionai_programmer_guide.md#3112-run-the-detector) with YOLOv10n | **yolov10** | `YOLOV10.ZUF` |

PC Sim reads the local files. The FPGA requests each file over TFTP when the application opens the model. See the [camera and model walkthrough](../SW/models/mobilenetv3/README.md).

<a id="port-a-model-with-ai"></a>

<div class="check">

**Don’t see your model in ZTA Control → Model?**

An AI coding agent can port your model to ZTACHIP and write efficient, hardware-accelerated kernels. Give it your model, a few sample inputs and the expected outputs. Try this prompt.

*“Review all available ZTACHIP documentation and the full codebase. Port my model to ZTACHIP. In PC Sim, check the predictions against the expected outputs. Use Verilator to identify and optimize the slowest kernels. Show me how each change affects accuracy and latency.”*

[Section 6 — From idea to product](GettingStarted.md#6-from-idea-to-product) shows how you and an AI agent can work together, from defining your goals to testing on the FPGA.

</div>

### 5.1 Bare metal camera demo

<a id="tutorial-1-bare-metal-camera-demo"></a>

<a id="5-run-bare-metal"></a>

<a id="run-bare-metal"></a>

<a id="first-example"></a>

<a id="36-upload-the-software-image-with-gdb"></a>
<a id="361-bare-metal-mode"></a>
<a id="37-start-the-image-transfer"></a>

<a id="check-the-connection"></a>
<a id="3-check-the-connection"></a>
<a id="32-open-the-serial-port"></a>
<a id="34-launch-openocd"></a>

**Why does the demo need TFTP?** VS Code loads the application over USB. The board uses TFTP (Trivial File Transfer Protocol) to download model files over Ethernet from `10.10.10.10`. For example, when you switch to **Multitask**, the board requests `YOLOV10.ZUF` for object detection. Keep the server running while you try the demos.

**TFTP server guides** · [Linux (Ubuntu)](https://developer.toradex.com/software/development-resources/how-to-setup-networking-for-embedded-linux-application-development/#tftp-server) · [Windows download](https://pjo2.github.io/tftpd64/) · [Windows setup](https://github.com/PJO2/tftpd64/wiki/Tftpd64-Setup)

**Before launching**, power the Arty and connect USB and Ethernet. Close any open Vivado hardware target and serial terminal using the board. In VirtualBox, attach **Devices → USB → Digilent USB Device** to Ubuntu.

<div class="action">
<div><strong>1. Choose Bare metal</strong> Set <strong>Program</strong> to <strong>Bare metal</strong> and <strong>Target</strong> to <strong>FPGA</strong>. Leave the <strong>JTAG</strong> settings at their defaults. The extension starts OpenOCD at launch. With one recognized Digilent board, it also selects the serial port automatically.</div>
<img src="images/arty/config.png" width="320" data-focus="62 55" alt="Under Project, choose Bare metal in Program and FPGA in Target.">
</div>

<div class="action">
<div><strong>2. Start the demo</strong> Under <strong>Execution</strong>, click the solid green triangle for <strong>Run Without Debugging</strong> or press <code>Ctrl+F5</code>. VS Code builds and loads the application over USB. Look for <strong>ZTACHIP BUILD COMPLETE - SUCCESS</strong> in <strong>Terminal</strong>. Wait for <strong>Loading</strong> to change to <strong>Running</strong> beside <strong>Execution</strong>.</div>
<img src="images/arty/run.png" width="320" data-focus="38 37" alt="In Execution, Run Without Debugging is the second button, with a solid green triangle.">
</div>

<div class="check">

**Check the VGA monitor.** When **VLM Chatbot** opens, press and release any user button (`BTN0` to `BTN3`) to switch to **Multitask**. Wave a hand in front of the camera to check the lower-right motion view.

</div>

<div class="result">
<div class="photo">
<img src="images/arty/monitor.jpg" width="319" alt="Four camera tiles on the VGA monitor during the bare-metal demo.">
<span>Four views on the Arty’s VGA output.</span>
</div>
<div>

**Top left** — YOLOv10n draws boxes and labels. The full-screen detector also shows the last detection time in milliseconds.

**Top right** — Edge detection. Outlines appear in white.

**Bottom left** — Harris corners. Look for marks on sharp corners.

**Bottom right** — Optical flow. A still scene can look black.

</div>
</div>

<div class="action">
<div><strong>3. Try the individual views</strong> Press and release any user button to cycle through object detection, image classification, edges, corners, optical flow and VLM Chatbot. The classifier shows five ImageNet predictions when <code>MOBILENETV3.ZUF</code> is available. Each visit to the chatbot tries to load its models again. If loading succeeds, press once more to return to Multitask.</div>
<img src="images/arty/buttons.png" width="96" alt="Arty user buttons">
</div>

<div class="action">
<div><strong>4. Click Stop Running</strong> End the VS Code session before switching programs. The board can continue running until you load the next application.</div>
<img src="images/arty/stop.png" width="320" data-focus="33 77" alt="While the status is Running, Stop Running is the red square button directly above Restart Program.">
</div>

##### Build and inspect the C++ source

<div class="action">
<div><strong>Build without running</strong> Click <strong>Build</strong> in <strong>Project</strong>. Look for <strong>SUCCESS</strong> in <strong>Terminal</strong>. If it reports <strong>FAILED</strong>, start with the first error in that window.</div>
<img src="images/arty/build.png" width="320" data-focus="26 86" alt="Build is the hammer button to the left of Rebuild, below Target.">
</div>

The application starts in [SW/src/main.cpp](../SW/src/main.cpp). See [SW/src/vision_ai.cpp](../SW/src/vision_ai.cpp) for the code that generates each camera view.

<div class="photo instruction">
<img src="images/arty/bare-metal.png" width="860" data-focus="10 28" alt="The Build button in the Project tab and the open SW/src/main.cpp editor tab in VS Code.">
</div>

### 5.2 MicroPython camera demo

<a id="tutorial-2-micropython-camera-demo"></a>

<a id="6-run-micropython"></a>

<a id="run-micropython"></a>

<a id="15-micropython-integration-recommended"></a>
<a id="362-micropython-mode-recommended"></a>

Start MicroPython on the Arty, then send [advanced_example.py](../micropython/examples/advanced_example.py) to run the four-view camera demo.

For a single task, use [image_classification.py](../micropython/examples/image_classification.py) for MobileNetV3-Small or [object_detect.py](../micropython/examples/object_detect.py) for YOLOv10n in step 4. Both scripts use the same [VS Code model settings](#model-tab) as the C++ demos.

<div class="action">
<div><strong>1. Choose MicroPython</strong> Set <strong>Program</strong> to <strong>MicroPython</strong>, then select <strong>FPGA</strong> again. VS Code remembers the target separately for each program.</div>
<img src="images/arty/micro.png" width="320" data-focus="62 55" alt="Under Project, choose MicroPython in Program and FPGA in Target.">
</div>

<div class="action">
<div><strong>2. Start MicroPython</strong> Under <strong>Execution</strong>, click the solid green triangle for <strong>Run Without Debugging</strong>. Keep Ubuntu online for the first build so it can download MicroPython. Wait for <strong>Running</strong> beside <strong>Execution</strong>.</div>
<img src="images/arty/run.png" width="320" data-focus="38 37" alt="In Execution, Run Without Debugging is the second button, with a solid green triangle.">
</div>

<div class="action">
<div><strong>3. Find the prompt</strong> Click the <strong>ZTA Serial</strong> tab in the bottom panel. Wait for an empty <code>&gt;&gt;&gt;</code> prompt. If the panel is blank, click inside it and press <code>Enter</code> once. A blank VGA screen is normal at this point.</div>
<img src="images/arty/serial-tab.png" width="456" data-focus="65 16" alt="The ZTA Serial tab is to the right of Terminal. The MicroPython prompt is visible below it.">
</div>

<a id="send-the-script"></a>

<div class="action">
<div><strong>4. Copy the whole script</strong> In VS Code, press <code>Ctrl+P</code>, type <a href="../micropython/examples/advanced_example.py">micropython/examples/advanced_example.py</a> and press <code>Enter</code>. Click inside the editor, then press <code>Ctrl+A</code> and <code>Ctrl+C</code> to copy the entire file.</div>
<img src="images/arty/quick-open.png" width="470" data-focus="21 76" alt="VS Code Quick Open showing advanced_example.py in the micropython/examples folder.">
</div>

<div class="action">
<div><strong>5. Send the script to the board</strong> At the empty <code>&gt;&gt;&gt;</code> prompt, click <strong>Paste &amp; Run</strong> at the top right of <strong>ZTA Serial</strong>. The extension sends the script and runs it automatically.</div>
<img src="images/arty/paste.png" width="456" data-focus="88 44" alt="Paste &amp; Run is at the upper right of ZTA Serial, across from the connection status.">
</div>

**Keyboard alternative**

- Click inside **ZTA Serial** at the `>>>` prompt.
- Press `Ctrl+E` to enter paste mode. Wait for `===`.
- Press `Ctrl+V` to paste the script. Wait until the last line, `zta.DeleteAll()`, appears.
- Press `Ctrl+D` to run the script. To cancel before running, press `Ctrl+C` instead.

<div class="photo instruction">
<img src="images/arty/micropython.png" width="890" data-focus="95 71" alt="The advanced_example.py editor tab and Paste &amp; Run in ZTA Serial are highlighted in VS Code.">
</div>

<div class="check">

**Check the VGA monitor.** You should see the same four views as in Bare metal. Move a hand in front of the camera to check the motion view.

</div>

<div class="action">
<div><strong>6. Return to the prompt</strong> Press and release any Arty user button (<strong>BTN0</strong> through <strong>BTN3</strong>). When <code>&gt;&gt;&gt;</code> returns, you can edit the script and repeat steps 4 and 5 without rebuilding MicroPython.</div>
<img src="images/arty/buttons.png" width="96" alt="Arty user buttons">
</div>

<div class="action">
<div><strong>7. End the session</strong> Click <strong>Stop Running</strong> before switching back to Bare metal.</div>
<img src="images/arty/stop.png" width="320" data-focus="33 77" alt="While the status is Running, Stop Running is the red square button directly above Restart Program.">
</div>

### 5.3 Bare metal visual chatbot

<a id="tutorial-3-bare-metal-visual-chatbot"></a>

<a id="7-visual-chatbot"></a>

<a id="visual-chatbot"></a>

<a id="advanced-example"></a>

The visual chatbot uses [SmolVLM2-256M-Video-Instruct](https://huggingface.co/HuggingFaceTB/SmolVLM2-256M-Video-Instruct) to answer questions about a camera image. The Arty runs the model locally.

<a id="533-use-the-chatbot"></a>
<a id="73-use-the-chatbot"></a>

<a id="use-the-chatbot"></a>

<a id="38-run-the-program"></a>

<div class="action">
<div><strong>1. Return to Bare metal</strong> Set <strong>Program</strong> to <strong>Bare metal</strong> and <strong>Target</strong> to <strong>FPGA</strong>.</div>
<img src="images/arty/config.png" width="320" data-focus="62 55" alt="Under Project, choose Bare metal in Program and FPGA in Target.">
</div>

<div class="action">
<div><strong>2. Click Run Without Debugging</strong> The chatbot starts first. The board requests <code>SMOLVLM2.ZUF</code>.</div>
<img src="images/arty/run.png" width="320" data-focus="38 37" alt="In Execution, Run Without Debugging is the second button, with a solid green triangle.">
</div>

Watch the transfer in **ZTA Serial**. Wait for the blinking cursor on the VGA monitor.

<div class="action">
<div><strong>3. Ask a text question</strong> Click in <strong>ZTA Serial</strong> and type <code>What is a robot?</code>. Press <code>Enter</code> and read the answer on the monitor.</div>
<img src="images/arty/chat-serial.png" width="456" data-focus="65 18" alt="ZTA Serial selected in the bottom panel. The connected serial port appears just below the tabs.">
</div>

<a id="ask-about-an-image"></a>

**Ask about an image**

Point the camera at an object. Type `$IMAGE` on a line by itself in ZTA Serial and press `Enter`.

Wait for **Ask something about the image** on the monitor. Enter `What do you see?` and press `Enter`.

<div class="note">

**Wait for the cursor before typing.** Any keystroke during image processing or answer generation cancels the operation. Follow-up questions reuse the captured image. Enter `$IMAGE` again to take a new picture.

</div>

When you finish, click **Stop Running** in VS Code.

### 5.4 Visual chatbot integrated with MicroPython

<a id="54-micropython-visual-chatbot"></a>
<a id="tutorial-4-micropython-visual-chatbot"></a>

Use MicroPython to connect the chatbot’s answer to an action. For example, you could turn on an indicator when the model reports an object in view.

**1. Start the interpreter.** Select **MicroPython** and **FPGA**. Click **Run Without Debugging** and wait for `>>>` in **ZTA Serial**.

**2. Run the chatbot.** Open [chatbot.py on GitHub](../micropython/examples/chatbot.py) and click **Copy raw file**. In **ZTA Serial**, click **Paste & Run**.

<div class="photo instruction">
<img src="images/arty/paste.png" width="456" data-focus="88 44" alt="Paste &amp; Run at the upper right of ZTA Serial.">
</div>

**3. Capture an image.** When the cursor blinks on the VGA monitor, point the camera at an object. Type `$IMAGE` in **ZTA Serial** and press `Enter`.

**4. Ask about the picture.** Wait for `PROCESSING IMAGE. PLEASE WAIT...` to clear. MicroPython describes the image automatically. When the cursor returns, enter `What color is the largest object?` and press `Enter`.

**5. Try a new scene.** Follow-up questions use the last picture, even if the camera moves. Enter `$IMAGE` again to capture a new one.

Click **Stop Running** when finished.

### 5.5 Simulate ZTACHIP on PC

<a id="tutorial-5-pc-sim-camera-demo"></a>

A **kernel function** performs one operation, such as detecting edges. A **graph** connects kernels to form an application.

See the [ZTACHIP Programmer Guide](https://ztachip.github.io/ztachip_programmer_guide.html) for kernel design and the [VisionAI Stack Programmer’s Guide](https://ztachip.github.io/visionai_programmer_guide.html#21-graph-structure) for graphs.

**PC Sim** runs the C/C++ reference versions of the kernels on your computer. The **HW simulator** runs the FPGA-accelerated versions so you can compare their results with the reference.

<div class="check">

**AI agents can implement and validate kernels autonomously in the cloud without an FPGA board.**

AI agents use the command-line interface (CLI) to build and test C/C++ reference kernels in **PC Sim** without opening VS Code. The [Command-line guide for AI agents](https://ztachip.github.io/AI-Agents.html#22-pc-sim-and-headless-tests) shows how to run tests without a display and debug with GDB.

</div>

##### How the PC Sim HAL works

The [hardware abstraction layer (HAL)](../SW/hal/hal.h#L56-L69) lets the demo use the same device calls on the PC and the Arty. [SW/hal/pc/hal.c](../SW/hal/pc/hal.c#L16-L30) starts the simulator. [SW/sim_pc/base/sim_pc.c](../SW/sim_pc/base/sim_pc.c) implements the simulated devices.

- **[Camera](../SW/sim_pc/base/sim_pc.c#L176-L200)** — The selected photo supplies each camera frame. Press `F2` to switch between the two sample photos.
- **[Display](../SW/sim_pc/base/sim_pc.c#L110-L156)** — The simulator shows each processed frame in a desktop window.
- **[Pushbutton](../SW/sim_pc/base/sim_pc.c#L306-L314)** — The simulator turns each `F1` keystroke into one press of the Arty pushbutton.

<div class="action">
<div><strong>1. Choose PC Sim</strong> Set <strong>Program</strong> to <strong>Bare metal</strong>, then set <strong>Target</strong> to <strong>PC Sim</strong>. You should see <strong>Project Properties</strong> with no JTAG tab.</div>
<img src="images/arty/pc-select.png" width="320" data-focus="62 74" alt="ZTACHIP Project Properties with Bare metal selected under Program and PC Sim under Target.">
</div>

<div class="action">
<div><strong>2. Launch the demo</strong> Under <strong>Execution</strong>, click <strong>Run Without Debugging</strong> or press <code>Ctrl+F5</code>. VS Code builds the program automatically. Wait for <strong>Running</strong> and a separate <strong>ztachip PC Simulator</strong> window.</div>
<img src="images/arty/pc-run.png" width="320" data-focus="40 78" alt="The solid green triangle for Run Without Debugging highlighted under Execution.">
</div>

<div class="note">

**Open the camera demo.** Click inside the simulator and press `F1` at the chatbot prompt to switch to **Multitask**. PC Sim uses the [local model files](#model-tab).

</div>

**3. Check the four views.** The upper-right heading reads **Multitask**. Look for a labeled box on the cat image at the top left, white edges at the top right and red corner markers at the bottom left. The motion view at the bottom right stays black while the picture is still.

<div class="photo instruction">
<img src="images/arty/pc-camera.png" width="640" data-focus="25 25" alt="PC Sim shows two cats on a pink couch. The four views show labeled cats, white outlines, red corner points and a black motion view.">
</div>

**4. Try the controls.** Click inside the simulator window first. If `F1` opens the VS Code Command Palette, press `Esc` to dismiss it and click the picture of the cats.

| Key | What happens in the simulator |
| --- | --- |
| `F1` | Simulates one press of an Arty pushbutton. Each press advances to the next demo. |
| `F2` | Switches between `camera.bmp` and `camera2.bmp` in `SW/sim_pc`. The cat on the left moves six pixels. |
| `Esc` | Closes the simulator and ends the run. |

**Try the motion detector.** From the four views, press `F1` until you see motion detection. With both CNN models installed, five presses take you through detection, classification, edges, corners and motion. A missing model can cause a view to be skipped. Now tap `F2`. A colored outline of the moving cat flashes briefly, then the screen goes black. Each tap of `F2` repeats the effect.

<div class="photo instruction">
<img src="images/arty/pc-motion.png" width="480" data-focus="28 48" alt="Motion detection immediately after F2. Colored streaks trace the cat on the left while the stationary cat on the right stays black.">
</div>

**5. Try MicroPython.** Press `Esc` in the simulator and wait for **Stopped** in the ZTACHIP panel. Select **MicroPython** and **PC Sim**, then click **Run Without Debugging**.

Copy the entire [micropython/examples/advanced_example.py](../micropython/examples/advanced_example.py) script from VS Code or click **Copy raw file** on GitHub. At `>>>` in **ZTA Serial**, click **Paste & Run**. Click inside the simulator. `F2` still switches images. In this script, `F1` ends the demo and returns you to `>>>`. Click **Stop Running** before continuing.

### 5.6 Debug kernel functions with the HW simulator

<a id="tutorial-6-debugging-kernel-functions-with-the-hw-simulator"></a>

The [simple kernel](../SW/apps/simple/kernels/vector_add.p#L7-L13) adds two vectors of signed 16-bit integers element by element.

Follow one sum, `6144 + 1000 = 7144`, from a processing core (PCORE) to external memory (DDR). Then [check all 20,480 sums](../SW/apps/simple/test/test.cpp#L44-L48) against the [C++ reference](../SW/apps/simple/reference/vector_add_ref.h#L7-L10).

For more on kernel functions and how they work together in a graph, see the [VisionAI Stack Programmer’s Guide](https://ztachip.github.io/visionai_programmer_guide.html#21-graph-structure).

<div class="check">

**AI agents can develop and validate kernels autonomously in the cloud without an FPGA board.** After testing the C/C++ reference kernels in **PC Sim**, an agent can accelerate one kernel at a time. It can run each accelerated kernel in the **HW simulator**, compare outputs for the same inputs and fix mismatches.

AI agents use the command-line interface (CLI) without opening VS Code. The [Command-line guide for AI agents](https://ztachip.github.io/AI-Agents.html) shows how to build with Make and debug with GDB.

</div>

#### 5.6.1 Build and set a breakpoint

<div class="action">
<div><strong>1. Build the standalone test</strong> In the ZTACHIP panel, select <strong>Kernel test</strong>, <strong>simple</strong> and <strong>HW simulator</strong> in that order. Click <strong>Build</strong>. The first build also compiles the hardware model. Wait for <strong>SUCCESS</strong> in Terminal.</div>
<img src="images/arty/hw-select.png" width="320" data-focus="42 78" alt="The ZTACHIP panel with Kernel test, simple, HW simulator and the Build button outlined in yellow.">
</div>

<div class="action">
<div><strong>2. Break when the result is ready</strong> Press <code>Ctrl+P</code>, enter <a href="../SW/apps/simple/test/test.cpp">SW/apps/simple/test/test.cpp</a> and press <code>Enter</code>. In <a href="../SW/apps/simple/test/test.cpp#L28-L30">vector_add_done()</a>, place the cursor on <a href="../SW/apps/simple/test/test.cpp#L29"><code>asm volatile("nop");</code></a> and press <code>F9</code>. A red dot appears beside line 29 in this version.</div>
<img src="images/arty/hw-editor.png" width="700" data-focus="18 51" alt="A red breakpoint in the editor gutter beside the nop inside vector_add_done() on line 29.">
</div>

**Why this breakpoint works.** The accelerator may still be running when [vector_add()](../SW/apps/simple/kernels/vector_add.m#L38-L43) returns. The [test](../SW/apps/simple/test/test.cpp#L39-L43) waits for completion and flushes the data cache before reaching your breakpoint. The results are now in DDR, ready for the CPU to check.

<div class="action">
<div><strong>3. Start debugging</strong> Click <strong>Start Debugging</strong> or press <code>F5</code>. The first stop is <a href="../SW/tests/runner.cpp#L62">main()</a> in <a href="../SW/tests/runner.cpp">SW/tests/runner.cpp</a>. Press <code>F5</code> again to continue to your breakpoint.</div>
<img src="images/arty/hw-debug.png" width="320" data-focus="37 70" alt="Start Debugging under Execution in the ZTACHIP panel.">
</div>

<div class="check">

**Check the stop.** VS Code highlights the [breakpoint in vector_add_done()](../SW/apps/simple/test/test.cpp#L28-L30). Wait for **Break · [test.cpp:29](../SW/apps/simple/test/test.cpp#L29)** in the bottom panel. Stay paused while you inspect Activity and memory.

</div>

If the panel is hidden, press `Ctrl+J`. Look for **ZTA Activity** and **ZTA Watch** in the panel’s **…** menu if the tabs don’t fit. If neither appears, check that you selected **HW simulator** and started with `F5`.

#### 5.6.2 Read ZTA Activity

Open **ZTA Activity** at the bottom of VS Code. Time runs from left to right. The two hardware contexts, **HART 0** (blue) and **HART 1** (orange), alternate blocks so one can move data while the other computes.

**Select the orange PCORE write near clock 3,721.** The matching DDR read lights up. Both bars belong to the instruction that loads the first input at [vector_add.m:22](../SW/apps/simple/kernels/vector_add.m#L22-L23). Your clock numbers may differ.

<div class="photo instruction">
<img src="images/arty/hw-activity.png" width="930" data-focus="71 40" alt="ZTA Activity showing the selected HART 1 transfer from DDR to PCORE. The diamond marks issue. The light dashed section precedes the solid orange section.">
</div>

##### How to read the pending portion

The **diamond** marks the transfer request. The **light dashes** show the wait until the PCORE accepts its first data.

<div class="transfer-example">
<div class="transfer-name">HART 1 · PCORE write</div>
<div class="transfer-ticks"><span>Issue<br><strong>3,721</strong></span><span>First write<br><strong>3,910</strong></span></div>
<div class="transfer-track" aria-hidden="true"><span></span><span></span></div>
<div class="transfer-key"><span>Pending</span><span>Estimated activity</span></div>
</div>

**Pending = 3,910 − 3,721 = 189 clocks** (1.890 µs at 100 MHz, or 1.512 µs at the 125 MHz used for this example). The **solid bar** estimates activity, including later stalls. **Completion unknown** means the trace cannot confirm when the transfer ended.

Hover over the paired **DDR read**. Its first data is estimated four clocks earlier, at 3,906, giving **185 pending clocks**. The waits overlap, so don’t add them. HART 0 can use the bus while HART 1 waits.

##### Read the rows and percentages

| Rows | What happens in [simple](../SW/apps/simple/kernels/vector_add.m#L12-L36) |
| --- | --- |
| **DDR read → PCORE write** | Two transfers [load the input vectors](../SW/apps/simple/kernels/vector_add.m#L22-L25) for each block. |
| **PCORE execution** | Each short bar shows one call to [vadd::add()](../SW/apps/simple/kernels/vector_add.p#L7-L13). |
| **PCORE read → DDR write** | The kernel [writes the result back to DDR](../SW/apps/simple/kernels/vector_add.m#L33-L34). |
| **FPU execution** and **Scratch read/write** | These rows stay at 0% because this integer kernel uses neither unit. |

**Time and Bandwidth exclude the pending portion.** Both are estimates over the whole captured window, even when you zoom.

- **Time** measures the share of clocks spent computing or transferring data in that row. Rows can overlap.
- **Bandwidth** also accounts for transfer width. A 64-bit transfer on a 128-bit bus at 60% active time gives 30% estimated bandwidth.

<div class="note">

**Where to look first.** DDR reads occupy **92.9%** of this capture and PCORE execution **11.6%**. Check whether long waits for input leave the cores idle. **Wrapped** means older events were overwritten. Check more captures before drawing conclusions about the whole kernel.

</div>

Use **+** and **−** to zoom. **Double-click a labeled bar** to open the generated C code in VS Code. For this transfer, the generated call [ZTA_TRANSFER_22()](../SW/apps/simple/kernels/vector_add.m#L22-L23) points back to [vector_add.m:22](../SW/apps/simple/kernels/vector_add.m#L22). Edit the original source there.

#### 5.6.3 Inspect PCORE, Scratch and DDR

To interpret core, thread and memory values, see the [ZTACHIP Programmer Guide](https://ztachip.github.io/ztachip_programmer_guide.html).

Stay paused at [vector_add_done()](../SW/apps/simple/test/test.cpp#L28-L30) and open **ZTA Watch** at the bottom of VS Code.

**1. Inspect a PCORE.** Select **PCORE**. Set **.p object** to [vadd](../SW/apps/simple/kernels/vector_add.p#L3-L7), **Memory** to **Private**, and **Core**, **Thread** and **HART** to `0`. Each row holds one vector. Columns `0` through `7` are its eight lanes.

<div class="photo instruction">
<img src="images/arty/hw-pcore.png" width="845" data-focus="20 48" alt="ZTA Watch showing private vadd vectors on core 0, thread 0, HART 0. Lane 0 shows x[0] = 6144, y[0] = 1000 and z[0] = 7144.">
</div>

Read down column `0`. The [first vector addition](../SW/apps/simple/kernels/vector_add.p#L9) gives `6144 + 1000 = 7144`. Check column `1` the same way. You should see `6145 + 2000 = 8145`.

Choose **All** under **Core** or **Thread** to compare workers. **Shared** variables belong to a core, so there is no thread selector for them. The available choices depend on the selected object.

<p class="watch-step"><strong>2. Find the same result in DDR.</strong> Select <strong>DDR</strong>. Enter <a href="../SW/apps/simple/test/test.cpp#L7-L12"><code>data.z[16384]</code></a> in the address field, choose <code>i16</code> for signed 16-bit values, set <strong>Count</strong> to <code>8</code> and click <strong>Read</strong>. Read again after each new stop.</p>

<div class="photo instruction">
<img src="images/arty/hw-ddr.png" width="845" data-focus="20 73" alt="DDR read of eight signed 16-bit values starting at data.z[16384]. The first values are 7144, 8145 and 9146.">
</div>

<div class="check">

<p class="watch-step"><strong>Compare all eight lanes.</strong> Repeat the read with <a href="../SW/apps/simple/test/test.cpp#L14-L25"><code>data.expected[16384]</code></a>. Both rows should match the eight lanes of <a href="../SW/apps/simple/kernels/vector_add.p#L9"><code>z[0]</code></a> exactly.</p>

`7144  8145  9146  3147  4148  5149  6150  7151`

</div>

**How to find the index.** The test numbers its [ten blocks](../SW/apps/simple/kernels/vector_add.h#L5-L15) from 0 through 9. HART 0 takes the even blocks, so its last block is 8. Each block contains 2,048 elements. Core 0, thread 0 starts at `8 × 2048 = 16384`. Reading [data.z](../SW/apps/simple/test/test.cpp#L10) alone starts at the first block.

**3. Inspect Scratch.** Select **Scratch**. Enter byte offset `0`, choose `x32`, set **Count** to `8` and click **Read**. This displays eight 32-bit words, starting at offset `0x00000000`. Both Scratch and DDR use **Count** for the number of values.

<div class="photo instruction">
<img src="images/arty/hw-scratch.png" width="845" data-focus="14 66" alt="Scratch memory read starting at byte offset 0 with x32 and Count 8. The grid shows eight hexadecimal words in 32 bytes.">
</div>

<p class="watch-step">The <a href="../SW/apps/simple/kernels/vector_add.m#L21-L34">simple kernel</a> transfers data directly between DDR and the PCOREs, so Scratch holds no results from this test. For kernels that use Scratch, you can enter a field such as <a href="../SW/apps/llm/kernels/vlm.m#L176-L182"><code>ws-&gt;scale[0]</code></a> when its pointer is in scope.</p>

#### 5.6.4 Verify all results

<div class="action">
<div><strong>1. Resume the test</strong> Return to <a href="../SW/apps/simple/test/test.cpp#L29">test.cpp</a> and click the red dot on line 29 to remove the breakpoint. Click <strong>Continue Debugging</strong> or press <code>F5</code>. The CPU now <a href="../SW/apps/simple/test/test.cpp#L44-L48">checks all 20,480 results</a> against the reference.</div>
<img src="images/arty/hw-continue.png" width="320" data-focus="40 50" alt="Continue Debugging highlighted in the ZTACHIP panel.">
</div>

**2. Check ZTA Serial.** Look for `PASS` after `RUN simple`. Another `RUN simple` means the test has started the next pass.

<div class="photo instruction">
<img src="images/arty/hw-pass.png" width="843" data-focus="7 57" alt="The ZTA Serial tab shows RUN simple, PASS and the start of the next test.">
</div>

<div class="action">
<div><strong>3. Stop after a pass</strong> Click <strong>Stop Debugging</strong> or press <code>Shift+F5</code>. Wait for <strong>Stopped</strong> in the project panel.</div>
<img src="images/arty/hw-stop.png" width="320" data-focus="37 48" alt="Stop Debugging with a red square in the ZTACHIP panel.">
</div>

If the debugger stops at [kernel_failed()](../SW/tests/runner.cpp#L17-L19), inspect [kernel_error_index](../SW/tests/runner.cpp#L29), [kernel_expected](../SW/tests/runner.cpp#L30) and [kernel_actual](../SW/tests/runner.cpp#L31) in VS Code’s **Watch** view. Use the index to compare [data.z](../SW/apps/simple/test/test.cpp#L46) and [data.expected](../SW/apps/simple/test/test.cpp#L45) in **ZTA Watch → DDR**.

<div class="check">

**A pass means all 20,480 sums matched the C++ reference.**

</div>

## 6. From idea to product

Imagine a robot that sorts objects on a workbench. You decide what it should do and judge the result. AI agents can help design the system, write code and run tests.

<div class="pair product-step">
<div>

##### 1. Define the task

**You define success.** The robot must place the orange cube in the blue tray, leave the blue ball alone and stay still when there’s no cube.

<p class="examples"><strong>Examples</strong> <span><a href="GettingStarted.md#53-bare-metal-visual-chatbot">Tutorial 3</a> · Visual chat</span> <span><a href="GettingStarted.md#54-visual-chatbot-integrated-with-micropython">Tutorial 4</a> · Acting on an AI response</span></p>

</div>
<div class="photo">
<img src="images/arty/product-idea.webp" width="1080" height="720" alt="An inventor sketches a robot placing an orange cube in a blue tray.">
</div>
</div>

<div class="pair product-step">
<div>

##### 2. Design the system together

**You and an AI agent** choose a vision algorithm or model to locate the cube and tray. Together, identify the kernels it needs and define the hardware abstraction layer (HAL) for the camera, arm and gripper.

**ZTACHIP’s hardware is flexible and extensible.** Choose [four or eight processing cores](../HW/src/config.vhd#L22-L30) to fit your FPGA. An AI agent can also design and implement a custom hardware interface for the gripper using your command and timing specifications.

<p class="examples"><strong>Examples</strong> <span><a href="GettingStarted.md#51-bare-metal-camera-demo">Tutorial 1</a> · Camera input</span> <span><a href="GettingStarted.md#55-simulate-ztachip-on-pc">Tutorial 5</a> · HAL design</span></p>

</div>
<div class="photo">
<img src="images/arty/product-design.webp" width="1080" height="720" alt="The inventor and a mint-green AI agent plan how a camera, a vision algorithm and a gripper work together.">
</div>
</div>

<div class="pair product-step">
<div>

##### 3. Prove the idea in PC Sim

**An AI agent helps you write and test** the C/C++ reference kernels and the simulated HAL. In PC Sim, use photos of the workbench with and without the cube. Have the simulated HAL record the arm and gripper commands.

**You check the commands** for each scene and save the test inputs and expected outputs for each kernel.

<p class="examples"><strong>Example</strong> <span><a href="GettingStarted.md#55-simulate-ztachip-on-pc">Tutorial 5</a> · PC Sim</span></p>

</div>
<div class="photo">
<img src="images/arty/product-pc-sim.webp" width="1080" height="720" alt="An AI agent writes code while the inventor reviews the simulated robot’s response on screen.">
</div>
</div>

<div class="pair product-step">
<div>

##### 4. Verify the kernels and hardware together

**AI agents can work autonomously in the cloud** without an FPGA board. They convert each C/C++ reference kernel into an FPGA-accelerated version, replay the saved inputs and compare the simulated results with the reference outputs.

**The HW simulator and the FPGA build use the same ZTACHIP register-transfer level (RTL) source code.** This lets agents verify hardware changes by rebuilding the simulator and testing the updated logic. For example, they can check the gripper commands and timing against your specifications, then rerun the kernel tests.

<p class="examples"><strong>Example</strong> <span><a href="GettingStarted.md#56-debug-kernel-functions-with-the-hw-simulator">Tutorial 6</a> · Kernel testing in the HW simulator</span></p>

</div>
<div class="photo">
<img src="images/arty/product-hw-sim.webp" width="1080" height="720" alt="Two AI agents compare the simulated FPGA result with the C++ reference and confirm that they match.">
</div>
</div>

<div class="pair product-step">
<div>

##### 5. Test the real robot

**You test the FPGA prototype in the lab.** Switch to the [FPGA HAL](../SW/hal/fpga/hal.c#L6-L17) and add drivers for the arm and gripper. Vary the lighting and move the cube. Check that only the cube reaches the tray and that the robot stays still when the cube is absent.

If you’re building your own ASIC, complete chip verification and physical signoff. At **tapeout**, send the final layout to the foundry for fabrication. Repeat the lab tests on the first chips.

<p class="examples"><strong>Examples</strong> <span><a href="GettingStarted.md#51-bare-metal-camera-demo">Tutorial 1</a> · Bare metal on FPGA</span> <span><a href="GettingStarted.md#52-micropython-camera-demo">Tutorial 2</a> · MicroPython on FPGA</span></p>

</div>
<div class="photo">
<img src="images/arty/product-lab.webp" width="1080" height="720" alt="The inventor checks the physical robot as it places the cube in the tray and leaves the blue ball untouched.">
</div>
</div>
