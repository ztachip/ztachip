[&#8592; Home](index.md)

# Build and program the Arty A7-100T

Use Vivado to build the ZTACHIP hardware design and save it in the board’s flash memory. The Arty loads the design each time you power it on. You can then switch between Bare metal and MicroPython in VS Code without rebuilding the FPGA.

<div class="quick">

**Already programmed the board?** [Open the ZTACHIP panel](GettingStarted.md#3-open-the-ztachip-panel) or [run the camera demo](GettingStarted.md#5-run-bare-metal).

</div>

## 1. Install Vivado

<a id="install-vivado"></a>

<a id="vivado-setup"></a>

Download [AMD Vivado](https://www.amd.com/en/support/downloads/adaptive-socs-and-fpgas.html). Select **Artix-7** device support and install the [USB cable drivers](https://docs.amd.com/r/en-US/ug973-vivado-release-notes-install-license/Installing-Cable-Drivers). Older Vivado releases call the free edition **WebPACK**.

Use the [ZTACHIP checkout](GettingStarted.md#2-install-the-tools) that you’ll use to build the application. The [project script](../HW/examples/GHRD/create_project.tcl) targets the **Arty A7-100T** (`xc7a100tcsg324-1`).

## 2. Create the project

<a id="create-the-project"></a>

Open **Tcl Console** in Vivado. Run the block for the computer running Vivado. Adjust the first line if you saved the repository elsewhere.

**Linux**

```tcl
cd [file normalize ~/ztachip/HW/examples/GHRD]
set argv linux
source create_project.tcl
```

**Windows**

```tcl
cd {C:/work/ztachip/HW/examples/GHRD}
set argv {}
source create_project.tcl
```

<div class="check">

**Look for `ztachip.xpr` in `HW/examples/GHRD`.** Open that file to resume work later. You only need to run the script once.

</div>

## 3. Build the image

<a id="build-the-image"></a>

<a id="fpga-image"></a>

Open `ztachip.xpr` if the project is closed. In **Project Settings → Bitstream**, enable **-bin** so Vivado creates the file you’ll write to flash.

<a id="1-run-synthesis"></a>

**Step 1. Run synthesis.** In **Flow Navigator**, click **Run Synthesis** and confirm the launch.

<div class="photo instruction">
<img src="images/vivado_step1.bmp" width="225" alt="Run Synthesis in the Vivado Flow Navigator.">
</div>

<a id="2-run-implementation"></a>

**Step 2. Run implementation.** When synthesis finishes, select **Run Implementation** and click **OK**.

<div class="photo instruction">
<img src="images/vivado_step2.bmp" width="305" alt="Synthesis Completed dialog with Run Implementation selected.">
</div>

<a id="3-generate-the-bitstream"></a>

**Step 3. Generate the bitstream.** After implementation, check that timing constraints are met. Select **Generate Bitstream** and click **OK**.

<div class="photo instruction">
<img src="images/vivado_step3.bmp" width="336" alt="Implementation Completed dialog with Generate Bitstream selected.">
</div>

<a id="4-open-hardware-manager"></a>

**Step 4. Open Hardware Manager.** When Vivado finishes generating the bitstream, select **Open Hardware Manager** and click **OK**.

<div class="photo instruction">
<img src="images/vivado_step4.bmp" width="376" alt="Bitstream Generation Completed dialog with Open Hardware Manager selected.">
</div>

<div class="check">

**Find the flash image.** Look for `HW/examples/GHRD/ztachip.runs/impl_1/main.bin`. If it’s missing, enable **-bin** under **Project Settings → Bitstream** and repeat step 3.

</div>

## 4. Program the flash

<a id="program-the-flash"></a>

<div class="note">

**Programming replaces the existing flash image.** Keep the Arty powered and connected until programming and verification finish.

</div>

<a id="1-connect-the-arty"></a>

**Step 1. Connect the Arty.** Connect the **PROG/UART** port to your computer with a Micro-USB data cable. Close any active OpenOCD session. If Vivado runs on the Windows host, release the Digilent USB device from the virtual machine.

Click **Open target → Auto Connect**. Look for `xc7a100t` in the hardware device list.

<div class="photo instruction">
<img src="images/vivado_step5.bmp" width="370" alt="Open target link in Hardware Manager.">
</div>

<a id="2-select-the-flash-memory"></a>

**Step 2. Select the flash memory.** Right-click the FPGA and choose **Add Configuration Memory Device**. Select the flash part fitted to your board and click **OK**.

The screenshot shows one example. Check the part marking on your board against the [Digilent Arty A7 reference manual](https://digilent.com/reference/programmable-logic/arty-a7/reference-manual) if you’re unsure which part to select.

<div class="photo instruction">
<img src="images/vivado_step5_1.bmp" width="475" alt="Add Configuration Memory Device dialog with an example 128 Mbit flash part highlighted.">
</div>

<a id="3-program-and-verify"></a>

**Step 3. Program and verify.** Accept the prompt to program the memory. If the prompt doesn’t appear, right-click the flash device and choose **Program Configuration Memory Device**.

For **Configuration file**, select `main.bin` from `ztachip.runs/impl_1`. Enable **Erase**, **Program** and **Verify**, then click **OK**. Wait for Vivado to report success.

<div class="photo instruction">
<img src="images/vivado_step7.bmp" width="546" alt="Program Configuration Memory Device in the flash device context menu.">
</div>

## 5. Check startup

<a id="check-startup"></a>

Close the hardware target in Vivado. Power off the Arty, fit the **JP1** mode jumper for **QSPI** boot and power the board back on.

<div class="check">

**Look for the DONE LED.** It lights when the FPGA loads its design. The VGA monitor can stay blank until you start an application.

</div>

Leave USB connected. If you use VirtualBox, attach the Digilent USB device to Ubuntu. In VS Code, click the ![Z chip](images/arty/chip.png) [ZTACHIP icon](GettingStarted.md#3-open-the-ztachip-panel).

Run the camera demo with [Bare metal](GettingStarted.md#5-run-bare-metal) or [MicroPython](GettingStarted.md#6-run-micropython).
