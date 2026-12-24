set pagination off
set remotetimeout 30
source ../gdb/zta.py
python assert int(gdb.parse_and_eval('$pc')) == 0
stepi
python assert int(gdb.parse_and_eval('$pc')) == 4 and int(gdb.parse_and_eval('$t0')) == 0x4000
break probe
continue
python assert int(gdb.parse_and_eval('$pc')) == 0x4000
stepi
python assert int(gdb.parse_and_eval('$s1')) == 0x10000
set $t1 = 0x12345abc
set {unsigned int}0x20000 = 0x12345678
set {unsigned char}0x20001 = 0xab
python assert bytes(gdb.selected_inferior().read_memory(0x20000,4)) == bytes.fromhex("78ab3412")
python assert int(gdb.parse_and_eval('$t1')) == 0x12345abc
zta status
zta log off
python assert "stopped" in gdb.execute("zta status",to_string=True)
zta log on
python assert "recording" in gdb.execute("zta status",to_string=True)
python assert int(gdb.parse_and_eval('*(unsigned int*)0x80001c10')) == 0x5a510430
break passed
continue
python assert int(gdb.parse_and_eval('$pc')) == 0x4048
python assert int(gdb.parse_and_eval('$s5')) == 0x12345678
x/wx 0x10000
echo PASS GDB direct connection, step, break, registers, memory and zta commands\n
detach
