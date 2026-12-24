# SPDX-License-Identifier: Apache-2.0
"""GDB-side controls for the simulator. Loaded after the common zta commands."""
import gdb

# A standalone test may omit setup.gdb and still use simulator commands.
try:
    gdb.execute("help zta", to_string=True)
except gdb.error:
    gdb.execute("source ../gdb/zta.py")


class _TapCommand(gdb.Command):
    def __init__(self, name, doc):
        self.__doc__ = doc
        self.name = name
        super().__init__("zta " + name, gdb.COMMAND_USER)

    def invoke(self, arg, from_tty):
        self.dont_repeat()
        if any(ord(c) < 32 or ord(c) > 126 for c in arg) or len(arg) > 512:
            raise gdb.GdbError("Expected a single line of printable ASCII.")
        result = gdb.execute(("monitor tap " + self.name + " " + arg).rstrip(), to_string=True)
        if result.startswith("error "):
            raise gdb.GdbError(result[6:].strip())
        gdb.write(result)
        if self.name == "cycle":
            gdb.execute("continue")


_TapCommand("signals", "zta signals [FILTER]   List compiled simulator probes and their widths.")
_TapCommand("signal", "zta signal NAME [NAME ...]   Sample probes at the current GDB stop.")
_TapCommand("triggers", "zta triggers   List pending one-shot triggers.")
_TapCommand("trigger", """zta trigger EXPR | clear
Arm a one-shot trigger or remove all triggers. Examples include rising axi.rvalid,
change dp.fifo.count and axi.rvalid && !axi.rready. Use continue to run.
On a hit, use python3 tools/verilator/tap.py in another terminal to inspect and resume.""")
_TapCommand("cycle", """zta cycle [N]   Continue to a Signal Tap hold after N run cycles (default 1).
While frozen, use cycle N in the separate tap.py console.""")
