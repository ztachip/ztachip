# SPDX-License-Identifier: Apache-2.0
"""Run in a fresh GDB with -nx -batch -x tools/gdb/test_zta.py, optionally with a debug ELF."""

from collections import deque
import importlib.util
from pathlib import Path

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
        assert "resize.m:226 PCORE 2 179 179 179.0 358" in report(" source 20")
        # A timestamp wrap, PRINT, two VMs busy together and a repeated tag.
        zta._load_map = lambda name: {}
        pair = 515 | (65535 << 16)
        device.queue = deque([(0xc0000003, (131070 << 15) | 3, 0, pair, 0),
                              (2, 0xffffffff, 0, 0, 0), (0x40000003, 3, 0, pair, 0),
                              (3, 2 << 15, 0, pair, 0)])
        result = report(" all")
        assert "3 timed. 4 cycles" in result and "PCORE 4 100.0%" in result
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
check_launches(extension)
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
