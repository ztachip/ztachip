# SPDX-License-Identifier: Apache-2.0
"""Run in a fresh GDB with -nx -batch -x tools/gdb/test_zta.py, optionally with a debug ELF."""

from collections import deque
import importlib.util
import json
from pathlib import Path
from tempfile import TemporaryDirectory

import gdb


class FakeDevice:
    """A FIFO pop latches the second word until the next pop."""

    def __init__(self):
        self.flags = None
        self.free = 127
        self.queue = deque()
        self.pending = None
        self.writes = []

    def read_memory(self, address, size):
        assert size == 4
        if address == 0x80001c04:
            value = self.free if self.flags is None else self.flags | len(self.queue)
            return value.to_bytes(4, "little")
        if address in (0x80000604, 0x80000608, 0x8000060c):
            assert self.pending is None
            return self.tags[(address - 0x80000604) // 4].to_bytes(4, "little")
        if address == 0x80001c00:
            value = self.free
        elif address == 0x80001800:
            value = 2
        elif address == 0x80000400:
            assert self.pending is None
            if self.queue:
                value, self.pending, *self.tags = self.queue.popleft()
            else:
                value = 0
        elif address == 0x80000600:
            assert self.pending is not None
            value, self.pending = self.pending, None
        else:
            raise AssertionError("Unexpected register read at 0x%x" % address)
        return value.to_bytes(4, "little")

    def write_memory(self, address, data):
        assert address == 0x80000a00 and len(data) == 4
        self.writes.append(int.from_bytes(data, "little"))


def run(command):
    return gdb.execute(command, to_string=True)


def reject(command, reason):
    try:
        run(command)
    except gdb.error as error:
        assert reason in str(error), error
    else:
        raise AssertionError(command + " should have failed")


def check_registers(zta):
    device = FakeDevice()
    device.queue.append((3, 123))
    original = zta._target
    zta._target = lambda: device
    try:
        status = run("zta status")
        assert "127/127" in status and "2 pending" in status
        assert len(device.queue) == 1 and not device.writes
        assert "Discarded 1 " in run("zta log clear")
        assert not device.queue and device.pending is None
        reject("zta log on extra", "LOG_ON")
        device.free = 3
        reject("zta log on", "backpressured")
        assert not device.writes
        device.free = 127
        run("zta log on")
        # Around the 17-bit wrap. PRINT has no timestamp. Transfer on VM1.
        device.queue.extend([
            (3, (131070 << 15) | 0x4000),
            (1 | (2 << 2) | (7 << 4) | (1 << 11) | (7 << 13) | (1 << 20),
             (131071 << 15) | (1 << 11)),
            (2 | (0x1234 << 2), 0x87654321),
            (3, (2 << 15) | (1 << 1)),
            (3, (10 << 15) | (1 << 12)),
            (3, (11 << 15) | 0x4000),
        ])
        run("zta log off")
        assert device.writes == [0x7a, 0x7b]
        trace = run("zta log")
        for text in ["1   1  Transfer  DDR V8 X1 -> SRAM V8 X1", "DDR read started",
                     "PRINT format@0x00001234 arg=0x87654321", "4   1  PCORE started",
                     "12   1  PCORE ended", "12   0  FPU started", "13   0  FPU ended"]:
            assert text in trace, trace
        assert "FIFO empty" in run("zta log")
        assert device.pending is None and not device.queue
        device.queue.extend([(3, 0)] * 128)
        assert "limit reached" in run("zta log clear")
        assert len(device.queue) == 1
        assert len(device.writes) == 2
    finally:
        zta._target = original


def check_ring(zta):
    device = FakeDevice()
    target, load_map = zta._target, zta._load_map
    zta._target = lambda: device
    try:
        device.flags = 0x5a320000
        reject("zta log on", "disabled")
        assert not device.writes
        device.flags |= 0x380  # enabled, recording, wrapped
        active = (1 << 13) | 1
        device.queue.extend([
            (3, (131071 << 15) | active, 0, 2, 3 << 16),
            (1, 1 << 15, 1, 2, 3 << 16),
            (1, 2 << 15, 65535, 0, 0),
        ])
        status = run("zta status")
        assert "3/127 records, recording" in status and "overwritten" in status
        reject("zta log 20", "FIFO preserved")
        reject("zta log", "still recording")
        reject("zta log clear", "still recording")
        device.flags &= ~0x100

        def broken(filename):
            raise ValueError("bad table")

        zta._load_map = broken
        reject("zta log", "FIFO preserved")
        assert len(device.queue) == 3 and not device.writes
        zta._load_map = lambda filename: {1: "vlm.m:760", 2: "vlm.m:765", 3: "vlm.m:137"}
        trace = run("zta log")
        assert "Ring wrapped" in trace and "Consumed 3 records" in trace, trace
        assert "PCORE active at first sample" in trace and "FPU active at first sample" in trace
        assert "2   0  PCORE ended" in trace and "2   1  FPU ended" in trace
        assert trace.count("vlm.m:765") == trace.count("vlm.m:137") == 2
        assert trace.index("vlm.m:760") < trace.index("tag 65535")
        assert not device.queue
        device.flags = 0x5a320200
        device.queue.extend([(3, 0)] * 127)
        assert "Discarded 127 log records" in run("zta log clear")
        assert not device.queue and "FIFO empty" in run("zta log")
    finally:
        zta._target, zta._load_map = target, load_map


class SnapshotDevice(FakeDevice):
    """Any attempt to pop the firmware FIFO or queue a command fails."""

    def __init__(self):
        super().__init__()
        self.flags = 0x5a330300
        self.taken = 0
        self.lost = False
        self.live_write = None

    def read_memory(self, address, size):
        assert size == 4
        if address == 0x80001c08:
            self.view = list(self.queue)
            self.taken += 1
            value = self.flags | len(self.view)
            if self.live_write:
                self.queue.append(self.live_write)
                self.live_write = None
        elif 0x80000404 <= address <= 0x800005fc:
            age = (address - 0x80000400) // 4
            value, *self.aux = self.view[-age]
            if self.lost:
                value = 0
        elif 0x80000610 <= address <= 0x8000061c:
            value = self.aux[(address - 0x80000610) // 4]
        else:
            assert address in (0x80001c00, 0x80001c04, 0x80001800), hex(address)
            return super().read_memory(address, size)
        return value.to_bytes(4, "little")

    def write_memory(self, address, data):
        assert address == 0x80001c0c and len(data) == 4
        command = int.from_bytes(data, "little")
        self.writes.append(command)
        if command == 0x5a330001:
            self.queue.clear()
            self.flags &= ~128
        elif command == 0x5a330002:
            self.flags |= 256
        else:
            assert command == 0x5a330003
            self.flags &= ~256


def check_completions(zta):
    # Interleaved HARTs share physical buses. Timestamps straddle wrap.
    def record(tick, src=None, dst=None, vm=0, ends=0, gap=False):
        word = 3 if src is None else 1 | src << 2 | dst << 11 | vm << 20
        return (word | ends << 21, ((131068 + tick) & 0x1ffff) << 15 | int(gap) << 14, 7, 0, 0)

    def pair(rows, flags=0xb00):
        entries = zta._SnapshotEntries(rows)
        entries.flags = flags
        return zta._transfer_ends(entries)

    # Simultaneous independent ends plus an issue in one timed word.
    rows = [record(0, 2, 0), record(2, 2, 0, 1), record(3, 0, 1),
            record(6, 1, 2, ends=0x11), record(8, ends=0x0a),
            record(9, ends=0x10), record(10, ends=0x04),
            record(11, ends=0x02), record(13, ends=0x20)]
    assert pair(rows) == {0: (4, 6), 2: (7, 9), 3: (4, 6), 6: (8, 11)}
    assert pair(rows[1:], 0xb80) == {0: (5, 7), 1: (2, 4), 4: (6, 9)}
    assert pair(rows, 0x300) == {}  # Legacy target.
    assert pair(rows, 0xf00) == {}  # Pending work.
    assert pair(rows, 0x1b00) == {}  # Broken marker invariant.
    assert pair(rows, 0xa00) == {}  # Paused.
    # A fill requires no matching read. An earlier read remains correctly paired.
    fill = [record(0, 2, 1), record(2, 2, 1, 1), record(4, ends=0x10),
            record(6, ends=0x08), record(8, ends=0x88)]
    assert pair(fill) == {0: (2, 4), 2: (None, 6)}
    assert pair([rows[0], record(1, gap=True)] + rows[1:]).get(0) is None
    assert pair([rows[0], (2, 100, 0, 0, 0)] + rows[1:]).get(0) is None
    assert pair([rows[0], record(3, ends=0x10)]) == {}
    assert pair([rows[0], record(1, ends=0x02)]) == {}


def check_first_writes(zta):
    def row(clock, dst=None, hart=0, markers=0, gap=False):
        word = 3 if dst is None else 1 | dst << 11 | hart << 20
        stamp = (131069 + clock) & 0x1ffff
        return (word | markers << 21, stamp << 15 | int(gap) << 14, 7, 0, 0)

    def decode(rows, flags=0x4300):
        entries = zta._SnapshotEntries(rows)
        entries.flags = flags
        return zta._first_writes(entries)

    # All five counters, rollover, simultaneous markers and another issue.
    rows = [row(0, 0), row(1, 0, 1), row(2, 1), row(3, 1, 1), row(4, 2),
            row(19, 2, 1, 0x1f), row(30, markers=16)]
    assert decode(rows) == {0: 15, 1: 15, 2: 15, 3: 15, 4: 15, 19: 26}
    assert decode(rows, 0xb00) == {}  # old end markers
    assert decode(rows, 0x300) == {}  # original busy snapshots
    # Cutting the LOG at any record must never shift a pulse onto a later issue.
    for i, start in enumerate([0, 1, 2, 3, 4, 19, 30]):
        assert decode(rows[i:]) == {t-start: a-start for t, a in decode(rows).items() if t >= start}
    assert decode([row(0, 2), row(8, 2, 1), row(20, markers=16)]) == {8: 16}
    assert decode([row(0, 0), row(10, 0), row(12, markers=1),
                   row(28, markers=1)]) == {0: 8, 10: 24}
    assert decode([row(0, 0), row(1, markers=1), row(18, markers=1)]) == {0: 14}
    for barrier in [row(3, gap=True), (2, 0, 0, 0, 0), (0, 0, 0, 0, 0)]:
        assert decode([row(0, 0), barrier, row(10, markers=1)]) == {}
    assert decode([row(0, 0), row(5, 1, gap=True), row(20, markers=5)]) == {5: 16}


def check_pending(zta):
    target, load_map = zta._target, zta._load_map
    device = SnapshotDevice()
    zta._target = lambda: device
    zta._load_map = lambda name: {}

    def report(args="--json"):
        # No labels, terminal headings or warnings before or after the JSON.
        output = run("zta profile pending " + args)
        assert len(output.splitlines()) == 1
        data = json.loads(output)
        assert data["schema"] == "zta.pending.v1"
        return data

    def row(at, vm=None, marker=0, state=0x844, tag=7170):
        # DDR V8 X2 -> PCORE V8 X1 across the 17-bit timer rollover.
        word = 3 if vm is None else 1 | vm << 20 | (2 | 7 << 2 | 256) << 2 | 7 << 13
        return (word | marker << 21, ((131070 + at) & 0x1ffff) << 15 | state, tag, 0, 0)

    try:
        for args in ("0", "128", "1 2", "bogus", "json --json"):
            reject("zta profile pending " + args, "Usage")
        assert "Usage" in report("--json 128")["error"]
        assert not device.taken
        device.flags |= zta._FIRST_WRITES
        empty = report()
        assert empty["window"]["records"] == 0 and empty["transfers"] == []
        assert empty["summary"]["total_cycles"] is None and empty["warnings"]
        device.flags |= zta._WRAPPED | zta._COMPACT
        device.queue.extend([row(0, 0), row(5, 1), row(12, marker=3), row(14, 0),
                             row(18, marker=1), row(21, 0), row(30, state=0)])
        taken = device.taken
        data = report("127 --json")
        assert device.taken == taken + 1
        assert data["window"]["wrapped"] and data["window"]["compact"]
        assert data["window"]["cycles"] == 30 and len(data["warnings"]) == 3
        assert data["first_writes"] and data["read_lead_cycles"] == 4
        assert data["summary"] == dict(count=4, measured=3, missing=1, min_cycles=0,
                                       max_cycles=8, avg_cycles=11/3, total_cycles=11)
        assert [g["total_cycles"] for g in data["groups"]] == [8, 3]
        first = data["groups"][0]
        assert first["avg_cycles"] == 4 and first["source"] == "tag 7170" and first["hart"] == 0
        assert first["log_id"] == 7170 and first["measured"] == 2 and first["missing"] == 1
        tx = data["transfers"]
        assert [t["pending_cycles"] for t in tx] == [8, 3, 0, None]
        assert [t["estimated_read_pending_cycles"] for t in tx] == [4, 0, 0, None]
        assert tx[0]["read_bus_bits"] == 128 and tx[0]["write_bus_bits"] == 64
        assert tx[0]["read_data_bits"] == 16 and tx[0]["write_data_bits"] == 8
        assert tx[0]["src"] == "DDR" and tx[0]["dst"] == "PCORE"
        assert tx[0]["first_write_cycle"] == 8 and tx[0]["estimated_first_read_cycle"] == 4
        assert tx[3]["first_write_cycle"] is None and tx[3]["estimated_first_read_cycle"] is None
        assert report("json") == data
        tail = report("--json 5")
        assert tail["window"]["records"] == 5 and tail["window"]["available"] == 7
        assert [t["pending_cycles"] for t in tail["transfers"]] == [0, None]
        assert "3 measured, 1 unknown" in run("zta profile pending")
        assert "first DP write 8, pending 8 cycles" in run("zta log")
        zta._load_map = lambda name: {7170: "vector_add.m:24"}
        device.flags &= ~zta._COMPACT
        taken = device.taken
        assert "3 measured, 1 unknown" in run("zta profile all")
        assert device.taken == taken + 1
        view = zta._activity_snapshot()
        assert view["microseconds"][8] == 8e6 / view["hz"] and view["engines"]
        for item, t in zip(view["items"], report()["transfers"]):
            assert item["src"] == t["source"] == "vector_add.m:24"
            read, write = item["bars"]
            assert write.get("pending", {}).get("cycles") == t["pending_cycles"]
            assert read.get("pending", {}).get("cycles") == t["estimated_read_pending_cycles"]
        # Early source idle rules out the read estimate. Write measurement survives.
        device.queue = deque([row(0, 0), row(1, state=4), row(21, marker=1, state=4)])
        tx = report()["transfers"][0]
        assert tx["pending_cycles"] == 17 and tx["estimated_read_pending_cycles"] is None
        for gap in ((2, 0, 0, 0, 0), row(3, state=1 << 14)):
            device.queue = deque([row(0, 0), gap, row(21, marker=1)])
            assert report()["summary"]["total_cycles"] is None
        # Both generations of pre-marker hardware, invalidated snapshot and legacy FIFO.
        for flag in (0, zta._COMPLETIONS):
            device.flags = 0x5a330300 | flag
            data = report()
            assert not data["first_writes"] and data["summary"]["missing"] == 1
            assert data["groups"][0]["total_cycles"] is None and data["warnings"]
        device.lost = True
        assert "invalidated" in report()["error"]
        assert not device.writes
        device = FakeDevice()
        device.queue.append(row(0, 0))
        assert "snapshot hardware" in report()["error"]
        assert len(device.queue) == 1 and not device.writes
    finally:
        zta._target, zta._load_map = target, load_map


def check_snapshots(zta):
    assert list(zta._timeline([(3, 0, 0, 0, 0)])) == [
        (0, "-", "No active engines at first sample", 0)]
    device = SnapshotDevice()
    target, load_map = zta._target, zta._load_map
    zta._target = lambda: device
    zta._load_map = lambda name: {515: "main.m:72", 65535: "last.m:21"}
    try:
        assert "snapshot reads" in run("zta status") and not device.taken
        reject("zta log 0", "1..127")
        reject("zta log 128", "1..127")
        reject("zta log -1", "1..127")
        reject("zta log 2 3", "1..127")
        assert not device.taken and "empty" in run("zta log")
        device.queue.extend([
            (1, 131070 << 15, 515, 0, 0),
            (0x80000003, (131071 << 15) | 2, 0, 65535 << 16, 0),
            (2, 42, 0, 0, 0),
            (3, 2 << 15, 0, 65535 << 16, 0),
        ])
        trace = run("zta log")
        assert trace == run("zta log 20") == run("zta log")
        assert "DP FIFO" not in trace and "4   1  PCORE ended" in trace
        assert "main.m:72" in trace and "last.m:21" in trace
        assert len(device.queue) == 4
        device.live_write = (1, 3 << 15, 65535, 0, 0)
        tail = run("zta log 1")
        assert "1 of 4" in tail and "PCORE idle" in tail and "PRINT" not in tail
        assert "last.m:21" in run("zta log 1") and len(device.queue) == 5
        device.lost = True
        reject("zta log", "invalidated")
        device.lost = False
        device.flags |= 0x400
        assert "still active" in run("zta log")
        device.flags &= ~0x400
        device.queue.extend([(1, 0, 333, 0, 0)] * 122)
        device.flags |= 128
        full = run("zta log 127")
        assert "Ring wrapped" in full and "127 of 127" in full and full.count("tag 333") == 122
        assert "20 of 127" in run("zta log 20")
        assert not device.writes
        run("zta log off")
        assert "stopped" in run("zta status") and "127 of 127" in run("zta log")
        run("zta log on")
        assert len(device.queue) == 127
        run("zta log clear")
        assert "recording" in run("zta status") and "empty" in run("zta log")
        assert device.writes == [0x5a330003, 0x5a330002, 0x5a330001]
    finally:
        zta._target, zta._load_map = target, load_map


def check_launches(zta):
    # A transfer can coincide with an EXEC. The next two launches can
    # share a source line and a continuous busy interval on either VM.
    for vm in (0, 1):
        bit = 1 << vm
        marker = 1 << (30 + vm)
        tag = 2 << (16 * vm)
        entries = [
            (1 | marker, bit, 42, tag, 0),
            (3 | marker, (1 << 15) | bit, 0, tag, 0),
            (3 | marker, (2 << 15) | bit, 0, tag, 0),
            (3, 3 << 15, 0, tag, 0),
        ]
        rows = list(zta._timeline(entries))
        assert rows[0][2].startswith("Transfer") and rows[0][3] == 42
        assert [r for r in rows if r[2].startswith("PCORE")] == [
            (0, vm, "PCORE started", 2),
            (1, vm, "PCORE launched while busy", 2),
            (2, vm, "PCORE launched while busy", 2),
            (3, vm, "PCORE idle", 0),
        ]


# Reconstruct timed records from two console captures. Transfer endpoint
# descriptors don't affect occupancy, but VM numbers and launch bits do.
def projection_trace():
    # The first PCORE launch predates the 30-record tail.
    yield (3, 1, 0, 6663, 0)
    state, pcore, fpu = 1, 6663, 0
    # Cycle, changed activity bits, transfer ID, PCORE launch ID
    for cycle, delta, transfer, launch in (
        (0, 0x804, 0, 0), (2, 0, 6662, 0), (212, 0x800, 0, 0),
        (786, 1, 0, 0), (884, 4, 0, 0), (885, 1, 0, 6663),
        (886, 0x804, 0, 0), (888, 0, 6662, 0), (1099, 0x800, 0, 0),
        (1672, 1, 0, 0), (1771, 4, 0, 0), (1772, 1, 0, 6663),
        (1782, 0, 0, 6664), (1783, 0x18, 0, 0), (1785, 0, 6665, 0),
        (2655, 1, 0, 0), (4194, 0, 6666, 0), (5748, 8, 0, 0),
        (5749, 0x800, 0, 0), (5751, 0, 6667, 0), (5769, 0, 6668, 0),
        (6513, 0x800, 0, 0), (6518, 0x10, 0, 0), (6521, 0x1000, 0, 0),
        (8290, 0x1000, 0, 0), (8291, 0x420, 0, 0), (8293, 0, 6670, 0),
        (8297, 0x200, 0, 0), (8685, 0x220, 0, 0), (9028, 0x400, 0, 0),
    ):
        state ^= delta
        word = 1 if transfer else 3
        if launch:
            pcore = launch
            word |= 1 << 30
        if cycle == 6521:
            fpu = 6669
        yield word, ((cycle + 1) << 15) | state, transfer, pcore, fpu
    assert not state


def resize_trace():
    # Interleaved VMs, ongoing DDR read/write, 14 complete runs plus one tail.
    starts = [140, 482, 741, 1094, 1375, 1652, 1956, 2221, 2540, 2815, 3080, 3418, 3677, 3936]
    writes = [294, 594, 936, 1198, 1494, 1756, 2081, 2418, 2680, 2961, 3223, 3530]
    ends = [481, 738, 1093, 1374, 1651, 1955, 2220, 2539, 2814, 3079, 3417, 3674, 3931]
    events = [(0, 0xcce, 1 | (1 << 20), 3084), (60, 2, 3, 0),
              (137, 4, 3, 0), (139, 0x88, 3, 0), (3859, 0x800, 3, 0), (4207, 0x400, 3, 0)]
    for i, start in enumerate(starts):
        vm = i % 2
        read = start + (1 if i == 13 else 3)
        issue = 1 | (vm << 20)
        events.extend([(start, 1 << vm, 3 | (1 << (30 + vm)), 0),
                       (read, 8 << (4 * vm), 3, 0), (read + 2, 0, issue, 3086),
                       (read + 6, 8 << (4 * (1 - vm)), 3, 0),
                       (start + 179, 1 << vm, 3, 0), (start + 258, 0x88, 3, 0)])
        if i < len(writes):
            events.extend([(writes[i], 4 << (4 * vm), 3, 0), (writes[i] + 2, 0, issue, 3084)])
        if i < len(ends):
            events.append((ends[i], 4 << (4 * (1 - vm)), 3, 0))
    state = 0
    for cycle, delta, word, transfer in sorted(events):
        state ^= delta
        yield word, (cycle << 15) | state, transfer, 3085 | (3085 << 16), 0
    assert not state


def check_bus_usage(zta):
    def row(at, state=0, src=None, dst=None, hart=0, marker=0, gap=False):
        word = 3 if src is None else 1 | src << 2 | dst << 11 | hart << 20
        stamp = (131070 + at) & 0x1ffff
        return (word | marker << 21, stamp << 15 | int(gap) << 14 | state, 0, 0, 0)

    def usage(records, flags=0x4300, bits=128):
        entries = zta._SnapshotEntries(records)
        entries.flags = flags
        return zta._activity_data(entries, None, len(entries), {}, [], (125000000, "test", bits))["usage"]

    # 80 busy clocks, but first write at 24 and estimated first read at 20.
    # Neither pre-issue setup nor pending contributes to the numerator.
    ddr64, ddr128, pcore128, scratch32 = 2 | 7 << 2, 2 | 7 << 2 | 256, 7 << 2 | 256, 1 | 3 << 2
    records = [row(0, 0x804), row(2, 0x804, ddr64, pcore128),
               row(28, 0x804, marker=1), row(80), row(100)]
    u = usage(records)
    assert u["DDR read"]["percent"] == u["PCORE write"]["percent"] == 80
    assert u["DDR read"]["activeTime"] == dict(low=60, high=60)
    assert u["PCORE write"]["activeTime"] == dict(low=56, high=56)
    assert u["DDR read"]["bus"] == dict(bits=128, activeCycles=60, low=30, high=30, unknownCycles=0)
    assert u["PCORE write"]["bus"]["low"] == 56
    assert u["SRAM read"]["bus"]["low"] == 0
    assert u["SRAM read"]["activeTime"] == dict(low=0, high=0)
    assert "activeTime" not in u["FPU"] and "activeTime" not in u["PCORE"]
    assert "bus" not in u["FPU"] and "bus" not in u["PCORE"]
    assert usage(records, bits=64)["DDR read"]["bus"]["low"] == 60
    assert usage(records, bits=64)["PCORE write"]["bus"]["high"] == 56
    # A zero-length solid part gives a real zero, unlike a missing marker.
    edge = records[:2] + [row(24), row(28, marker=1)]
    assert usage(edge)["PCORE write"]["bus"]["low"] == 0
    assert usage(records[:2] + records[3:])["DDR read"]["bus"]["low"] is None
    assert usage(records, flags=0x300)["DDR read"]["bus"]["low"] is None
    assert usage(records, flags=0x300)["DDR read"]["activeTime"] == dict(low=None, high=None)
    # The second HART issues at 20, begins writing at 44 and takes over
    # reads at 40. Its pending period must not erase the first HART's data.
    mixed = [row(0, 0x810, ddr128, scratch32), row(10, 0x810, marker=4),
             row(20, 0x910, ddr64, scratch32 | 256, 1), row(48, 0x910, marker=8),
             row(70, 0x900), row(100)]
    u = usage(mixed)
    assert u["DDR read"]["activeTime"] == dict(low=98, high=98)
    assert u["SRAM write"]["activeTime"] == dict(low=94, high=94)
    assert u["DDR read"]["bus"]["low"] == 68  # (40-2) + (100-40)/2
    assert u["SRAM write"]["bus"]["low"] == 37.5  # (44-6)/4 + (100-44)/2
    # If the previous HART goes idle at 30, the gap until 44 stays excluded
    # even though the next HART's busy bit is already high.
    gap = mixed[:3] + [row(30, 0x900), row(48, 0x900, marker=8), row(100)]
    assert usage(gap)["SRAM write"]["bus"]["low"] == 34  # (30-6)/4 + 56/2
    assert usage(gap)["SRAM write"]["activeTime"] == dict(low=80, high=80)
    # A lost issue must not inherit the next or previous transfer's width.
    clipped = [row(0, 0x800), row(10), row(20, 0x804, ddr64, pcore128),
               row(48, 0x804, marker=1), row(100)]
    assert usage(clipped)["DDR read"]["bus"] == dict(bits=128, activeCycles=60, low=30, high=40, unknownCycles=10)
    assert usage(clipped)["DDR read"]["activeTime"] == dict(low=60, high=70)
    assert usage(clipped[:2])["DDR read"]["bus"]["low"] is None
    for gap in ([row(50, 0x804, gap=True)], [(2, 0, 0, 0, 0), row(50, 0x804)]):
        u = usage(records[:3] + gap + [row(100)])
        assert u["DDR read"]["bus"] == dict(bits=128, activeCycles=30, low=15, high=65, unknownCycles=50)


def check_profiles(zta):
    def report(command):
        return " ".join(run("zta profile" + command).split())

    target, load_map = zta._target, zta._load_map
    device = FakeDevice()
    zta._target = lambda: device
    try:
        device.queue.append((3, 0, 0, 0, 0))
        reject("zta profile", "snapshot hardware")
        assert len(device.queue) == 1 and not device.writes
        device = SnapshotDevice()
        for suffix in (" 0", " 128", " -1", " source 2 3", " all 128", " bogus"):
            reject("zta profile" + suffix, "Usage")
        assert not device.taken
        device.flags &= ~256
        assert "zta log on" in report("")
        device.queue.extend(projection_trace())
        labels = {6662 + i: "vlm.m:%d" % line
                  for i, line in enumerate((303, 305, 308, 313, 321, 330, 333, 338, 341))}
        labels.update({3084: "resize.m:224", 3085: "resize.m:226", 3086: "resize.m:232"})
        zta._load_map = lambda name: labels
        before = run("zta log 30")
        taken = device.taken
        result = report(" all 30")
        assert device.taken == taken + 1 and run("zta log 30") == before
        assert "Engine Busy cycles % busy % active % bandwidth" in result
        for expected in ("9028 cycles", "PCORE 2456 27.2%", "FPU 1769 19.6%",
                         "DDR read 1189", "DDR write 737", "PCORE + DDR 425",
                         "VM0 + VM1 388", "All monitored units idle 6",
                         "vlm.m:305 PCORE 1 787 787 787.0 787",
                         "vlm.m:338 FPU 1 1769 1769 1769.0 1769", "vlm.m:303 2",
                         "0 -> 786 vlm.m:305 (partial start)",
                         "1772 -> 2655 vlm.m:305, vlm.m:308 (overlap or tag change)",
                         "PCORE idle 2655 -> 9028 6373 cycles (window edge)"):
            assert expected in result, (expected, result)
        assert "vlm.m:308 PCORE" not in result
        assert "PCORE 2456" in report(" 30")
        usage = zta._activity_snapshot(30)["usage"]
        assert set(usage) == set(zta._ENGINES)
        assert usage["PCORE"] == dict(cycles=2456, percent=100.0 * 2456 / 9028)
        assert usage["DDR read"]["cycles"] == 1189 and usage["DDR write"]["cycles"] == 737
        assert "FPU + DDR 0" in report(" overlap 30")
        assert "PCORE idle 786 -> 885 99 cycles" in report(" stalls 30")
        device.flags |= 128 | 256
        device.queue = deque(resize_trace())
        assert len(device.queue) == 127
        result = report(" all")
        for expected in ("Ring wrapped", "4207 cycles", "PCORE 2566 61.0%",
                         "resize.m:226 PCORE 14 179 179 179.0 2506", "resize.m:224 13",
                         "resize.m:232 14", "0 -> 60 resize.m:226 (partial start)"):
            assert expected in result, (expected, result)
        assert "677 cycles" in report(" 20")
        assert zta._activity_snapshot()["usage"]["PCORE"]["cycles"] == 2566
        # The first launch was already busy for the first 67 captured cycles.
        assert zta._activity_snapshot(20)["usage"]["PCORE"]["cycles"] == 67 + 358
        assert "resize.m:226 PCORE 2 179 179 179.0 358" in report(" source 20")
        # A timestamp wrap, PRINT, two VMs busy together and a repeated tag.
        zta._load_map = lambda name: {}
        pair = 515 | (65535 << 16)
        device.queue = deque([(0xc0000003, (131070 << 15) | 3, 0, pair, 0),
                              (2, 0xffffffff, 0, 0, 0), (0x40000003, 3, 0, pair, 0),
                              (3, 2 << 15, 0, pair, 0)])
        result = report(" all")
        assert "3 timed. 4 cycles" in result and "PCORE 4 100.0%" in result
        usage = zta._activity_snapshot()["usage"]
        assert usage["PCORE"] == dict(cycles=4, percent=100.0)
        assert usage["FPU"] == dict(cycles=0, percent=0.0)
        device.flags |= zta._COMPACT
        assert zta._activity_snapshot()["usage"] == {}
        device.flags &= ~zta._COMPACT
        assert "VM0 + VM1 4 100.0%" in result and "tag 65535 PCORE 1 4" in result
        assert "tag 515, tag 515 (overlap" in result and "No .zta.trace" in result
        assert "Need two" in report(" 1")
        device.queue.pop()
        assert "partial end" in report(" source")
        # Tail starts at a new launch while the preceding task is busy.
        device.queue = deque([(3, 1, 0, 515, 0), (0x40000003, 32769, 0, 516, 0),
                              (3, 65536, 0, 516, 0)])
        assert "tag 515, tag 516 (partial start, overlap" in report(" source 2")
        device.queue = deque([(3, 0, 0, 0, 0), (3, 0x9000, 0, 0, 516),
                              (3, 65536, 0, 0, 516)])
        assert "tag 516 FPU 1 1 1" in report(" source 2")
        device.queue = deque([(3, 0, 0, 0, 0), (3, 0, 0, 0, 0)])
        assert "Need two" in report("")
        assert zta._activity_snapshot()["usage"] == {}
        device.queue.append((4, 0, 0, 0, 0))
        reject("zta profile", "Unknown trace")
        device.lost = True
        reject("zta profile", "invalidated")
        assert not device.writes
    finally:
        zta._target, zta._load_map = target, load_map


class InspectDevice(SnapshotDevice):
    """The only permitted write is the PCORE debug read selector."""
    def __init__(self):
        super().__init__()
        self.cap = 0x5a510400
        self.sram = bytearray(32768)
        self.reads = []
        self.reply = 2
        self.race = False

    def read_memory(self, address, size):
        assert size == 4 and address % 4 == 0
        if 0x40000000 <= address <= 0x40007ffc:
            self.reads.append(address)
            return self.sram[address - 0x40000000:address - 0x40000000 + 4]
        if address == 0x80001c10:
            return self.cap.to_bytes(4, "little")
        if address == 0x80001c30:
            assert self.writes[-1] & (1 << 20)
            if self.race:
                self.cap ^= 8
            if self.writes[-1] & (1 << 18):
                values = [128, 4095, 8191, 0x1cef, 0x1003, 7, 4096, 8191]
                return values[(self.writes[-1] >> 7) & 7].to_bytes(4, "little")
            lanes = [0x040f2f1a, 0xffffffff, 2, 3, 4, 5, 6, 0x80000000]
            return lanes[self.writes[-1] & 7].to_bytes(4, "little")
        if 0x80001c20 <= address <= 0x80001c2c:
            mask = 0x7f8 if self.writes[-1] & 0x80000 else 0xf8
            first = (self.writes[-1] & mask) + (address - 0x80001c20) // 2
            if self.race and address == 0x80001c2c:
                self.cap ^= 8
            return (first | ((first + 1) << 16)).to_bytes(4, "little")
        return super().read_memory(address, size)

    def write_memory(self, address, data):
        assert address == 0x80001c10 and len(data) == 4
        command = int.from_bytes(data, "little")
        assert command >> 24 == 0x5a
        if command & (1 << 20):
            assert self.cap & 16 and not command & 0x4a0c00
            if command & (1 << 18):
                assert self.cap & 32 and not command & 7
        else:
            assert (command & 7) == 0
        self.writes.append(command)
        if self.reply is not None:
            self.cap = (self.cap & ~15) | ((command >> 20) & 8) | self.reply


def check_inspection(zta):
    device = InspectDevice()
    target = zta._target
    zta._target = lambda: device
    try:
        for cmd in ("zta sram", "zta pcore 0 1", "zta pcore 2 0 0",
                    "zta pcore 0 0 16", "zta pcore 0 0 8/8", "zta sram 0 1 bad",
                    "zta pcore 0 0 0 0 8 fp32"):
            reject(cmd, "Usage")
        for args in ("0 0", "1 1 i16", "0x8000 1 x8", "0x7ffc 2 fp32",
                     "0x40008000 1", "0 257 x8"):
            reject("zta sram " + args, "aligned")
        reject("zta sram -4", "nonnegative")
        for args in ("0 0 0 127 2", "0 0 3/8 250 7", "0 0 shared 2048 1"):
            reject("zta pcore " + args, "indices")
        reject("zta pcore 0 4 0", "Invalid core")
        assert not device.writes and not device.reads
        device.flags |= 0x400
        reject("zta sram 0", "busy")
        device.flags &= ~0x400
        device.free = 120
        reject("zta pcore 0 0 0", "busy")
        device.free = 127
        device.flags &= ~256
        device.cap = 127
        reject("zta pcore 0 0 0", "Step 5 FPGA")
        assert not device.writes and not device.reads
        device.sram[0:8] = bytes.fromhex("0000803f0080ffff")
        assert "0x3f800000" in run("zta sram 0")
        assert run("zta sram 0x40000000 1 fp32").split()[-1] == "1"
        assert run("zta sram 2 1 bf16").split()[-1] == "1"
        assert run("zta sram 4 2 i16").split()[-2:] == ["-32768", "-1"]
        assert run("zta sram 3 3 u8").split()[-3:] == ["63", "0", "128"]
        run("zta sram 0x7fff 1 x8")
        assert device.reads[-1] == 0x40007ffc
        assert not device.writes
        device.cap = 0x5a510400
        result = run("zta pcore 1 3 15 6 4 u16")
        assert result.split()[-4:] == ["6", "7", "8", "9"]
        assert device.writes == [0x5aa03f00, 0x5a203f08]
        assert "0x07ff" in run("zta pcore 0 1 shared 2040 8 x16")
        assert device.writes[-1] == 0x5a8817f8
        assert "0x00ff" in run("zta pcore 0 2 7/8 248 8 x16")
        assert device.writes[-1] == 0x5a4027f8
        device.reply = 3
        reject("zta pcore 0 0 0", "port busy")
        device.reply = 4
        reject("zta pcore 0 0 0", "timed out")
        device.reply = None
        reject("zta pcore 0 0 0", "No fresh")
        device.reply = 2
        device.race = True
        reject("zta pcore 0 0 0", "changed")
        assert not device.taken and len(device.writes) == 8
    finally:
        zta._target = target


def check_symbols(zta):
    device = InspectDevice()
    target, section = zta._target, zta._elf_section
    zta._target = lambda: device
    try:
        records = (b"v1 vlm.m worker::w private 0 16 8 6\0"
                   b"v1 vlm.m worker::x shared 8 16 8 128\0"
                   b"v1 vlm.m worker::_A xreg 0 16 8\0"
                   b"v1 vlm.m small::a private 240 8 1 4 4\0")
        zta._elf_section = lambda _, name: b"" if name == b".zta.iregs" else records
        assert "private" in run("zta symbols worker::w")
        assert "VM0 core 0 thread 0" in run("zta thread")
        reject("zta vm 2", "0..1")
        reject("zta core 32", "0..31")
        reject("zta thread 16", "0..15")
        reject("zta print worker::_A", "XREGISTER")
        reject("zta print worker::w[6]", "outside")
        reject("zta print worker::w[0][8]", "outside")
        reject("zta print worker::w[0][0][0]", "Too many")
        reject("zta print worker::x[-1]", "indices")
        reject("zta print worker::x[0] i32", "Usage")
        reject("zta print worker::missing", "Unknown")
        assert not device.writes
        run("zta vm 1")
        run("zta core 3")
        run("zta thread 15")
        assert run("zta print worker::w[3][5] x16").split()[-1] == "0x001d"
        assert device.writes[-1] == 0x5aa03f18
        assert "0x0058" in run("zta print vlm.m!worker::x[10] x16")
        assert device.writes[-1] == 0x5a283058
        reject("zta print small::a[3][3]", "outside")
        run("zta thread 7")
        assert run("zta print small::a[3][3]").split()[-1] == "255"
        assert device.writes[-1] == 0x5ae037f8
        assert "first 256" in run("zta print worker::x")
        zta._elf_section = lambda _, name: b"" if name == b".zta.iregs" else records + b"v1 dup.m worker::w private 8 16 8 1\0"
        reject("zta print worker::w", "Qualify")
        assert run("zta print dup.m!worker::w").split()[-1] == "15"
        zta._elf_section = lambda _, name: b"" if name == b".zta.iregs" else b""
        reject("zta print worker::w", "No .zta.symbols")
        zta._elf_section = lambda _, name: b"" if name == b".zta.iregs" else b"v1 bad.m worker::w private 120 16 8 2\0"
        reject("zta print worker::w", "out-of-range")
        assert not device.taken
    finally:
        zta._target, zta._elf_section = target, section
        for key in ("vm", "core", "thread"):
            run("zta " + key + " 0")


def check_xregisters(zta):
    device = InspectDevice()
    target, section = zta._target, zta._elf_section
    zta._target = lambda: device
    zta._elf_section = lambda _, name: b"" if name == b".zta.iregs" else (b"v1 vlm.m worker::_A xreg 0 16 8\0"
                                   b"v1 vlm.m worker::acc xreg 8 16 8 2\0"
                                   b"v1 vlm.m small::acc xreg 0 8 8 2\0")
    try:
        reject("zta xreg 0 0 0 0", "Step 5.2")
        reject("zta print worker::_A[1]", "Step 5.2")
        assert not device.writes
        device.cap |= 16
        reject("zta xreg 2 0 0 0", "Usage")
        reject("zta xreg 0 4 0 0", "Invalid core")
        reject("zta xreg 0 0 16 0", "Usage")
        reject("zta xreg 0 0 0 8", "Usage")
        reject("zta xreg 0 0 8/8 0", "Usage")
        reject("zta print worker::acc[2]", "outside")
        reject("zta print worker::acc[0][8]", "outside")
        reject("zta print worker::_A fp32", "Usage")
        device.flags |= 0x400
        reject("zta print worker::_A", "busy")
        device.flags &= ~0x400
        assert not device.writes
        assert "slot 0" in run("zta symbols worker")
        assert "68103962" in run("zta print worker::_A")
        assert device.writes == [0x5a100000 | i | ((1 - i % 2) << 23) for i in range(8)]
        assert run("zta print worker::_A[1]").split()[-1] == "-1"
        assert "4294967295" in run("zta xreg 0 0 0 0 u32")
        run("zta vm 1")
        run("zta core 3")
        run("zta thread 15")
        assert run("zta print worker::acc[1][7] x32").split()[-1] == "0x80000000"
        assert device.writes[-1] & 0x7fffff == 0x30317f
        run("zta xreg 1 3 15 7")
        assert device.writes[-1] & 0x7fffff == 0x3033ff
        reject("zta print small::acc", "outside")
        run("zta thread 7")
        run("zta print small::acc[1][0]")
        assert device.writes[-1] & 0x7fffff == 0x303078
        run("zta xreg 1 3 7/8 1")
        assert device.writes[-1] & 0x7fffff == 0x30307f
        device.reply = 3
        reject("zta print worker::_A", "port busy")
        device.reply = 2
        device.race = True
        reject("zta print worker::_A", "changed")
        assert not device.taken
    finally:
        zta._target, zta._elf_section = target, section
        for key in ("vm", "core", "thread"):
            run("zta " + key + " 0")


def check_imu(zta):
    device = InspectDevice()
    target, section = zta._target, zta._elf_section
    zta._target = lambda: device
    try:
        records = (b"v1 test.m worker::idx int 0 16 1\0"
                   b"v1 test.m worker::neg int 3 16 1\0"
                   b"v1 test.m worker::src ptr 4 16 8\0"
                   b"v1 test.m worker::dst ptr 5 16 1\0"
                   b"v1 test.m worker::spilled int 6 16 1\0"
                   b"v1 test.m worker::u uint 7 16 1\0")
        zta._elf_section = lambda _, name: records if name == b".zta.iregs" else b""
        assert "P2" in run("zta symbols spilled")
        device.cap |= 16
        reject("zta ireg 0 0 0", "Step 5.3")
        reject("zta print worker::src", "Step 5.3")
        device.cap |= 32
        reject("zta ireg 0 0 0 4", "outside")
        reject("zta preg 0 4 0", "Invalid core")
        reject("zta print worker::idx[0]", "one register")
        reject("zta print worker::neg fp32", "i13")
        reject("zta ireg 0 0 16", "thread")
        device.free = 126
        reject("zta preg 1 3 15", "busy")
        device.free = 127
        assert not device.writes
        assert "I0  128" in run("zta print worker::idx")
        assert "I3  -785" in run("zta print worker::neg")
        assert "0x1cef" in run("zta print worker::neg x13")
        assert "P2  -4096" in run("zta print worker::spilled")
        assert "P3  8191" in run("zta print worker::u")
        assert "P0  0x1003   shared vector 3, element 24" in run("zta print worker::src")
        assert "P1  0x0007   private element 7" in run("zta print worker::dst")
        assert "I1  4095" in run("zta ireg 1 3 15")
        assert "P3  0x1fff" in run("zta preg 1 3 15")
        assert [v & 0x7fffff for v in device.writes[-8:]] == [0x343078 + 128*i for i in range(8)]
        assert run("zta ireg 1 3 15 2").split()[-1] == "-1"
        run("zta vm 1")
        run("zta core 3")
        run("zta thread 15")
        run("zta print worker::src")
        assert device.writes[-1] & 0x7fffff == 0x343278
        device.race = True
        reject("zta print worker::idx", "changed")
        device.race = False
        device.reply = 3
        reject("zta ireg 0 0 0 0", "port busy")
        records = b"v1 bad.m worker::p ptr 2 16 8\0"
        reject("zta print worker::p", "invalid IMU")
        assert not device.taken and not device.reads
    finally:
        zta._target, zta._elf_section = target, section
        for key in ("vm", "core", "thread"):
            run("zta " + key + " 0")


def check_projection(zta):
    device = InspectDevice()
    target = zta._target
    zta._target = lambda: device
    try:
        if zta._elf_section(gdb.current_progspace().filename, b".zta.symbols"):
            device.cap |= 16
            for slot, symbol in enumerate(("_A", "_B", "_C")):
                result = run("zta print llm_vision_encoder::" + symbol + "[0] x32")
                assert result.split()[-1] == "0x040f2f1a"
                assert device.writes[-1] & 0x7fffff == 0x100000 + slot * 128
            assert "llm_vision_encoder::w[6]" in run("zta symbols llm_vision_encoder")
            for field, thread, index in [("w[0]", "0", 0), ("w[3]", "0", 24),
                                         ("x[0]", "shared", 8), ("x[10]", "shared", 88)]:
                result = run("zta print llm_vision_encoder::" + field + " x16")
                assert result.split("\n", 1)[1] == run("zta pcore 0 0 %s %d 8 x16" % (thread, index))
        if zta._elf_section(gdb.current_progspace().filename, b".zta.iregs"):
            device.cap |= 48
            assert "I0  128" in run("zta print llm_vision_encoder::idx")
            assert "I1  4095" in run("zta print llm_vision_encoder::idx2")
            assert "I2  -1" in run("zta print llm_vision_encoder::idx3")
            assert "P0  0x1003   shared vector 3, element 24" in run("zta print resize::p_in")
            assert "P1  0x0007   private vector 7, element 56" in run("zta print resize_box::p_out")
            assert "P2  -4096" in run("zta print convolution1x1::out_scale")
        device.sram[:4] = bytes.fromhex("1a2f0f04")
        base = "zta print projection_ws@0->"
        assert "+0x48c0" in run("zta fields projection_ws@0")
        assert run(base + "o[0][0]").split()[-2:] == ["12058", "1039"]
        assert run(base + "o[0][0] i32").split()[-1] == "68103962"
        for expr, address in (("y[0][0]", 0x1800), ("y2[0][0]", 0x3000),
                              ("scale[0]", 0x48c0), ("y2[2][3]", 0x318c)):
            assert "fp32" in run(base + expr)
            assert device.reads[-1] == 0x40000000 + address
        run("zta print projection_ws@0x40000010->scale[1]")
        assert device.reads[-1] == 0x400048d4
        device.reads.clear()
        reject(base + "y[32][0]", "outside")
        reject(base + "o[0][48]", "outside")
        reject(base + "o[0][0][1] i32", "align")
        reject(base + "missing", "Unknown field")
        reject(base + "y[0][0][0]", "Too many")
        reject(base + "y[0]=1", "indices")
        reject("zta print projection_ws@0x8000->y[0][0]", "outside")
        reject("zta print projection_ws@0x4000->scale[0]", "outside")
        # Simulate a frame whose workspace pointer has no recoverable value.
        class MissingPointer:
            type = gdb.lookup_type("projection_ws").pointer()
            is_optimized_out = True

        class Frame:
            def read_var(self, name):
                assert name == "ws"
                return MissingPointer()

        original = gdb.selected_frame
        try:
            gdb.selected_frame = Frame
            reject("zta print ws->scale[0]", "optimized out")
        finally:
            gdb.selected_frame = original
        assert not device.reads and not device.taken
    finally:
        zta._target = target


def check_profile_clock(zta):
    # Exercise a firmware-only checkout, then add the hardware mirror.
    original = zta._sw_dir
    try:
        with TemporaryDirectory() as folder:
            root = Path(folder)
            zta._sw_dir = lambda: root / "SW"
            header = root / "SW/base/config.h"
            hardware = root / "HW/src/config.vhd"
            header.parent.mkdir(parents=True)
            hardware.parent.mkdir(parents=True)
            assert zta._profile_config() == (125000000, "assumed", 128)
            header.write_text("#define MAIN_CLOCK_HZ 100 * 1000000\n")
            assert zta._profile_config()[1] == "assumed"
            header.write_text("#define MAIN_CLOCK_HZ 62500000u  // 62.5 MHz\n")
            assert zta._profile_config() == (62500000, "config.h", 128)
            hardware.write_text("constant main_clock_c:integer:=125_000_000/2;\n")
            assert zta._profile_config() == (62500000, "config.h", 128)
            hardware.write_text("constant main_clock_c:integer:=100_000_000;\n")
            assert zta._profile_config() == (100000000, "config.vhd", 128)
    finally:
        zta._sw_dir = original


def check_source():
    for command, label, macro in [
            ("zta break vlm.m:760", "vlm.m:760", "ZTA_TRANSFER_760"),
            ("zta break vlm.m:778", "vlm.m:775", "ZTA_TRANSFER_775")]:
        text = run(command)
        assert label in text and macro in text, text
        assert gdb.breakpoints()
        for bp in gdb.breakpoints():
            for loc in bp.locations:
                sal = gdb.find_pc_line(loc.address)
                assert sal.symtab.filename.endswith("vlm.m.c")
                assert ("vlm.m.c:%d " % sal.line) in text
            bp.delete()
    reject("zta break vlm.m:766", "No accelerator macro")


if gdb.selected_thread() or gdb.breakpoints():
    raise gdb.GdbError("Run in a fresh offline GDB with no breakpoints or remote connection.")
spec = importlib.util.spec_from_file_location("zta", str(Path(__file__).with_name("zta.py")))
extension = importlib.util.module_from_spec(spec)
spec.loader.exec_module(extension)
reject("zta log on", "halt")
check_registers(extension)
check_ring(extension)
check_snapshots(extension)
check_completions(extension)
check_first_writes(extension)
check_pending(extension)
gdb.write("ZTACHIP pending profile and JSON tests passed.\n")
gdb.write("ZTACHIP first-write tests passed.\n")
check_launches(extension)
check_bus_usage(extension)
gdb.write("ZTACHIP bus width and usage tests passed.\n")
check_profile_clock(extension)
check_profiles(extension)
check_inspection(extension)
check_symbols(extension)
check_xregisters(extension)
check_imu(extension)
gdb.write("ZTACHIP integer and pointer tests passed.\n")
gdb.write("ZTACHIP XREGISTER tests passed.\n")
gdb.write("ZTACHIP symbolic inspection tests passed.\n")
gdb.write("ZTACHIP inspection tests passed.\n")
gdb.write("ZTACHIP snapshot profile tests passed.\n")
gdb.write("ZTACHIP register and timeline tests passed.\n")
if gdb.current_progspace().filename:
    labels = extension._load_map(gdb.current_progspace().filename)
    if labels:
        assert {"vlm.m:760", "vlm.m:765"} <= set(labels.values())
    check_projection(extension)
    check_source()
    gdb.write("ZTACHIP VLM source and breakpoint tests passed.\n")
