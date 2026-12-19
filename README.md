# ztachip GHRD timing candidate

For the routed Vivado 2020.2 report of 17 December 2026, XC7A100T-CSG324-1, main clock 125 MHz, double clock 250 MHz. Source baseline is ztachip/ztachip master at ed2f2d2e80dbbcdf0b836eece77241a3a34da4af. This is a proposed RTL and constraint change. It has not been placed, routed or tested on the board.

## Apply and measure

1. Start with the working GHDL-compatible tree that produced your current design. Keep your existing package, DDR and FPU fixes. The GitHub baseline alone gave a locally static choice error in alu.vhd with GHDL 5.0.1. Those earlier compatibility changes are outside this timing patch.
2. From the ztachip root apply the patch, or copy the six files under HW into their corresponding folders. Use one method. If you have other local edits, use the patch so a conflict is visible. The three files in HW/src/pcore must be applied together because the internal PACK32 page bits changed. The RAM phase change in HW/src/util/ram2r1w.vhd is independent. You can leave it out for a comparison run.
3. Regenerate soc.v with your usual GHDL flow. The GHRD Verilog project reads tools/ghdl/soc.v. Check that Vivado uses the updated file and main.xdc. The repository conversion script deletes existing .v files in its working folder. Preserve any unrelated files first.
4. Run synthesis and implementation through routing with the same settings as the baseline. Open the new implemented design. In the Vivado Tcl console, source the included report script using its actual path. It creates a time-stamped directory under the Vivado working directory.
5. Check the clock report, setup and hold for each direction, unconstrained endpoints, and resource use. Compare setup_to_fpu.rpt even if the worst path has moved. On hardware, exercise scalar and vector arithmetic, both VM pages, PACK32 transfers, template save/restore, TCM and FPU regressions.

Example commands for a folder named zta-timing next to the repository

```sh
git apply --check ../zta-timing/ztachip-timing.patch
git apply ../zta-timing/ztachip-timing.patch
```

Example Tcl command after opening the routed design

```tcl
source {C:/work/zta-timing/report_ztachip.tcl}
```

The script expects the Clocking Wizard pin names in the supplied GHRD run. It writes the global reports before checking for one 100 MHz root and one aligned 125 MHz and 250 MHz output each. If that check fails, inspect clocks.rpt and the XDC processing order. For a changed hierarchy, update the two BUFG pin names in the script. Keep the 125 and 250 MHz clocks timed together.

## What the reports show

| Check | Reported result | Change or follow-up |
| --- | --- | --- |
| Setup | WNS −1.853 ns, TNS −2698.287 ns, 8,185 endpoints | Worst same-clock PCORE path took 9.620 ns with 7.832 ns of routing. The scalar lane selection now uses registered one-hot control at the same pipeline stage. |
| 125 to 250 MHz setup | −1.288 ns | PCORE now qualifies the low-pair PACK32 read by VM before the address register. ALU reads still have priority. This encoding uses the present eight-lane, three-bit vector index. |
| 125 to 250 MHz hold | WHS −0.242 ns, THS −0.978 ns, 9 endpoints | The reported worst address path uses the raw main clock as data. Two toggle registers now select the RAM slot for address and write enable. The existing read latch remains. Recheck both setup and hold on the new 1x-to-2x paths, including the toggle registers. The shared RAM also serves TCM. |
| 250 to 125 MHz setup | −0.927 ns | The 16 by 834-bit DP template RAM now uses a registered address and asynchronous distributed read at 125 MHz. The original split-word instance used 1,259 LUTs and six RAMB36 blocks. Check actual mapping and fanout after synthesis. |
| FPU read hazard | −1.507 ns | The instruction to conflict_r path through the address selection and hazard comparators still needs to be checked. FPU control, SRAM scheduling and stall latency are unchanged. |
| Clocks | 71,501 pins with multiple clocks | Use the same primary name sys_clock on E3 without -add. The duplicate names explain repeated paths. Same-clock setup violations were also present. |

The design used 58,335 out of 63,400 LUTs and 129 out of 135 block RAM tiles by capacity. The 50-path report has only ten distinct start and end pairs. The new script requests a single worst path per endpoint for each pair of clocks. Group counts overlap and should not be added.

The input report also has 239 unclocked pins under CAMERA_PCLK and 43 under the BSCAN TCK, 1,091 unconstrained internal endpoints, 24 inputs without input delay and 31 outputs without output delay. Review the actual camera, debug and board timing requirements and clock crossings before sign-off. No false paths, multicycle paths or asynchronous clock groups were added.

## Verification and limitations

- GHDL 5.0.1 elaborated soc_base with the earlier compatibility changes and external components left for Vivado. Only individual blocks were translated for the checks. The archive does not replace soc.v.
- Original and revised VHDL register-bank outputs matched for 10,001 randomized cycles after both pages were initialized. This included 5,007 ALU reads and 2,570 PACK32 requests. Icarus Verilog replay of the GHDL register-bank translation matched the original VHDL outputs on those cycles with a behavioral byte-enable RAM.
- All 64 combinations of read enable, VM, data type and flow passed at the translated PCORE descriptor logic with those inputs driven directly.
- The VHDL shallow template store matched the old double-rate store at main-clock sampling points for 10,501 reads, including 2,370 same-address writes, using the repository simulation RAM. A forced-port test in the translated DP block matched a reference array for 10,000 cycles, including 2,754 collisions. GHDL warned about the RAM attribute but preserved ram_style="distributed" in the emitted block. Confirm inference with your installed version.
- The new template store returns the newly written word on a same-address read. This matches the VHDL model. The prior Xilinx XPM wrapper requested no_change. Do not assume identical FPGA collision behavior. Check immediate save/restore of the same template on the board.
- The RAM slot logic relies on aligned rising edges at the specified 2:1 ratio. Zero-delay simulations cannot verify physical skew. Vivado timing, Xilinx primitive simulations, a full application run and board checks are outstanding. Tcl control flow was checked with mock commands only.
