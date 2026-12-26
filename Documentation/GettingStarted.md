[&#8592; Home](index.md)

<div class="intro">
<div>

# Run ZTACHIP on the Arty A7-100T

<a id="getting-started-with-ztachip-on-an-fpga"></a>
<a id="getting-started-with-ztachip-on-an-fpga-or-pc"></a>
<a id="getting-started-running-a-visionai-demo-on-artix-7-fpga"></a>
<a id="getting-started-with-ztachip-on-the-arty-a7-100t"></a>

**Start with the camera demo.** Watch the Arty detect objects, trace edges, mark corners and show motion on a VGA monitor. Leave Ethernet unplugged for this first run.

Choose [Bare metal](#run-bare-metal) for the built-in C++ program or [MicroPython](#run-micropython) to run the same demo from a script.

</div>
<div class="photo">
<img src="images/sim_pc_overview.png" width="410" alt="Sample four-view output with cat detections, edge outlines, corner points and motion.">
<span>Sample output with two test images. Your board uses live video.</span>
</div>
</div>

<div class="quick">

**Already set up?** Open `~/ztachip` in VS Code, choose **Bare metal** and **FPGA**, then press `Ctrl+F5`.

</div>

## Setup

### What you need

- **Board** — [Digilent Arty A7-100T](https://digilent.com/shop/arty-a7-100t-artix-7-fpga-development-board/) and a Micro-USB data cable.
- **Camera** — 18-pin OV7670 module with the [pinout shown below](#connect-the-board) and 18 jumper wires.
- **Display** — [Pmod VGA](https://digilent.com/shop/pmod-vga-video-graphics-array/), VGA cable and monitor.
- **Computer** — Ubuntu Desktop 24.04 LTS on x86-64, with internet access for installation. On Windows, you can run Ubuntu in [Oracle VirtualBox](https://www.virtualbox.org/).

Reserve at least 6 GB for the toolchain, plus space for builds. If the board needs a new ZTACHIP design, you’ll also need [Vivado](Vivado.md). Only the [chatbot](#download-the-zuf-files) needs Ethernet and the two model files.

### Install the tools

<a id="1-install-the-software"></a>
<a id="1-software-build-procedure"></a>
<a id="33-download-and-build-openocd"></a>

#### 1. Install Visual Studio Code first

Download the [Linux x64 .deb from Microsoft](https://code.visualstudio.com/download) and save it as `code.deb` in `Downloads`. In Ubuntu, press `Ctrl+Alt+T` to open Terminal. If VS Code is installed, skip the line containing `code.deb`.

```bash
sudo apt update
sudo apt install git usbutils curl
sudo apt install "$HOME/Downloads/code.deb"
code --install-extension ms-vscode.cpptools
```

#### 2. Install ZTACHIP and enable USB access

Keep the project in your Ubuntu home directory. Accept the missing Ubuntu packages when prompted. The installer downloads the RISC-V tools and sets up OpenOCD.

```bash
cd ~
git clone https://github.com/ztachip/ztachip.git
cd ~/ztachip
sudo ./install-toolchain.sh
sudo ./tools/openocd/setup-usb.sh
./install-toolchain.sh --check
```

<div class="check">

**Check the last lines.** Look for `OpenOCD with VexRiscv and FTDI OK`. Use `--check` to verify an existing installation. Running the installer again replaces the toolchain in `/opt/ztachip`.

</div>

#### 3. Install the ZTACHIP extension and open the project

Use your regular account for VS Code. Open the root folder, `~/ztachip`.

```bash
cd ~/ztachip
code --install-extension ./tools/vscode/ztachip.vsix --force
code .
```

<div class="action">
<div><strong>Open ZTACHIP</strong> Trust the checkout if prompted. Click the chip icon on the left. The <strong>Project</strong> tab should show <strong>Program</strong> and <strong>Target</strong>.</div>
<img src="images/arty/chip.png" width="38" alt="ZTACHIP">
</div>

<details>
<summary>The ZTACHIP icon is missing</summary>

Press `Ctrl+Shift+P` and choose **ZTACHIP: Open Project Panel**. If it is missing, open Extensions with `Ctrl+Shift+X`. Check that ZTACHIP is enabled for this workspace, then run **Developer: Reload Window** from the Command Palette.

</details>

### Connect the board

<a id="2-connect-and-program-the-arty"></a>
<a id="31-preparing-the-hardware"></a>

<div class="pair">
<div>

**Disconnect power before wiring.** Use the printed labels on the Arty to identify the four Pmod headers.

**1. Connect the display.** Plug the Pmod VGA across **JA and JB**. Attach the VGA cable to your monitor and select the VGA input.

**2. Connect the camera.** Use **JC and JD**. Follow the numbered photo below. Check module orientation and power pins before applying power.

**3. Attach USB.** Connect the Arty’s **PROG/UART** port to the computer with a data cable. It carries both the application download and the serial console.

Keep **Ethernet unplugged** for the first run.

</div>
<div class="photo">
<img src="images/arty/board.jpg" width="266" alt="Camera wired to the upper headers, VGA attached to the lower headers and USB plugged in below the Arty.">
</div>
</div>

<div class="photo">
<img src="images/arty/wiring.png" width="856" alt="Matching points for all 18 wires on the Arty camera headers and the back of the OV7670 module.">
<span>Match each yellow number on the Arty (left) with the same number on the back of the camera (right). The numbers identify wires. Check that your module has this pinout.</span>
</div>

<a id="2-fpga-build-procedure"></a>
<a id="23-build-and-flash-the-fpga-image"></a>

<div class="route">

#### Is the ZTACHIP design already on the FPGA?

**New board or a different design?** [Build and program the FPGA in Vivado](Vivado.md), then return to the connection check below. Vivado installs the hardware design. VS Code loads the application.

**Already programmed?** Power on the Arty. If you saved ZTACHIP in flash, the board loads it automatically. Check that the **DONE** LED lights, then continue below.

</div>

### Check the connection

<a id="3-check-the-connection"></a>
<a id="3-running-the-demos"></a>
<a id="32-open-the-serial-port"></a>
<a id="34-launch-openocd"></a>

Close the hardware target in Vivado and any serial terminal using the board. Leave USB connected. In VirtualBox, attach the Digilent USB device to the Ubuntu guest. In Ubuntu Terminal, run the following check.

```bash
lsusb -d 0403:6010
```

A line containing `0403:6010` confirms that Ubuntu sees the adapter. If the command prints nothing, [check USB access](#troubleshooting).

<div class="pair">
<div>

<div class="action">
<div><strong>1. Select FPGA</strong> In <strong>ZTACHIP → Project</strong>, choose <strong>Bare metal</strong> and set <strong>Target</strong> to <strong>FPGA</strong>. The <strong>JTAG</strong> tab appears.</div>
<img src="images/arty/config.png" width="265" alt="Bare metal on FPGA">
</div>

<div class="action">
<div><strong>2. Open JTAG</strong> Keep <strong>ZTACHIP · Digilent</strong>, <strong>Auto</strong> for the adapter, <strong>30 MHz</strong> for the clock and <strong>Auto</strong> for UART. With multiple boards, choose yours by serial number.</div>
<img src="images/arty/jtabs.png" width="54" alt="JTAG tab">
</div>

<div class="action">
<div><strong>3. Click Test connection</strong> VS Code starts OpenOCD automatically. The test reads the program counter (PC) and can pause a running application.</div>
<img src="images/arty/test.png" width="255" alt="Test connection">
</div>

<div class="action">
<div><strong>4. Return to Project</strong> Continue when you see <strong>Connected to</strong> followed by an address and a <strong>PC</strong> value.</div>
<img src="images/arty/project.png" width="62" alt="Project tab">
</div>

</div>
<div class="photo">
<img src="images/arty/jtag.png" width="295" alt="Default JTAG settings for the Digilent Arty, including automatic UART selection.">
<span>The serial port name may differ on your computer.</span>
</div>
</div>

## First example

### Run bare metal

<a id="5-run-bare-metal"></a>
<a id="36-upload-the-software-image-with-gdb"></a>
<a id="361-bare-metal-mode"></a>
<a id="37-start-the-image-transfer"></a>

The quickest way to see the camera working is to run the built-in C++ demo. There’s no script to load. The program starts in [SW/src/main.cpp](../SW/src/main.cpp).

<div class="action">
<div><strong>1. Check the project settings</strong> <strong>Program</strong> should be <strong>Bare metal</strong> and <strong>Target</strong> should be <strong>FPGA</strong>.</div>
<img src="images/arty/config.png" width="265" alt="Bare metal on FPGA">
</div>

<div class="action">
<div><strong>2. Click Run Without Debugging</strong> Or press <code>Ctrl+F5</code>. VS Code builds the application, loads it over USB and starts it. Wait for <strong>Running</strong>.</div>
<img src="images/arty/run.png" width="259" alt="Run Without Debugging">
</div>

<div class="check">

**Look at the VGA monitor.** You may see `Download models. Please wait...`. With Ethernet disconnected, the program skips the chatbot after the request times out and goes straight to the four-view demo.

</div>

<div class="result">
<div class="photo">
<img src="images/arty/monitor.jpg" width="319" alt="Four camera tiles on the VGA monitor during the bare-metal demo.">
<span>Four views on the Arty’s VGA output.</span>
</div>
<div>

**Top left** — Object detection. Recognized objects get boxes and labels.

**Top right** — Edge detection. Outlines appear in white.

**Bottom left** — Harris corners. Look for marks on sharp corners.

**Bottom right** — Optical flow. Wave a hand to see motion. A still scene can look black.

</div>
</div>

<div class="action">
<div><strong>3. Try the individual views</strong> Press and release any user button, <strong>BTN0</strong> through <strong>BTN3</strong>, to cycle through object detection, edges, corners and optical flow. With Ethernet unplugged, the cycle returns to four views after skipping the chatbot.</div>
<img src="images/arty/buttons.png" width="96" alt="Arty user buttons">
</div>

<div class="action">
<div><strong>4. Click Stop Running</strong> End the VS Code session before switching programs. The board can continue running until you load the next application.</div>
<img src="images/arty/stop.png" width="259" alt="Stop Running">
</div>

<details>
<summary>Where are Build and the C++ source?</summary>

<div class="action">
<div><strong>Build without running</strong> Click <strong>Build</strong> in <strong>Project</strong>. Look for <strong>SUCCESS</strong> in <strong>Terminal</strong>. If it reports <strong>FAILED</strong>, start with the first error in that window.</div>
<img src="images/arty/build.png" width="126" alt="Build">
</div>

Open [SW/src/vision_ai.cpp](../SW/src/vision_ai.cpp) to see how the demo generates each view.

<div class="photo">
<img src="images/arty/bare-metal.png" width="860" alt="Bare metal and FPGA selected in the ZTACHIP panel beside the C++ entry point in VS Code.">
</div>

</details>

### Run MicroPython

<a id="6-run-micropython"></a>
<a id="15-micropython-integration-recommended"></a>
<a id="362-micropython-mode-recommended"></a>

Run the same four views with [advanced_example.py](../micropython/examples/advanced_example.py). Keep the camera and monitor connected. You can use the same FPGA design and leave Ethernet unplugged.

<div class="action">
<div><strong>1. Choose MicroPython</strong> In <strong>Project</strong>, change <strong>Program</strong> to <strong>MicroPython</strong>. Keep <strong>Target</strong> on <strong>FPGA</strong>.</div>
<img src="images/arty/micro.png" width="265" alt="MicroPython on FPGA">
</div>

<div class="action">
<div><strong>2. Click Run Without Debugging</strong> The first build downloads the MicroPython source. Wait for <strong>Running</strong>.</div>
<img src="images/arty/run.png" width="259" alt="Run Without Debugging">
</div>

<div class="action">
<div><strong>3. Find the prompt</strong> Open <strong>ZTA Serial</strong> in the bottom panel. Click inside it and press <code>Enter</code> once if needed. Wait for <code>&gt;&gt;&gt;</code>.</div>
<img src="images/arty/serial-tab.png" width="101" alt="ZTA Serial tab">
</div>

<div class="action"><div><strong>4. Copy the whole script</strong> In VS Code, press <code>Ctrl+P</code>. Enter <code>micropython/examples/advanced_example.py</code> and press <code>Enter</code>. Click in the editor, then press <code>Ctrl+A</code> and <code>Ctrl+C</code>.</div></div>

<div class="action">
<div><strong>5. Click Paste &amp; Run</strong> The button is at the top right of <strong>ZTA Serial</strong>. The script runs on the board as soon as the transfer finishes.</div>
<img src="images/arty/paste.png" width="96" alt="Paste & Run">
</div>

<div class="check">

**Check the VGA monitor.** You should see the same four views as in Bare metal. Move something in front of the camera to check the motion view.

</div>

<div class="photo">
<img src="images/arty/micropython.png" width="890" alt="VS Code showing advanced_example.py open, MicroPython running on FPGA and the Paste and Run button above an empty serial prompt.">
<span>Copy from the editor above. Send the script from ZTA Serial below.</span>
</div>

<div class="action">
<div><strong>6. Return to the prompt</strong> Press a user button once. The script exits and <code>&gt;&gt;&gt;</code> returns. You can edit and resend the script without rebuilding MicroPython.</div>
<img src="images/arty/buttons.png" width="96" alt="Arty user buttons">
</div>

<div class="action">
<div><strong>7. End the session</strong> Click <strong>Stop Running</strong> before switching back to Bare metal.</div>
<img src="images/arty/stop.png" width="259" alt="Stop Running">
</div>

<details>
<summary>How to send the script with the keyboard</summary>

Click in **ZTA Serial** at `>>>`. Press `Ctrl+E` and wait for `===`. Paste the script, then press `Ctrl+D` to execute it. Press `Ctrl+C` to cancel paste mode.

</details>

## Advanced example

### Download the ZUF files

<a id="4-set-up-vlm-and-llm-files-with-tftp"></a>
<a id="35-demo-preparation"></a>

**Ask the board about a camera image.** The Bare metal chatbot uses a language model for text and a vision encoder to interpret the picture. The FPGA loads both files over Ethernet. Use the prebuilt SmolVLM2-256M files from the [VLM_SUPPORT release on GitHub](https://github.com/ztachip/ztachip/releases/tag/VLM_SUPPORT).

**Download both files** to `~/Downloads` on Ubuntu. Keep the names and capitalization exactly as shown. You can also find these links under **Assets** on the release page.

<div class="downloads">
<a href="https://github.com/ztachip/ztachip/releases/download/VLM_SUPPORT/TEXT_ZTA.ZUF"><strong>TEXT_ZTA.ZUF</strong><span>Language model (LLM) and tokenizer</span><small>121,099,489 bytes</small></a>
<a href="https://github.com/ztachip/ztachip/releases/download/VLM_SUPPORT/VISION_ZTA_Z.ZUF"><strong>VISION_ZTA_Z.ZUF</strong><span>Vision encoder and projector for the VLM</span><small>105,502,337 bytes</small></a>
</div>

<details>
<summary>Download both files from Ubuntu Terminal instead</summary>

```bash
mkdir -p ~/Downloads
cd ~/Downloads
release=https://github.com/ztachip/ztachip/releases/download/VLM_SUPPORT
curl -fLO "$release/TEXT_ZTA.ZUF"
curl -fLO "$release/VISION_ZTA_Z.ZUF"
```

</details>

<details>
<summary>Verify the downloads or use a local model checkpoint</summary>

Run this check on Ubuntu. Both filenames should report `OK`. If either fails, download that file again before starting TFTP.

```bash
cd ~/Downloads
sha256sum -c <<'ZUF'
e1f83c78d6ea15be695d6ca4af1de8f10d7f127a1ae6fbb40b96df185c5b1d44  TEXT_ZTA.ZUF
4db3efdb5718723a9892661557a77899a36d8268f767b2c13586032523cda66c  VISION_ZTA_Z.ZUF
ZUF
```

To build the files yourself from SmolVLM2-256M, follow the [ZUF generator instructions](../SW/apps/llm/models/README.md). Use `--target zta` and `--verify-known` for the reference model. Copy the two ZUF outputs from `SW/apps/llm/models/generated/` to `~/Downloads`.

</details>

### Start the TFTP server

The Arty uses **USB** to load the program and **Ethernet** to fetch the two model files from a TFTP file server. Leave both cables connected during the chatbot demo.

#### 1. Set the computer’s Ethernet address

Connect the Arty directly to a dedicated wired port on your computer. In Ubuntu, open **Settings → Network** and click the gear beside **Wired**. Open **IPv4**. Select **Manual**, enter the address and netmask below, leave the gateway blank and apply. Reconnect the wired interface.

| Device | IPv4 address | How to set it |
| --- | --- | --- |
| TFTP computer | `10.10.10.10` | Netmask `255.255.255.0` (prefix `/24`) |
| Arty A7 | `10.10.10.99` | Already set by the demo firmware |

<details>
<summary>Using Windows with an Ubuntu VM or an existing TFTP server?</summary>

Choose **one** computer to serve the files.

- **Ubuntu guest** — bridge a network adapter to the physical Ethernet port. Assign `10.10.10.10` inside Ubuntu and continue below.
- **Windows host** — assign `10.10.10.10` to the Windows Ethernet port. Bind your TFTP server to that address and place both files directly in its download folder. Keep the Digilent USB device attached to Ubuntu for VS Code.

If a server is already running, skip the Ubuntu server commands. Allow TFTP on the private link and use a server that supports large file transfers with block number rollover.

</details>

#### 2. Put both files in the server’s root folder

On Ubuntu, run these commands once with internet access. The server will expose only the files in `/srv/tftp/ztachip`.

```bash
sudo apt install dnsmasq-base
sudo install -d -m 755 /srv/tftp/ztachip
cd ~/Downloads
sudo install -m 644 TEXT_ZTA.ZUF VISION_ZTA_Z.ZUF /srv/tftp/ztachip/
ls -l /srv/tftp/ztachip
```

Check that both filenames and sizes match the [downloads](#download-the-zuf-files). The board requests these names directly, with no subfolder.

#### 3. Start the server before running the chatbot

Find the interface with address `10.10.10.10/24`. Its name appears in the first column.

```bash
ip -br -4 address
```

Replace `enp3s0` in the first line with that interface name. Run this block each time you need to start the server.

```bash
IFACE=enp3s0
sudo dnsmasq --keep-in-foreground --conf-file=/dev/null --port=0 \
  --log-facility=- --bind-interfaces --interface="$IFACE" \
  --enable-tftp="$IFACE" --tftp-root=/srv/tftp/ztachip
```

<div class="check">

**Leave this terminal open.** An idle server waits for the Arty. When you launch the chatbot, look for requests from `10.10.10.99`. Press `Ctrl+C` in this terminal when you’re finished with the server.

</div>

### Use the chatbot

<a id="38-run-the-program"></a>

Keep Ethernet connected and the [TFTP server](#start-the-tftp-server) running.

<div class="action">
<div><strong>1. Return to Bare metal</strong> Stop any active session. Select <strong>Bare metal</strong> and <strong>FPGA</strong> in <strong>Project</strong>.</div>
<img src="images/arty/config.png" width="265" alt="Bare metal on FPGA">
</div>

<div class="action">
<div><strong>2. Click Run Without Debugging</strong> The chatbot starts first. This time, the board should find both files on the server.</div>
<img src="images/arty/run.png" width="259" alt="Run Without Debugging">
</div>

Watch **ZTA Serial** for `Loading model file VISION_ZTA_Z.ZUF` and `Loading model file TEXT_ZTA.ZUF`. The transfer counters show progress. Wait for the blinking cursor on the VGA monitor.

<div class="action">
<div><strong>3. Ask a text question</strong> Click in <strong>ZTA Serial</strong> and type <code>What is a robot?</code>. Press <code>Enter</code> and read the answer on the monitor.</div>
<img src="images/arty/serial-tab.png" width="101" alt="ZTA Serial tab">
</div>

#### Ask about an image

Point the camera at an object. Type `$IMAGE` on a line by itself in ZTA Serial and press `Enter`.

Wait for **Ask something about the image** on the monitor. Enter `What do you see?` and press `Enter`.

<div class="note">

**Wait for the cursor before typing.** Any keystroke during image processing or answer generation cancels the operation. Follow-up questions reuse the captured image. Enter `$IMAGE` again to take a new picture.

</div>

<div class="action">
<div><strong>Return to the camera demo</strong> Press and release a user button to see the four views again. <a href="https://www.youtube.com/watch?v=032UpIU4tdA">Watch the demo video</a>.</div>
<img src="images/arty/buttons.png" width="96" alt="Arty user buttons">
</div>

## Help

### Troubleshooting

<details>
<summary>Ubuntu cannot find the board or reports LIBUSB_ERROR_ACCESS</summary>

If `lsusb -d 0403:6010` prints nothing, check board power and the USB **data** cable. In VirtualBox, select **Devices → USB** and attach the Digilent device to Ubuntu.

For `LIBUSB_ERROR_ACCESS`, run `sudo ./tools/openocd/setup-usb.sh` from `~/ztachip`. Reconnect USB or reattach the device to the guest. If the board lost power, wait for the **DONE** LED to light.

</details>

<details>
<summary>Test connection fails, or loading stops</summary>

Close Vivado’s hardware target and any manually started OpenOCD instance. A lit DONE LED confirms configuration but cannot identify the design. Confirm that the matching [ZTACHIP bitstream](Vivado.md) is loaded. In **JTAG**, select **Open last OpenOCD log**, then retry **Test connection**. If the processor no longer responds, power-cycle the board and reload the design as needed.

</details>

<details>
<summary>ZTA Serial is missing or there is no prompt</summary>

Wait for **Running**. Press `Ctrl+Shift+P` and select **ZTACHIP: Open Serial**. Close any other terminal using the board’s serial port. Check **JTAG → UART port** and choose **Auto** for a single Arty. The board uses 115200 baud, 8N1, no flow control. Only MicroPython shows `>>>`. Click inside the terminal and press `Enter`.

</details>

<details>
<summary>The monitor is blank or the edges do not move</summary>

Check the VGA input on the monitor. In MicroPython, confirm you sent the whole script using **Paste & Run**. The `>>>` prompt by itself does not start the camera. With power disconnected, [check the Pmod locations and camera wiring](#connect-the-board).

</details>

<details>
<summary>The chatbot skips to camera demos or reports “Could not load model file”</summary>

Check the [server terminal](#start-the-tftp-server). No requests usually means the wrong network interface, a blocked transfer or a disconnected cable. For a missing file, check that the two original filenames are directly in the TFTP root. For a transfer that always stops partway through, check large-file support.

The board first reads a short header, then requests the whole file. Some servers report that first request as aborted. Check that the full transfer follows and that the chatbot reaches its prompt.

</details>

#### Next time

Power on the Arty, [check the DONE LED](Vivado.md#check-startup) and run `code ~/ztachip` in Ubuntu Terminal. Start TFTP only if you’re using the chatbot. Choose the program in VS Code and click **Run Without Debugging**. VS Code builds any changed files first.

[MicroPython guide](../micropython/MicropythonUserGuide.md) · [AI-assisted application development](AI.md)
