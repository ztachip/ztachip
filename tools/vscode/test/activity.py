# SPDX-License-Identifier: Apache-2.0
"""Pass readable Activity test fixtures through the SDK, without a GDB process."""
import json
from pathlib import Path
import re
import runpy
import sys
from types import SimpleNamespace


class Command:
    def __init__(self, *args):
        pass


sys.modules["gdb"] = SimpleNamespace(Command=Command, COMMAND_USER=0, COMPLETE_NONE=0)
sdk = runpy.run_path(str(Path(__file__).resolve().parents[2] / "gdb/zta.py"))


def endpoint(text):
    unit, width, size = re.match(r"(\w+) V(\d+)\s*X(\d+)", text).groups()
    return ("PCORE", "SRAM", "DDR").index(unit) | ((int(width) - 1) << 2) | ((int(size) - 1) << 8)


def decode(trace):
    events, tags = [], {}
    for at, vm, event, *label in trace["rows"]:
        source = label[0] if label else ""
        tag = tags.setdefault(source, len(tags) + 1) if source else 0
        if event.startswith("Transfer"):
            src, dst = event.split(None, 1)[1].split(" -> ")
            unit, action = "Transfer", 1 | (endpoint(src) << 2) | (endpoint(dst) << 11) | (vm << 20)
        else:
            match = re.match(r"^(PCORE|SRAM|DDR|FPU)( read| write)? (.*)$", event)
            if not match:
                continue
            unit = match[1] + (match[2] or "")
            action = match[3]
        events.append((at, vm, unit, action, tag))
    end = trace.get("cycles", max((e[0] for e in events), default=0))
    maps = [({int(k): v for k, v in trace[name].items()} if name in trace else None)
            for name in ("firstWrites", "ends")]
    items = sdk["_activity_items"](events, {v: k for k, v in tags.items()}, end, *maps)
    trace.update(items=items, cycles=end, readLeadCycles=sdk["_READ_LEAD"])
    if trace.get("hz"):
        trace["microseconds"] = sdk["_time_scale"](items, end, trace["hz"])
    return trace


if __name__ == "__main__":
    json.dump(decode(json.load(sys.stdin)), sys.stdout)
