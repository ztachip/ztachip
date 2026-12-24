# Locate the first horizontal dispatch even when a source edit moves its line.
python
from pathlib import Path
sw = Path(gdb.current_progspace().filename).parents[1]
src = sw / "apps/resize/kernels/resize.m"
for line, text in enumerate(src.read_text().splitlines(), 1):
    if text.lstrip().startswith(">") and "EXE_LOCKSTEP" in text and "filterLen[0]" in text:
        gdb.execute("zta break resize.m:%d" % line)
        gdb.execute("enable once $bpnum")
        break
else:
    gdb.execute("tbreak kernel_resize_exe")
end
continue
zta where
zta status
zta log 8
echo \nUse continue to reach resize_done, then resize-check to compare both passes.\n
