# SPDX-License-Identifier: Apache-2.0
"""One source for the probe list, simulation-only ports and C++ metadata."""
from pathlib import Path
import re
import sys

Z = "dut.ztachip_inst."
D = Z + "dp_1_i.dp0_i.dp_fetch_1_i."
C = "dut.cpu_inst.system_cpu."


def signals():
    for net, width in (("araddr", 32), ("awaddr", 32), ("arlen", 8), ("awlen", 8),
                       ("arsize", 3), ("awsize", 3), ("arburst", 2), ("awburst", 2),
                       ("wstrb", 16), ("rdata", 128), ("wdata", 128),
                       ("rlast", 1), ("wlast", 1)):
        yield "axi." + net, width, "SDRAM_" + net
    for ch in ("ar", "r", "aw", "w", "b"):
        for pin in ("valid", "ready"):
            yield "axi." + ch + pin, 1, "SDRAM_" + ch + pin
    for direction, ch in (("read", "r"), ("write", "w")):
        yield "axi." + direction, 1, f"SDRAM_{ch}valid && SDRAM_{ch}ready"
    for name, pin in (("pcore.busy", "task_busy_in"), ("fpu.busy", "fpu_running_vm_in"),
                      ("pcore.read", "pcore_source_busy_r"), ("pcore.write", "sink_pcore_busy_r"),
                      ("sram.read", "sram_source_busy_r"), ("sram.write", "sink_sram_busy_r"),
                      ("pcore.launch", "task_launch_r")):
        yield name, 1, "|" + D + pin
        for vm in (0, 1):
            yield f"vm{vm}." + name, 1, D + pin + f"[{vm}]"
    yield "ddr.read", 1, D + "ddr_source_busy_r"
    yield "ddr.write", 1, D + "sink_ddr_busy_r"
    for alias, width, pin in (("count", 7, "wrusedw"), ("free", 7, "fifo_avail_r"),
                              ("full", 1, "full_out"), ("empty", 1, "empty_out"),
                              ("promote_r", 1, "promote_r"), ("refill_r", 1, "refill_r")):
        yield "dp.fifo." + alias, width, D + "fifo_i." + pin
    yield "cpu.pc", 32, "pc"
    yield "cpu.valid", 1, C + "decode_arbitration_isValid"
    yield "cpu.wb_pc", 32, C + "writeBack_PC"
    yield "cpu.retire", 1, C + "writeBack_arbitration_isFiring"
    yield "gpio.led", 4, "led"
    yield "gpio.button", 4, "buttons"
    yield "uart.rx", 1, "serial_rx"
    yield "uart.tx", 1, "serial_tx"
    # Optional named nets. Keep GHDL's transient net numbers out of saved setups.
    for line in Path(__file__).with_name("tap.probes").read_text().splitlines():
        fields = line.split("#", 1)[0].split()
        if not fields:
            continue
        if (len(fields) != 3 or not re.fullmatch(r"[A-Za-z][A-Za-z0-9_.]*", fields[0])
                or not fields[1].isdigit() or not 1 <= int(fields[1]) <= 128
                or not re.fullmatch(r"dut(?:\.[A-Za-z_]\w*)+(?:\[\d+\])?", fields[2])):
            raise SystemExit("Expected NAME WIDTH dut.instance.signal in tap.probes")
        yield fields[0], int(fields[1]), fields[2]


def generate(probes):
    header, assigns, words = [], [], 0
    for alias, width, pin in probes:
        header.append(f'    {{"{alias}", {width}, {words}}},')
        if pin.startswith("dut."):
            assigns.append(f'  initial if ($bits({pin}) != {width}) $fatal(1, "Probe width mismatch for {alias}");')
        assigns.append(f"  wire [{width-1}:0] tap_{words} = {pin};")
        for offset in range(0, width, 32):
            hi = min(width, offset+32) - 1
            assigns.append(f"  assign tap_bus[{words+offset//32}] = tap_{words}[{hi}:{offset}];")
        words += (width+31)//32
    # Physical memories use combinational selectors only. No clocks, CPU
    # instructions or DP commands are needed to inspect them.
    ports = [f"output [31:0] tap_bus [0:{words-1}]", "input [13:0] tap_addr",
             "output [31:0] tap_tcm", "output [127:0] tap_sram"]
    assigns.append("  assign tap_tcm = dut.tcm_i.ram_i.ram2_i.mem[tap_addr[11:0]];")
    banks = [Z + f"sram_i.sram_{i}_i.altsyncram_i.mem[tap_addr[9:0]]" for i in range(2)]
    assigns.append(f"  assign tap_sram = tap_addr[10] ? {banks[1]} : {banks[0]};")
    # The generated cell numbers can vary. Use the actual instances of
    # the current netlist instead of matching numbered temporary signals.
    rtl = Path("build/soc_sim.v").read_text()
    cores = []
    for cell, instance in re.findall(r"^  (cell_\d+) (\w+) \(", rtl, re.M):
        body = re.search(r"^module " + cell + r"\b.*?endmodule", rtl, re.S | re.M)[0]
        for core in re.findall(r"^  pcore_\d+_\d+ (\w+) \(", body, re.M):
            cores.append(Z + "core_i." + instance + "." + core)
    if not cores:
        raise SystemExit("No PCORE instances found. Check the GHDL hierarchy.")
    ports += [f"output [127:0] tap_local [0:{len(cores)-1}]",
              f"output [255:0] tap_acc [0:{len(cores)-1}]",
              f"output [127:0] tap_imu [0:{len(cores)-1}]"]
    for i, core in enumerate(cores):
        regs = core + ".register_bank_i.register_file_i"
        mem = ".ram3_i.ram2_i.mem[tap_addr[7:0]]"
        assigns.append(f"  assign tap_local[{i}] = tap_addr[8] ? {regs}2{mem} : {regs}{mem};")
        assigns.append(f"  assign tap_acc[{i}] = {core}.xregister_file_i.gen1_altsyncram_i.mem[tap_addr[7:0]][255:0];")
        bank = core + ".iregister_i.iregister_ram_i.gen_shallow_gen_byte_n"
        for b in range(16):
            assigns.append(f"  assign tap_imu[{i}][{8*b}+:8] = {bank}{b+1}_byte_i.ram.mem[tap_addr[4:0]];")
    top = Path("sim_top.sv").read_text()
    top = top.replace("\n);", ",\n  " + ",\n  ".join(ports) + "\n);", 1)
    top = top.replace("endmodule", "\n".join(assigns) + "\nendmodule")
    Path("build/tap_table.inc").write_text("\n".join(header) + "\n")
    Path("build/tap_top.sv").write_text(top)


if __name__ == "__main__":
    items = list(signals())
    if len(set(n for n, _, _ in items)) != len(items):
        raise SystemExit("Duplicate tap name")
    if "--generate" in sys.argv:
        generate(items)
    else:
        for name, width, path in items:
            if len(sys.argv) < 2 or sys.argv[1].lower() in name.lower():
                print(f"{name:26} {width:3} bits  {path}")
