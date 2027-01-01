"""Resolve GHDL's internal tri-state read buses for two-state simulation."""
from pathlib import Path
import re
import sys

# Internal buses in these modules have a single enabled source and Z on
# all inactive drivers. GHDL emits two consecutive assign statements per
# resolution node. Verilator can otherwise drop a driver across hierarchy.
# With inactive sources at zero this is a one-hot OR mux.
allowed = re.compile(r"(?:cell_\d+|falu_vector|timer|ztachip_\w+|soc_base)$")
assign = re.compile(r"^  assign (\w+) = (.+);$", re.M)
pair = re.compile(r"^  assign (\w+) = (\w+);\n  assign \1 = (\w+);$", re.M)

# With eight PCOREs, core.vhd generates two four-PCORE cells. The
# nine fields of the shared read port in cell.vhd are Z when the cell
# is not selected. Resolve only the paired cell outputs here. A blanket
# exception for core would hide a new multiple driver elsewhere.
cells = re.compile(r"^  assign (\w+) = (gen_cell_n1_cell_i_n\d+);\n"
                   r"  assign \1 = (gen_cell_n2_cell_i_n\d+);$", re.M)

def convert(module):
    name = module.split()[0]
    if name == "core":
        module = cells.sub(r"  assign \1 = \2 | \3;", module)
    if allowed.fullmatch(name):
        module = pair.sub(r"  assign \1 = \2 | \3;", module)
    names = [signal for signal, _ in assign.findall(module)]
    if len(set(names)) != len(names):
        sys.exit("Review unexpected multiply driven net in " + name)
    return re.sub(r"(\d+'b)[zZ]\b", r"\g<1>0", module)

source = Path(sys.argv[1]).read_text()
# The board UART relies on power-up initial values and ties reset high.
# With a two-state model the FIFO pointer flops must see the reset pulse.
# Connect only this simulation instance to the existing active-low reset.
source, count = re.subn(
    r"(\buart_\d+ uart_inst \(\s*\.clock_in\(clk_main\),\s*\.reset_in\()[^)]+",
    r"\g<1>clk_reset", source)
if count != 1:
    sys.exit("Expected one SoC UART with a reset input")
parts = re.split(r"(?m)^module ", source)
if len(parts) < 2 or "module soc_base" not in source:
    sys.exit("Expected a GHDL soc_base netlist")
Path(sys.argv[2]).write_text(parts[0]+"".join("module "+convert(m) for m in parts[1:]))
