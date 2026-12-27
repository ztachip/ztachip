[&#8592; Home](index.md)

# Build and program the Arty A7-100T

You only need to program the Arty once for a given hardware design. It loads ZTACHIP from flash at power-up. You can then switch between Bare metal and MicroPython in VS Code without rebuilding the FPGA.

## 1. Install Vivado

<a id="install-vivado"></a>

<a id="vivado-setup"></a>

Download [AMD Vivado](https://www.amd.com/en/support/downloads/adaptive-socs-and-fpgas.html). Select **Artix-7** device support and install the [USB cable drivers](https://docs.amd.com/r/en-US/ug973-vivado-release-notes-install-license/Installing-Cable-Drivers). Older Vivado releases call the free edition **WebPACK**.

Use the same ZTACHIP checkout as your application. The [project script](../HW/examples/GHRD/create_project.tcl) targets the **Arty A7-100T** (`xc7a100tcsg324-1`).

## 2. Create the project

<a id="create-the-project"></a>

**For an existing project**, check the updated files. If the project script and source list are unchanged, open `HW/examples/GHRD/ztachip.xpr` with the updated sources and continue to **Build the image**. If either changed, start with a clean copy of the updated `HW` folder.

For a new project, start Vivado. Open **Window → Tcl Console** if the console is hidden. Run the block for the computer running Vivado. Adjust the folder path to your checkout.

**Linux**

```tcl
cd [file normalize ~/ztachip/HW/examples/GHRD]
set argv linux
source create_project.tcl
```

**Windows**

If you installed ZTACHIP in an Ubuntu VM and run Vivado on Windows, copy the entire `HW` folder from that checkout to `C:\work\ztachip\HW` on the host. Check that `HW\examples\GHRD` contains [create_project.tcl](../HW/examples/GHRD/create_project.tcl) and [mig.prj](../HW/examples/GHRD/mig.prj).

```tcl
cd {C:/work/ztachip/HW/examples/GHRD}
set argv {}
source create_project.tcl
```

<div class="check">

**Look for `ztachip.xpr` in `HW/examples/GHRD`.** Open that file to resume work later. Run the script only once per project.

</div>

## 3. Build the image

<a id="build-the-image"></a>

<a id="fpga-image"></a>

**Before synthesis, enable the binary flash image.** With `ztachip.xpr` open, go to **Flow Navigator**. Under **Project Manager**, click **Settings**. Select **Project Settings → Bitstream**.

Under **Write Bitstream**, check `-bin_file` as shown below and click **OK**. Vivado will generate `main.bin` alongside `main.bit`. Use `main.bin` to program the Arty’s flash.

<div class="photo instruction">
<img src="images/arty/vivado-bin-file.png" width="652" data-focus="80 67" alt="Vivado Settings with Project Settings → Bitstream selected and -bin_file checked under Write Bitstream.">
</div>

<a id="1-run-synthesis"></a>

**Run synthesis.** In **Flow Navigator**, click **Run Synthesis** and confirm the launch.

<div class="photo instruction">
<img src="images/vivado_step1.bmp" width="225" alt="Run Synthesis in the Vivado Flow Navigator.">
</div>

<a id="2-run-implementation"></a>

**Run implementation.** When synthesis finishes, select **Run Implementation** and click **OK**.

<div class="photo instruction">
<img src="images/vivado_step2.bmp" width="305" alt="Synthesis Completed dialog with Run Implementation selected.">
</div>

<a id="3-generate-the-bitstream"></a>

**Generate the bitstream.** After implementation, check that timing constraints are met. Select **Generate Bitstream** and click **OK**.

<div class="photo instruction">
<img src="images/vivado_step3.bmp" width="336" alt="Implementation Completed dialog with Generate Bitstream selected.">
</div>

<a id="4-open-hardware-manager"></a>

**Open Hardware Manager.** When Vivado finishes generating the bitstream, select **Open Hardware Manager** and click **OK**.

<div class="photo instruction">
<img src="images/vivado_step4.bmp" width="376" alt="Bitstream Generation Completed dialog with Open Hardware Manager selected.">
</div>

<div class="check">

**Find the flash image.** Look for `HW/examples/GHRD/ztachip.runs/impl_1/main.bin`. If it’s missing, check `-bin_file` in **Bitstream** settings and run **Generate Bitstream** again.

</div>

## 4. Program the flash

<a id="program-the-flash"></a>

<div class="note">

**Programming replaces the existing flash image.** Keep the Arty powered and connected until programming and verification finish.

</div>

<a id="1-connect-the-arty"></a>

**Connect the Arty.** Connect the **PROG/UART** port to your computer with a Micro-USB data cable. Close any active OpenOCD session. If Vivado runs on the Windows host, release the Digilent USB device from the virtual machine.

Click **Open target → Auto Connect**. Look for `xc7a100t` in the hardware device list.

<div class="photo instruction">
<img src="images/vivado_step5.bmp" width="370" alt="Open target link in Hardware Manager.">
</div>

<a id="2-select-the-flash-memory"></a>

**Select the flash memory.** Right-click the FPGA and choose **Add Configuration Memory Device**. Select the flash part fitted to your board and click **OK**.

Check the chip marking on your board. The Arty comes with different flash parts, including `S25FL127S` and `S25FL128S`. The screenshot shows one example.

<div class="photo instruction">
<img src="images/vivado_step5_1.bmp" width="475" alt="Add Configuration Memory Device dialog with an example 128 Mbit flash part highlighted.">
</div>

<a id="3-program-and-verify"></a>

**Program and verify.** Accept the prompt to program the memory. If the prompt doesn’t appear, right-click the flash device and choose **Program Configuration Memory Device**.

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
