tbreak *kernel_passed
continue
python
if int(gdb.parse_and_eval("$pc")) != int(gdb.parse_and_eval("(unsigned int)kernel_passed")):
    for name in ("kernel_current", "kernel_error_index", "kernel_expected", "kernel_actual"):
        gdb.execute("print " + name)
    raise gdb.GdbError("FAIL before completing the selected tests")
print("PASS %s, one complete iteration" % gdb.current_progspace().filename.rsplit("/", 1)[-1][:-4])
end
detach
