set pagination off
set remotetimeout 120
source ../gdb/zta.py
tbreak *resize_done
tbreak *kernel_failed

define resize-check
  python
from pathlib import Path
if int(gdb.parse_and_eval("$pc")) != int(gdb.parse_and_eval("(unsigned int) resize_done")):
    raise gdb.GdbError("Continue to resize_done before comparing the two passes.")
out = Path(gdb.current_progspace().filename).parent
expected = (out / "expected.bin").read_bytes()
offset = errors = 0
for name, label in [("resize_temp", "Horizontal"), ("resize_output", "Vertical")]:
    buf = gdb.parse_and_eval(name)
    width, size = buf.type.target().sizeof, buf.type.sizeof
    actual = bytes(gdb.selected_inferior().read_memory(int(buf.address), size))
    reference = expected[offset:offset+size]
    if len(reference) != size:
        raise gdb.GdbError("Truncated reference data. Rebuild the test.")
    offset += size
    count = 0
    for i, (a, b) in enumerate(zip(actual, reference)):
        if a != b:
            if count == 0:
                print("%s first mismatch at x=%d y=%d, expected %d, got %d" %
                      (label, i % width, i // width, b, a))
            count += 1
    print("%s %dx%d, %d of %d pixels match" %
          (label, width, size // width, size - count, size))
    errors += count
if len(expected) != offset:
    raise gdb.GdbError("Unexpected reference data size. Rebuild the test.")
if errors:
    raise gdb.GdbError("FAIL %s, %d pixel mismatch%s across both passes" %
                       (out.parent.name, errors, "es" if errors != 1 else ""))
print("PASS %s, %d pixels checked against the PC reference" % (out.parent.name, offset))
  end
end
document resize-check
Compare the horizontal and final DDR images with the PC reference at resize_done.
end
