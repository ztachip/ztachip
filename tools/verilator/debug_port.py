"""Connect the existing DebugPlugin to sim_top in a disposable build copy."""
from pathlib import Path
import sys

source = Path(sys.argv[1]).read_text()
# Verilator 4.028 lacks $urandom. The SpinalHDL synchronizer initializers
# only take the low bit, so the signedness of $random does not matter.
source = source.replace(" = $urandom;", " = $random;")
start = source.index("  BSCANE2 #(")
end = source.index("  initial begin", start)
if "SystemDebugger systemDebugger_1" not in source[start:end]:
    sys.exit("Unexpected VexRiscv debug wrapper")
source = source[:start] + """
  assign systemDebugger_1_io_mem_cmd_valid = sim_top.dbg_valid;
  assign systemDebugger_1_io_mem_cmd_payload_wr = sim_top.dbg_write;
  assign systemDebugger_1_io_mem_cmd_payload_address = {24'b0,sim_top.dbg_addr};
  assign systemDebugger_1_io_mem_cmd_payload_data = sim_top.dbg_data;
""" + source[end:]

# Overlay EBREAK at decode, leaving the TCM, DDR and instruction cache intact.
# Never replace a debug command injected while the processor is halted.
decode = "assign decode_INSTRUCTION = IBusCachedPlugin_iBusRsp_output_payload_rsp_inst;"
if source.count(decode) != 1:
    sys.exit("Unexpected VexRiscv decode stage")
source = source.replace(decode, """assign decode_INSTRUCTION =
    (sim_top.stop_here && !DebugPlugin_haltIt) ? 32'h00100073 :
    IBusCachedPlugin_iBusRsp_output_payload_rsp_inst;""")
Path(sys.argv[2]).write_text(source)
