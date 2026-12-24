# Headless HAL test without a video host.
set pagination off
set remotetimeout 120
source ../gdb/zta.py
tbreak *hal_test_done
continue
python
if int(gdb.parse_and_eval("$pc")) != int(gdb.parse_and_eval("(unsigned int) hal_test_done")):
    raise gdb.GdbError("HAL test stopped before completion")
devices = int(gdb.parse_and_eval("hal_test_devices"))
rc = int(gdb.parse_and_eval("hal_test_result"))
if devices != 0x2c or rc:
    raise gdb.GdbError("HAL test failed, devices=0x%x, check=%d" % (devices, rc))
print("PASS Verilator HAL, LEDs, pushbutton and UART only, shared memory and job queue ready")
end
zta status
detach
