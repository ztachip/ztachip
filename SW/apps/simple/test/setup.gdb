set pagination off
set remotetimeout 120
source ../gdb/zta.py
python
from pathlib import Path
# Capture the entire benchmark without dropping any transfer/compute events.
# Only the verifier uses this compact mode. Reset restores all busy edges.
if (_trace_status(_target()) or 0) & ((1 << 11) | (1 << 14)):
    _direct_control(_target(), 4)
case_name = Path(gdb.current_progspace().filename).stem
gdb.execute("source ../../SW/apps/%s/test/timeline.py" % case_name)
gdb.execute("source ../../SW/apps/%s/test/check.py" % case_name)
end

tbreak *vector_add_done
tbreak *kernel_failed
define vector-add-check
  python check_vector_add()
end
document vector-add-check
At vector_add_done, check the HART order, AXI overlap and all INT16 sums.
end
