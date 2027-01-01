# SPDX-License-Identifier: Apache-2.0
"""GDB checks for the standalone vector add. Run after sourcing tools/gdb/zta.py."""
import csv
import json
from pathlib import Path
import struct

import gdb


def longest_run(cycles):
    """Longest interval with one accepted beat on every clock."""
    best = run = 0
    previous = None
    for cycle in sorted(cycles):
        run = run + 1 if previous == cycle - 1 else 1
        best = max(best, run)
        previous = cycle
    return best


def pcore_runs():
    # Use the same snapshot and source tags as 'zta log'. The hardware clock
    # is 17 bits. Align its first timestamp to the AXI clock at reset release.
    target = _target()
    flags = _trace_status(target)
    if flags & _WRAPPED:
        raise gdb.GdbError("Trace wrapped. Reduce BLOCKS_PER_HART and rerun.")
    snapshot = _read_snapshot(target, flags, _LOG_LIMIT)
    if not snapshot:
        raise gdb.GdbError("No PCORE trace.")
    entries, previous, _ = snapshot
    if flags & (1 << 14):
        starts = _first_writes(entries)
        issues = [cycle for cycle, entry in _cycles(entries) if entry[0] & 3 == 1]
        if not issues or set(issues) != set(starts) or any(starts[t] <= t for t in issues):
            raise gdb.GdbError("Missing or out-of-order first DP write.")
        print("DP transfers   %d first writes verified" % len(starts))
    elif flags & (1 << 11):
        pairs = _transfer_ends(entries)
        issues = [cycle for cycle, entry in _cycles(entries) if entry[0] & 3 == 1]
        if not issues or len(pairs) != len(issues) or any(
                read is None or not cycle <= read <= write for cycle, (read, write) in pairs.items()):
            raise gdb.GdbError("Missing or out-of-order DP completion marker.")
        print("DP transfers   %d read/write endpoint pairs verified" % len(pairs))
    origin = entries[0][1] >> 15
    labels = _snapshot_labels()
    turns = []
    started = {}
    compute = [set(), set()]
    for cycle, vm, event, tag in _timeline(entries, previous):
        if not labels.get(tag, "").startswith("vector_add.m:"):
            continue
        if event == "PCORE started":
            turns.append(vm)
            started[vm] = cycle
        elif event == "PCORE ended":
            for tick in range(started.pop(vm), cycle):
                compute[vm].add((origin + tick) % (1 << 17))
    return turns, compute


def check_axi(path, compute):
    # Only count the two input arrays and the output array. Ignore instruction
    # fetches, program loading, stack traffic and accesses by the debugger.
    block_bytes = 2 * int(gdb.parse_and_eval("BLOCK_SIZE"))
    vectors = [gdb.parse_and_eval("data." + name) for name in "xyz"]
    size = vectors[0].type.sizeof
    bases = [int(v.address) for v in vectors]
    read, write = set(), set()
    by_hart = [{"R": set(), "W": set()} for _ in range(2)]
    seen = set()
    with path.open() as stream:
        for row in csv.DictReader(stream):
            addr, cycle = int(row["address"]), int(row["cycle"])
            for base, channel in zip(bases, "RRW"):
                if base <= addr < base + size:
                    if (row["channel"] != channel or int(row["strobe"]) != 0xffff
                            or addr % 16 or addr in seen or cycle in (read if channel == "R" else write)):
                        raise gdb.GdbError("Unexpected AXI beat at 0x%x" % addr)
                    seen.add(addr)
                    (read if channel == "R" else write).add(cycle)
                    hart = ((addr - base) // block_bytes) % 2
                    by_hart[hart][channel].add(cycle)
                    break
    if len(read) * 16 != 2 * size or len(write) * 16 != size:
        raise gdb.GdbError("Incomplete AXI trace for x, y or z.")

    active = read | write
    span = max(active) - min(active) + 1
    if span >= (1 << 17):
        raise gdb.GdbError("AXI window exceeds the PCORE timer period.")
    print("AXI vector data   %d/%d cycles (%.1f%% active)" %
          (len(active), span, 100 * len(active) / span))
    print("AXI read %.1f%%   write %.1f%%   simultaneous %.1f%%" %
          (100 * len(read) / span, 100 * len(write) / span, 100 * len(read & write) / span))
    print("Longest full-rate AXI runs   read %d   write %d   both %d cycles" %
          (longest_run(read), longest_run(write), longest_run(read & write)))
    # One read and one write can both transfer 16 bytes on the same clock.
    # The lower bound for this kernel is set by the busier channel.
    settings = json.loads(Path(str(path) + ".json").read_text())
    mhz = settings["soc_mhz"]
    payload = 16 * (len(read) + len(write))
    rate = payload * mhz / (1000 * span)
    efficiency = 100 * max(len(read), len(write)) / span
    print("AXI vector payload   %d bytes   %.2f GB/s at %.10g MHz" % (payload, rate, mhz))
    print("Vector-add efficiency   %.1f%% of the ideal 2-read, 1-write rate" % efficiency)
    for hart in (0, 1):
        peer = by_hart[1 - hart]
        overlap = compute[hart] & {c % (1 << 17) for c in peer["R"] | peer["W"]}
        print("HART %d compute with HART %d AXI data   %d/%d cycles" %
              (hart, 1 - hart, len(overlap), len(compute[hart])))
        if not overlap:
            raise gdb.GdbError("No compute and transfer overlap on HART %d" % hart)
    # Translate the wrapping PCORE timestamp into the AXI vector window.
    first = min(active)
    rows = []
    for hart in (0, 1):
        pc = {(c - first) % (1 << 17) for c in compute[hart]}
        if not pc or max(pc) >= span:
            raise gdb.GdbError("PCORE execution outside the measured AXI window.")
        rows.append((pc, {c-first for c in by_hart[hart]["R"]},
                         {c-first for c in by_hart[hart]["W"]}))
    svg = path.with_name("axi-x%d.svg" % settings["ddr_width"])
    vector_timeline(svg, rows, span, settings, rate)
    print("Timeline   %s" % svg)


def check_vector_add():
    if gdb.selected_frame().name() != "vector_add_done":
        raise gdb.GdbError("Continue to vector_add_done before checking.")
    elf = Path(gdb.current_progspace().filename)
    turns, compute = pcore_runs()
    print("PCORE starts by HART (VM)   " + " ".join(map(str, turns)))
    if turns != [0, 1] * int(gdb.parse_and_eval("BLOCKS_PER_HART")):
        raise gdb.GdbError("FAIL expected alternating HARTs starting at 0.")
    check_axi(elf.parents[1] / "axi.csv", compute)

    # Recreate the two inputs from test.cpp on the host. Only read z over GDB.
    buf = gdb.parse_and_eval("data.z")
    count = buf.type.sizeof // 2
    result = gdb.selected_inferior().read_memory(int(buf.address), buf.type.sizeof)
    for i, (z,) in enumerate(struct.iter_unpack("<h", result)):
        x = i - count // 2
        y = (i % 7 - 3) * 1000
        if z != x + y:
            raise gdb.GdbError("FAIL z[%d] expected %d + (%d) = %d, got %d" %
                               (i, x, y, x + y, z))
    print("PASS %s, %d INT16 sums checked" % (elf.stem, count))
