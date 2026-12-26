[&#8592; Home](index.md)

# Getting started with ZTACHIP on the Arty A7-100T

<a id="getting-started-with-ztachip-on-an-fpga"></a>
<a id="getting-started-with-ztachip-on-an-fpga-or-pc"></a>
<a id="getting-started-running-a-visionai-demo-on-artix-7-fpga"></a>

Use **Visual Studio Code** to run camera demos on a **Digilent Arty A7-100T**. Choose [Bare metal](#5-run-bare-metal) for the built-in C++ demos or [MicroPython](#6-run-micropython) to run a script from the editor.

<div style="border-left:4px solid #168276;background:#eef8f5;padding:12px 16px;border-radius:4px"><strong>First run?</strong> Follow steps 1–3. For a quick camera test, go straight to <a href="#6-run-micropython">MicroPython edge detection</a>. For the chatbot, set up <a href="#4-set-up-vlm-and-llm-files-with-tftp">TFTP</a> first.</div>

## 1. Install the software

<a id="1-software-build-procedure"></a>
<a id="33-download-and-build-openocd"></a>

Use **Ubuntu Desktop 24.04 LTS, x86-64**, with internet access. Reserve at least 6 GB for the toolchain plus space for builds, models and Vivado. On Windows, you can run Ubuntu in [Oracle VirtualBox](https://www.virtualbox.org/wiki/Downloads). Run the commands below in Ubuntu Terminal.

**1. Install VS Code first.** Download the [Linux x64 .deb](https://code.visualstudio.com/download) and save it as `code.deb` in Downloads.

```bash
sudo apt update
sudo apt install git usbutils "$HOME/Downloads/code.deb"
code --install-extension ms-vscode.cpptools
```

**2. Get ZTACHIP.** Keep the project on the Ubuntu disk, in your home folder.

```bash
cd ~
git clone https://github.com/ztachip/ztachip.git
cd ~/ztachip
```

**3. Install the tools and enable Arty USB access.** Accept the missing Ubuntu packages when prompted. Wait for `ZTACHIP toolchain ready`.

```bash
sudo ./install-toolchain.sh
sudo ./tools/openocd/setup-usb.sh
./install-toolchain.sh --check
```

You only need this setup once. Running the installer again replaces the toolchain under `/opt/ztachip`. Use `--check` alone to verify it. If the Arty is already connected, unplug and reconnect it to apply USB permissions.

**4. Install the ZTACHIP extension and open the project.** Run these commands as your regular user.

```bash
code --install-extension ./tools/vscode/ztachip.vsix --force
code .
```

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>5. Open the ZTACHIP panel.</strong> Trust the checkout if prompted. Select the chip icon on the left. You should see <strong>Project</strong>, <strong>Program</strong> and <strong>Target</strong>. If the icon is hidden, press <code>Ctrl+Shift+P</code> and choose <strong>ZTACHIP: Open Project Panel</strong>.</div>
<img src="images/arty/chip.png" width="39" alt="ZTACHIP icon" style="border-radius:4px">
</div>

## 2. Connect and program the Arty

<a id="2-fpga-build-procedure"></a>
<a id="31-preparing-the-hardware"></a>

**1. Disconnect power.** Plug the [Pmod VGA](https://digilent.com/shop/pmod-vga-video-graphics-array/) into the two headers shown on the [Arty A7-100T](https://digilent.com/shop/arty-a7-artix-7-fpga-development-board/). Connect a VGA monitor. Wire the **18-pin OV7670 camera** to the other two headers.

<div style="margin:12px 0 16px;text-align:center;color:#475569;font-size:14px">
<img src="images/arty/board.jpg" width="304" alt="Arty A7-100T with the camera on the upper two headers, Pmod VGA on the lower two and USB at the bottom." style="display:block;margin:0 auto 4px;border-radius:7px">
<span>Use the USB data cable for both program loading and the serial console.</span>
</div>

**2. Check every camera wire.** Match each yellow number on the Arty (left) to the same number on the camera (right). The photo shows the back of the camera. Check the pinout of your module before applying power.

<div style="margin:12px 0 16px;text-align:center;color:#475569;font-size:14px">
<img src="images/arty/wiring.png" width="810" alt="Matching wires 1 to 18 on the Arty headers and the back of the OV7670 camera module." style="display:block;margin:0 auto 4px;border-radius:7px">
</div>

**3. Connect the USB cable** to the Arty’s PROG/UART port and power the board. Select VGA on the monitor. If the matching ZTACHIP design is already loaded, continue to [Check the connection](#3-check-the-connection).

<a id="23-build-and-flash-the-fpga-image"></a>

<details open>
<summary style="color:#0b4b81"><strong>First time with this board? Load the ZTACHIP design in Vivado.</strong></summary>

The FPGA needs a hardware design before VS Code can load an app. Install [AMD Vivado](https://www.xilinx.com/support/download.html) with **Artix-7** support and cable drivers. Give Vivado access to the USB device.

**A. Create the project.** In the Vivado **Tcl Console** on Linux, run the following commands once. To reopen it later, use `ztachip.xpr` in the same folder.

```tcl
cd [file normalize ~/ztachip/HW/examples/GHRD]
set argv linux
source create_project.tcl
```

If Vivado runs on Windows, use a Windows copy of the same checkout. Change the first line to `cd {C:/work/ztachip/HW/examples/GHRD}` using your own path and the second to `set argv {}`.

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>B. Select Run Synthesis.</strong> Find it in the Flow Navigator.</div>
<img src="images/arty/synthesis.png" width="193" alt="Run Synthesis" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>C. Select Run Implementation.</strong> Confirm with <strong>OK</strong> when synthesis finishes.</div>
<img src="images/arty/implement.png" width="199" alt="Run Implementation" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>D. Select Generate Bitstream.</strong> Confirm with <strong>OK</strong> when implementation finishes.</div>
<img src="images/arty/bitstream.png" width="194" alt="Generate Bitstream" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>E. Select Open Hardware Manager.</strong> Confirm when the bitstream is ready.</div>
<img src="images/arty/manager.png" width="235" alt="Open Hardware Manager" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>F. Select Open target.</strong> Choose <strong>Auto Connect</strong>. The device list should include <code>xc7a100t</code>.</div>
<img src="images/arty/target.png" width="106" alt="Open target" style="border-radius:4px">
</div>

**G. Load the design.** Right-click the FPGA, choose **Program Device** and select `ztachip.runs/impl_1/main.bit` under `HW/examples/GHRD`. Confirm that programming succeeds and the **DONE** LED lights. Keep the board powered. Repeat this step after a power cycle.

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>Optional · Keep the design across power cycles.</strong> <strong>This overwrites the existing flash image.</strong> Use <strong>Add Configuration Memory Device</strong> to select the flash fitted to your board revision. Choose <strong>Program Configuration Memory Device</strong> with <code>ztachip.runs/impl_1/main.bin</code>. If missing, enable <code>-bin</code> under <strong>Project Settings → Bitstream</strong> and regenerate. After verification, select QSPI boot and power-cycle the board.</div>
<img src="images/arty/flash.png" width="259" alt="Program Configuration Memory Device" style="border-radius:4px">
</div>

</details>

## 3. Check the connection

<a id="3-running-the-demos"></a>
<a id="32-open-the-serial-port"></a>
<a id="34-launch-openocd"></a>

**1. In Vivado, close the hardware target.** Close any other serial terminal. Keep the cable plugged in. In VirtualBox, attach the Digilent USB device to Ubuntu. Check that Ubuntu sees it.

```bash
lsusb -d 0403:6010
```

Look for a line containing `0403:6010`. If nothing appears, check the USB data cable and USB passthrough before continuing.

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>2. Choose the board in Project.</strong> Set <strong>Program</strong> to <strong>Bare metal</strong> and <strong>Target</strong> to <strong>FPGA</strong>. The <strong>JTAG</strong> tab appears.</div>
<img src="images/arty/config.png" width="270" alt="Program set to Bare metal and Target set to FPGA" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>3. Open JTAG.</strong> Keep <strong>ZTACHIP · Digilent</strong>, <strong>Auto</strong> for the adapter, <strong>30 MHz</strong> for the clock and <strong>Auto</strong> for UART. If several boards appear, select yours by serial number.</div>
<img src="images/arty/jtabs.png" width="52" alt="JTAG tab" style="border-radius:4px">
</div>

<div style="margin:12px 0 16px;text-align:center;color:#475569;font-size:14px">
<img src="images/arty/jtag.png" width="318" alt="Example JTAG settings for the Digilent adapter and UART with automatic OpenOCD." style="display:block;margin:0 auto 4px;border-radius:7px">
<span>Example serial port /dev/ttyUSB1 at 115200 baud, 8N1. Your port may differ.</span>
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>4. Click Test connection.</strong> VS Code starts OpenOCD automatically. Look for <code>Connected to</code> and a RISC-V program counter value. This test can reset or halt the board.</div>
<img src="images/arty/test.png" width="257" alt="Test connection" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>5. Return to Project.</strong> For the chatbot, continue with <a href="#4-set-up-vlm-and-llm-files-with-tftp">TFTP</a>. For a camera test without models, skip to <a href="#6-run-micropython">MicroPython</a>.</div>
<img src="images/arty/project.png" width="66" alt="Project tab" style="border-radius:4px">
</div>

**If the test fails**, check that the Arty still has the ZTACHIP design loaded. Close any manually started OpenOCD instance. For `LIBUSB_ERROR_ACCESS`, repeat the USB setup in [step 1](#1-install-the-software), then reconnect the board. Reload `main.bit` if it lost power.

## 4. Set up VLM and LLM files with TFTP

<a id="35-demo-preparation"></a>

The chatbot uses a **large language model (LLM)** for text and a **vision-language model (VLM)** for camera questions. Bare metal and MicroPython use the same two files. Skip this section for [edge detection](#6-run-micropython).

**1. Generate the files once.** Use 64-bit Python 3.12 in Ubuntu and a fresh `generated` folder. The generator downloads the pinned SmolVLM2-256M checkpoint. For a local checkpoint, see the [model instructions](../SW/apps/llm/models/README.md).

```bash
sudo apt install python3-venv
cd ~/ztachip/SW/apps/llm/models
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r requirements.txt
python generate_zuf.py --out-dir generated --embedding INT8 --fp16-subnormals off
```

**2. Connect Ethernet.** Leave USB connected. Run a separate Ethernet cable from the Arty to a dedicated network port on the computer serving the files. In that port’s IPv4 settings, choose **Manual**.

| Device | IPv4 address | Setting |
| --- | --- | --- |
| TFTP computer | `10.10.10.10` | Mask `255.255.255.0`, no gateway |
| Arty | `10.10.10.99` | Set by the demo firmware |

If the Windows host serves the files, set the address on Windows. If Ubuntu serves them in a VM, bridge the VM’s network adapter to that Ethernet port and set the address inside Ubuntu. Only the server should own `10.10.10.10`.

**3. Put both files directly in the TFTP root.** Keep the exact names and case. Configure your TFTP server to listen on `10.10.10.10` and allow TFTP on this private link.

| File in `generated/` | What it contains |
| --- | --- |
| `TEXT_ZTA.ZUF` | Language model and tokenizer |
| `VISION_ZTA_Z.ZUF` | Vision encoder and projector |

<details open>
<summary style="color:#0b4b81"><strong>Ubuntu example · Start a temporary TFTP server</strong></summary>

If you need a server, run these commands in the same terminal. Find the Ethernet interface with address `10.10.10.10/24`.

```bash
sudo apt install dnsmasq-base
sudo install -d -m 755 /srv/tftp/ztachip
sudo install -m 644 generated/TEXT_ZTA.ZUF generated/VISION_ZTA_Z.ZUF /srv/tftp/ztachip/
ip -br -4 address
```

Replace `enp3s0` below with that interface name. This starts only the file service on the selected interface.

```bash
IFACE=enp3s0
sudo dnsmasq --keep-in-foreground --conf-file=/dev/null --port=0 \
  --log-facility=- --bind-interfaces --interface="$IFACE" \
  --enable-tftp="$IFACE" --tftp-root=/srv/tftp/ztachip
```

</details>

**4. Keep the server running.** Leave its terminal open while using the chatbot. During startup, look for requests from `10.10.10.99` for both filenames. A brief first request reads the file header. If you see “file not found”, check the folder and capitalization.

## 5. Run Bare metal

<a id="36-upload-the-software-image-with-gdb"></a>
<a id="361-bare-metal-mode"></a>
<a id="37-start-the-image-transfer"></a>
<a id="38-run-the-program"></a>

The C++ application starts with the chatbot. Start the [TFTP server](#4-set-up-vlm-and-llm-files-with-tftp) first to try it. If the model download fails, the program advances to the camera demos after the timeout.

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>1. Choose Bare metal and FPGA.</strong> In <strong>ZTACHIP → Project</strong>, check both fields. To see the entry point, press <code>Ctrl+P</code> and open <code>SW/src/main.cpp</code>.</div>
<img src="images/arty/config.png" width="270" alt="Program set to Bare metal and Target set to FPGA" style="border-radius:4px">
</div>

<div style="margin:12px 0 16px;text-align:center;color:#475569;font-size:14px">
<img src="images/arty/bare-metal.png" width="858" alt="VS Code showing the ZTACHIP Project panel set to Bare metal and FPGA beside SW/src/main.cpp." style="display:block;margin:0 auto 4px;border-radius:7px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>2. Click Build.</strong> Wait for <strong>SUCCESS</strong> in the VS Code <strong>Terminal</strong>. If you see <strong>FAILED</strong>, fix the first error before continuing.</div>
<img src="images/arty/build.png" width="127" alt="Build" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>3. Click Run Without Debugging.</strong> The shortcut is <code>Ctrl+F5</code>. Watch <strong>Loading</strong> change to <strong>Running</strong>. The VGA monitor shows <code>Download models. Please wait...</code> while the board fetches the files.</div>
<img src="images/arty/run.png" width="262" alt="Run Without Debugging" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>4. Try the chatbot.</strong> When the chatbot is ready, click <strong>ZTA Serial</strong> in the bottom panel. Type <code>What is a robot?</code> and press <code>Enter</code>. Watch the VGA monitor for the answer.</div>
<img src="images/arty/serial-tab.png" width="95" alt="ZTA Serial tab" style="border-radius:4px">
</div>

**5. Ask about the camera image.** Point the camera at an object. Type `$IMAGE` in ZTA Serial and press `Enter`. Wait for **Ask something about the image** on the monitor. Then enter `What do you see?` and press `Enter`.

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>6. Switch demos.</strong> Press and release any of the four white pushbuttons on the Arty. From the chatbot, one press opens the four-view display. Press again to cycle through object detection, edge detection, Harris corners, optical flow and back to the chatbot.</div>
<img src="images/arty/buttons.png" width="96" alt="Arty pushbuttons BTN0 to BTN3" style="border-radius:4px">
</div>

<div style="margin:12px 0 16px;text-align:center;color:#475569;font-size:14px">
<img src="images/arty/monitor.jpg" width="310" alt="VGA monitor showing four simultaneous views of a camera scene." style="display:block;margin:0 auto 4px;border-radius:7px">
<span>The four-view demo on a VGA monitor.</span>
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>7. Click Stop Running.</strong> End the VS Code session before switching to MicroPython.</div>
<img src="images/arty/stop.png" width="262" alt="Stop Running" style="border-radius:4px">
</div>

## 6. Run MicroPython

<a id="15-micropython-integration-recommended"></a>
<a id="362-micropython-mode-recommended"></a>

Load the interpreter once per session. You can then run different scripts without rebuilding the firmware.

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>1. Choose MicroPython and FPGA.</strong> In <strong>ZTACHIP → Project</strong>, change <strong>Program</strong> to <strong>MicroPython</strong> and keep <strong>Target</strong> on <strong>FPGA</strong>.</div>
<img src="images/arty/micro.png" width="270" alt="Program set to MicroPython and Target set to FPGA" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>2. Click Build.</strong> The first build downloads the MicroPython source. Wait for <strong>SUCCESS</strong> in <strong>Terminal</strong>.</div>
<img src="images/arty/build.png" width="127" alt="Build" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>3. Click Run Without Debugging.</strong> Wait for <strong>Running</strong>.</div>
<img src="images/arty/run.png" width="262" alt="Run Without Debugging" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>4. Open ZTA Serial.</strong> Look for the <code>&gt;&gt;&gt;</code> prompt. If the tab is hidden, press <code>Ctrl+Shift+P</code> and choose <strong>ZTACHIP: Open Serial</strong>. Press <code>Enter</code> once if needed.</div>
<img src="images/arty/serial-tab.png" width="95" alt="ZTA Serial tab" style="border-radius:4px">
</div>

**5. Check the interpreter.** Copy both lines below to the clipboard.

```python
import zta
print("ZTACHIP is ready")
```

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>Click Paste &amp; Run.</strong> The button is at the upper right of <strong>ZTA Serial</strong>. Expect <code>ZTACHIP is ready</code> followed by a new <code>&gt;&gt;&gt;</code> prompt.</div>
<img src="images/arty/paste.png" width="94" alt="Paste &amp; Run" style="border-radius:4px">
</div>

<div style="margin:12px 0 16px;text-align:center;color:#475569;font-size:14px">
<img src="images/arty/micropython.png" width="880" alt="MicroPython selected for the FPGA, with edge_detection.py open and example output in ZTA Serial." style="display:block;margin:0 auto 4px;border-radius:7px">
<span>Example session with the script in the editor and the board’s prompt below it.</span>
</div>

**6. Open the edge detection example.** Press `Ctrl+P`, enter `micropython/examples/edge_detection.py` and press `Enter`. In the editor, use `Ctrl+A` then `Ctrl+C` to copy the entire script.

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>7. Click Paste &amp; Run in ZTA Serial.</strong> The VGA monitor should show live outlines and the processing time in milliseconds. Move an object in front of the camera and watch the edges move.</div>
<img src="images/arty/paste.png" width="94" alt="Paste &amp; Run" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>8. Return to the prompt.</strong> Press and release a white Arty pushbutton. Wait for <code>&gt;&gt;&gt;</code> before sending another script.</div>
<img src="images/arty/buttons.png" width="96" alt="Arty pushbuttons BTN0 to BTN3" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>9. Optional · Run the chatbot.</strong> Start <a href="#4-set-up-vlm-and-llm-files-with-tftp">TFTP</a>. Open <code>micropython/examples/chatbot.py</code>, copy the whole script and click <strong>Paste &amp; Run</strong>. After the models load, enter a question in <strong>ZTA Serial</strong> or type <code>$IMAGE</code> and press <code>Enter</code>. This script describes the picture automatically.</div>
<img src="images/arty/paste.png" width="94" alt="Paste &amp; Run" style="border-radius:4px">
</div>

<div style="display:flex;flex-wrap:wrap;align-items:center;gap:8px 18px;margin:14px 0">
<div style="flex:1 1 310px;min-width:0"><strong>10. Click Stop Running.</strong> This disconnects the serial port. The program continues running on the board.</div>
<img src="images/arty/stop.png" width="262" alt="Stop Running" style="border-radius:4px">
</div>

**To paste manually**, click inside ZTA Serial at `>>>`. Press `Ctrl+E`. When `===` appears, paste the script and press `Ctrl+D` to run it. Use `Ctrl+C` to cancel paste mode.

See the [MicroPython user guide](../micropython/MicropythonUserGuide.md) for more examples and [AI-assisted development](AI.md) for the development workflow.
