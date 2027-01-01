# SPDX-License-Identifier: Apache-2.0
"""ZTACHIP console commands. Load with 'source tools/gdb/zta.py' in GDB."""

from pathlib import Path
import json
import re
import struct
import time

import gdb

_SCRIPT_ROOT = Path(__file__).resolve().parent.parent.parent
_CALL = re.compile(r'^\s*(ZTA_\w+)\(\);\s*//\s*(.+\.m):(\d+)\s*$')

# SW/base/zta.h, ZTAM_GREG(0, reg, 0). Each access must be a single word.
_BASE = 0x80000000
_LOG = 2
_TIME = 3
_RUN = 5
_INDICATIONS = 12
_FREE = 14
# Age 0 belongs to the independent firmware cursor. Ages 1..127 are
# indexed debugger reads, newest first. Keep old hardware distinguishable.
_SNAPSHOT = 1 << 16
_COMPACT = 1 << 13
_FIRST_WRITES = 1 << 14
_WRITE_DELAY = 4  # dp_fetch.first_write observation pipeline
_READ_LEAD = 4  # estimated read response -> accepted write, separate from observation delay
_ISSUE_LAG = 2  # DP busy can rise two clocks before its transfer descriptor
_MARKER_FAULT = 1 << 12
_COMPLETIONS = 1 << 11
_BUSY = 1 << 10
_PRESENT = 1 << 9
_RECORDING = 1 << 8
_WRAPPED = 1 << 7
_LOG_LIMIT = (1 << 7) - 1


def _sw_dir():
    # A bare-metal ELF usually lives in SW/build. For an external MicroPython
    # ELF, use the ztachip checkout containing this script instead.
    elf = gdb.current_progspace().filename
    if elf:
        for directory in Path(elf).resolve().parents:
            if directory.name == "SW" and (directory / "apps").is_dir():
                return directory
    for sw in (_SCRIPT_ROOT / "SW", Path.cwd() / "SW", Path.cwd(), Path.cwd().parent):
        if (sw / "apps").is_dir() and (sw / "base/zta.h").is_file():
            return sw.resolve()
    return _SCRIPT_ROOT / "SW"


def _target():
    thread = gdb.selected_thread()
    if thread is None or not thread.is_stopped():
        raise gdb.GdbError("Connect to the board and halt the RISC-V CPU first.")
    inferior = gdb.selected_inferior()
    if any(t.is_running() for t in inferior.threads()):
        raise gdb.GdbError("Halt all target threads before accessing ZTACHIP registers.")
    if not gdb.newest_frame().architecture().name().startswith("riscv"):
        raise gdb.GdbError("Expected a RISC-V target. Check 'show architecture'.")
    return inferior


def _read(inferior, reg, sub=0):
    address = _BASE + (reg << 9) + 4 * sub
    try:
        return int.from_bytes(inferior.read_memory(address, 4), "little")
    except gdb.error as exc:
        raise gdb.GdbError("Cannot read ZTACHIP register 0x%08x: %s" % (address, exc))


def _free(inferior):
    slots = _read(inferior, _FREE)
    if slots > 127:
        raise gdb.GdbError("Unexpected DP FIFO value 0x%x. Check the target and register map." % slots)
    return slots


def _config_hint():
    path = _sw_dir().parent / "HW/src/config.vhd"
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return ""
    m = re.search(r"^\s*constant\s+LOG_ENABLED\s*:\s*boolean\s*:=\s*(true|false)", text, re.I | re.M)
    return "Local HW/src/config.vhd has LOG_ENABLED=%s. " % m[1].upper() if m else ""


def _trace_status(inferior):
    # Original RTL returns the free-slot count for every subaddress.
    flags = _read(inferior, _FREE, 1)
    if flags <= 127:
        return None
    if flags >> 16 == 0x5a33:
        return _SNAPSHOT | (flags & 0xffff)
    if flags >> 16 != 0x5a32:
        raise gdb.GdbError("Unrecognized trace register. Check the bitstream and target.")
    return flags & 0xffff


def _elf_section(filename, name):
    """Read a non-allocated debug section from the linked RV32 ELF."""
    if not filename:
        return b""
    with open(filename, "rb") as elf:
        header = elf.read(52)
        if header[:6] != b"\x7fELF\x01\x01" or len(header) != 52:
            return b""
        offset = struct.unpack_from("<I", header, 32)[0]
        size, count, strings = struct.unpack_from("<HHH", header, 46)
        if not offset or size != 40 or not 0 < strings < count:
            return b""
        elf.seek(offset)
        sections = list(struct.iter_unpack("<10I", elf.read(size * count)))
        if len(sections) != count:
            return b""

        def contents(section):
            if section[5] > 4 * 1024 * 1024:
                raise ValueError("Unexpectedly large ELF table")
            elf.seek(section[4])
            data = elf.read(section[5])
            if len(data) != section[5]:
                raise ValueError("Truncated ELF section")
            return data

        names = contents(sections[strings])
        for section in sections:
            if names.startswith(name + b"\0", section[0]):
                return contents(section)
    return b""


def _load_map(filename):
    labels = {}
    for row in _elf_section(filename, b".zta.trace").split(b"\0"):
        if not row:
            continue
        m = re.fullmatch(rb"(\d+) ([\w.-]+\.m:\d+)", row)
        if not m or not 0 < int(m[1]) <= 65535 or int(m[1]) in labels:
            raise ValueError("Invalid or duplicate trace tag")
        labels[int(m[1])] = m[2].decode("ascii")
    return labels


def _status():
    """Show DP queue space and pending indications without consuming either FIFO."""
    inferior = _target()
    slots = _free(inferior)
    pending = _read(inferior, _INDICATIONS)
    gdb.write("DP instruction FIFO   %d/127 free slots\n" % slots)
    gdb.write("Indication FIFO       %d pending\n" % pending)
    flags = _trace_status(inferior)
    if flags is None:
        gdb.write("Legacy trace FIFO. " + _config_hint() + "\n")
    elif not flags & _PRESENT:
        gdb.write("Hardware tracing disabled in the bitstream.\n")
    else:
        gdb.write("Circular trace        %d/127 records, %s%s%s\n" %
                  (flags & _LOG_LIMIT, "recording" if flags & _RECORDING else "stopped",
                   ", oldest records overwritten" if flags & _WRAPPED else "",
                   ", snapshot reads" if flags & _SNAPSHOT else ", legacy reads consume records"))
        if flags & _FIRST_WRITES:
            gdb.write("DP first writes       available%s\n" %
                      (", compact capture" if flags & _COMPACT else ""))
        elif flags & _COMPLETIONS:
            gdb.write("DP transfer ends      %s%s\n" %
                      ("monitor fault" if flags & _MARKER_FAULT else "available",
                       ", compact capture" if flags & _COMPACT else ""))


def _direct_control(inferior, command):
    # Deliberate controls only. Reading a snapshot never writes MMIO.
    address = _BASE + (_FREE << 9) + 12
    try:
        inferior.write_memory(address, (0x5a330000 | command).to_bytes(4, "little"))
    except gdb.error as exc:
        raise gdb.GdbError("Cannot change trace state at 0x%08x: %s" % (address, exc))


def _control(enable):
    inferior = _target()
    flags = _trace_status(inferior)
    if flags is not None and not flags & 0x200:
        raise gdb.GdbError("Hardware tracing disabled. Rebuild with LOG_ENABLED=TRUE.")
    if flags is not None and flags & _SNAPSHOT:
        _direct_control(inferior, 2 if enable else 3)
        gdb.write("Recording %s. History preserved.\n" % ("enabled" if enable else "paused"))
        return
    # dp_fifo.vhd asserts backpressure below four available slots.
    if _free(inferior) < 4:
        raise gdb.GdbError("DP command FIFO is backpressured. No command written. Retry after it drains.")
    # Same wait conditions as ztaLogEnable/Disable in SW/base/ztalog.c.
    word = (15 << 3) | (2 if enable else 3)
    address = _BASE + (_RUN << 9)
    try:
        inferior.write_memory(address, word.to_bytes(4, "little"))
    except gdb.error as exc:
        raise gdb.GdbError("Cannot write DP command at 0x%08x: %s" % (address, exc))
    gdb.write("Queued LOG_%s. " % ("ON" if enable else "OFF"))
    if enable and flags is not None:
        gdb.write("Circular capture keeps the newest 127 records.\n")
    elif enable:
        gdb.write(_config_hint() + "Capture requires LOG_ENABLED=TRUE in the loaded bitstream.\n")
    else:
        gdb.write("Use 'zta log' to read and consume the trace.\n")


# Low 15 bits of the timestamp word, in ztachip_pkg.vhd order.
_ACTIVITY = (
    (0, "PCORE"), (1, "PCORE"),
    (0, "PCORE write"), (0, "PCORE read"), (0, "SRAM write"), (0, "SRAM read"),
    (1, "PCORE write"), (1, "PCORE read"), (1, "SRAM write"), (1, "SRAM read"),
    ("-", "DDR write"), ("-", "DDR read"), (0, "FPU"), (1, "FPU"),
)


def _port(bits):
    # dp_gen.vhd packs two adjacent 9-bit endpoint descriptions.
    bus = ("PCORE", "SRAM", "DDR", "bus3")[bits & 3]
    width = ((bits >> 2) & 15) + 1
    scatter = ("", " scatter-vector", " scatter-thread", " scatter-3")[(bits >> 6) & 3]
    return bus, width, 2 if bits & 256 else 1, scatter


def _endpoint(bits):
    return "%s V%d X%d%s" % _port(bits)


def _cycles(entries):
    """Unwrap the 17-bit timer, ignoring PRINT data and unknown records."""
    previous = None
    cycle = 0
    for entry in entries:
        if (entry[0] & 3) not in (1, 3):
            yield None, entry
            continue
        stamp = entry[1] >> 15
        if previous is not None:
            cycle += (stamp - previous) & 0x1ffff
        previous = stamp
        yield cycle, entry


class _SnapshotEntries(list):
    """Keep the atomic hardware status with this exact window of records."""
    flags = 0


def _first_writes(entries):
    """Return issue clock -> first accepted DP write, within this window.

    There is one observer per counter, shared across HARTs for DDR.
    The observer keeps only the most recent dispatch still waiting for
    its first beat. A pulse can arrive after the following issue because
    of the registered monitor. Match at the corrected clock. Never lend
    an orphan pulse to a new issue after a wrap, PRINT or logging gap.
    """
    if not getattr(entries, "flags", 0) & _FIRST_WRITES:
        return {}
    waiting = [[] for _ in range(5)]
    starts = {}
    for cycle, (word, param, *_tags) in _cycles(entries):
        if cycle is None or param & (1 << 14):
            waiting = [[] for _ in range(5)]
            if cycle is None:
                continue
        if word & 3 == 1:
            dst, hart = (word >> 11) & 3, (word >> 20) & 1
            if dst > 2:
                waiting = [[] for _ in range(5)]
                continue
            waiting[4 if dst == 2 else 2 * dst + hart].append(cycle)
        when = cycle - _WRITE_DELAY
        for stream, issues in enumerate(waiting):
            if not issues or not word & (1 << (21 + stream)):
                continue
            eligible = [at for at in issues if at <= when]
            if eligible:
                starts[eligible[-1]] = when
                del issues[:len(eligible)]
    return starts


def _transfer_ends(entries):
    """Map issue cycles to (last DP read returned, last DP write accepted).

    Each physical port preserves order, including across HARTs. Work back
    from quiescence so an overwritten issue cannot shift later pairings.
    A source with a final fill slot has no read marker. Its destination
    qualifier tells us to skip that issue in the source queue.
    """
    flags = getattr(entries, "flags", 0)
    if (flags & (_COMPLETIONS | _RECORDING | _BUSY | _MARKER_FAULT)
            != _COMPLETIONS | _RECORDING):
        return {}
    reads, writes = [[] for _ in range(3)], [[] for _ in range(3)]
    paired = {}
    for cycle, (word, param, *_tags) in reversed(list(_cycles(entries))):
        if cycle is None:
            break  # PRINT can replace an issue or an end on that clock.
        end = cycle - 2  # Registered dp_sink observer, both endpoints.
        for port in range(3):
            if word & (1 << (21 + 2 * port)):
                reads[port].append(end)
            if word & (1 << (22 + 2 * port)):
                writes[port].append((end, bool(word & (1 << (27 + port)))))
        if word & 3 == 1:
            src, dst = (word >> 2) & 3, (word >> 11) & 3
            if src == 3 or dst == 3 or not writes[dst] or cycle in paired:
                break
            write, fill = writes[dst].pop(0)
            if write < cycle:
                break
            read = None
            if not fill:
                if not reads[src] or not cycle <= reads[src][0] <= write:
                    # A missing marker invalidates older order information.
                    paired[cycle] = (None, write)
                    break
                read = reads[src].pop(0)
            paired[cycle] = (read, write)
        if param & (1 << 14):
            break  # First timed sample after an interruption.
    return paired


def _events(entries, preceding=None):
    """Decode once for text, the profiler and Activity. Preserve both packed ports."""
    last_state = None
    # Remember whether the busy interval covers more than one launch.
    pcore_start = [None, None]
    multiple = [False, False]
    if preceding is not None:
        # A tail can begin with a falling edge. Use the previous timed
        # sample for decoding only, without printing it or shifting cycle 0.
        last_state = preceding[1] & 0x3fff
        for vm in (0, 1):
            if last_state & (1 << vm):
                pcore_start[vm] = (preceding[3] >> (16 * vm)) & 0xffff
                multiple[vm] = True  # unknown number of earlier launches
    for cycle, (word, param, transfer, pcore, fpu) in _cycles(entries):
        kind = word & 3
        if kind == 2:
            yield "-", "-", None, "PRINT format@0x%08x arg=0x%08x" % (word >> 2, param), 0
            continue
        if kind not in (1, 3):
            yield "-", "-", None, "Unknown record 0x%08x 0x%08x" % (word, param), 0
            continue
        state = param & 0x3fff
        if kind == 1:
            yield cycle, (word >> 20) & 1, "Transfer", word, transfer
        if kind == 3 and last_state is None and not state:
            yield cycle, "-", None, "No active engines at first sample", 0
        # The first snapshot tells us what is active, not when it started.
        for bit, (vm, label) in enumerate(_ACTIVITY):
            # A bus busy bit can cover several commands. Only label the
            # transfer itself and the per-VM PCORE/FPU activity edges.
            tag = 0
            if label in ("PCORE", "FPU"):
                pair = pcore if label == "PCORE" else fpu
                tag = (pair >> (16 * vm)) & 0xffff
            mask = 1 << bit
            if label == "PCORE":
                # Timed words reserve bits 30/31 for VM0/VM1 task accepts.
                # An idle-to-busy transition and its launch share one row.
                launched = bool(word & (1 << (30 + vm)))
                was_busy = last_state is not None and bool(last_state & mask)
                if state & mask and not was_busy:
                    pcore_start[vm] = tag
                    multiple[vm] = False
                    if launched or last_state is not None:
                        yield cycle, vm, label, "started", tag
                    else:
                        yield cycle, vm, label, "active at first sample", tag
                elif state & mask:
                    if launched:
                        yield cycle, vm, label, "launched while busy", tag
                    if launched or tag != pcore_start[vm]:
                        multiple[vm] = True
                elif was_busy:
                    # One busy bit cannot identify each task's completion.
                    if multiple[vm] or tag != pcore_start[vm]:
                        yield cycle, vm, label, "idle", 0
                    else:
                        yield cycle, vm, label, "ended", tag
                continue
            if last_state is None:
                if state & mask:
                    yield cycle, vm, label, "active at first sample", tag
            elif (last_state ^ state) & mask:
                yield cycle, vm, label, "started" if state & mask else "ended", tag
        last_state = state


def _event_text(unit, action):
    if unit == "Transfer":
        return "Transfer  %s -> %s" % (_endpoint(action >> 2), _endpoint(action >> 11))
    return unit + " " + action if unit else action


def _timeline(entries, preceding=None):
    for cycle, vm, unit, action, tag in _events(entries, preceding):
        yield cycle, vm, _event_text(unit, action), tag


def _drain(inferior, entries, flags, clear):
    # A LOG read pops once and latches all four auxiliary registers.
    # Bound the operation even if another producer is still running.
    count = _LOG_LIMIT if flags is None else flags & 127
    for _ in range(count):
        word = _read(inferior, _LOG)
        if not word:
            return
        param = _read(inferior, _TIME)
        transfer = pcore = fpu = 0
        if flags is not None and not clear:
            if word & 3 == 1:
                transfer = _read(inferior, _TIME, 1)
            if word & 3 in (1, 3):
                pcore = _read(inferior, _TIME, 2)
                fpu = _read(inferior, _TIME, 3)
        entries.append((word, param, transfer, pcore, fpu))


def _snapshot_entry(inferior, age):
    word = _read(inferior, _LOG, age)
    if not word:
        raise gdb.GdbError("Snapshot invalidated during read. Retry the command.")
    kind = word & 3
    param = _read(inferior, _TIME, 4)
    transfer = _read(inferior, _TIME, 5) if kind == 1 else 0
    pcore = _read(inferior, _TIME, 6) if kind in (1, 3) else 0
    fpu = _read(inferior, _TIME, 7) if kind in (1, 3) else 0
    return word, param, transfer, pcore, fpu


def _show(entries, labels, preceding=None):
    gdb.write("   Cycle  VM  %-40s  Source\n" % "Event")
    ends = _transfer_ends(entries)
    starts = _first_writes(entries)
    for cycle, vm, event, tag in _timeline(entries, preceding):
        source = labels.get(tag, "tag %d" % tag) if tag else ""
        if event.startswith("Transfer  ") and cycle in starts:
            source += "  [first DP write %d, pending %d cycles]" % (starts[cycle], starts[cycle] - cycle)
        if event.startswith("Transfer  ") and cycle in ends:
            read, write = ends[cycle]
            source += "  [read end %s, write end %s]" % ("?" if read is None else read, write)
        gdb.write(("%8s  %2s  %-40s  %s" % (cycle, vm, event, source)).rstrip() + "\n")


def _notice(warnings, text):
    if warnings is None:
        gdb.write(text + "\n")
    else:
        warnings.append(text)


def _read_snapshot(inferior, flags, limit, warnings=None):
    # The RISC-V is stopped, but the accelerator can still drain. Wait
    # briefly for activity to settle, then allow inspection even if stuck.
    deadline = time.monotonic() + 0.05
    while flags & _BUSY and flags & _RECORDING and time.monotonic() < deadline:
        time.sleep(0.001)
        flags = _trace_status(inferior)
        if flags is None or not flags & _SNAPSHOT:
            raise gdb.GdbError("Trace hardware changed during inspection.")
    # One atomic read pins pages and returns the matching count and flags.
    snap = _read(inferior, _FREE, 2)
    if snap >> 16 != 0x5a33 or not snap & _PRESENT:
        raise gdb.GdbError("Snapshot unavailable. Check the loaded bitstream.")
    if snap & _BUSY and snap & _RECORDING:
        _notice(warnings, "Accelerator still active. Later events may appear in the next snapshot.")
    total = snap & _LOG_LIMIT
    if not total:
        _notice(warnings, "Trace history empty.")
        if warnings is None:
            return
    if snap & _WRAPPED:
        _notice(warnings, "Ring wrapped. Older records were overwritten.")
    count = min(limit, total)
    entries = _SnapshotEntries(_snapshot_entry(inferior, age) for age in range(count, 0, -1))
    entries.flags = snap & 0xffff
    if snap & _MARKER_FAULT:
        _notice(warnings, "Completion monitor lost synchronization. Reset before measuring transfers.")
    if snap & _COMPACT:
        _notice(warnings, "Compact capture. Memory busy edges are sampled only at transaction events.")
    preceding = None
    for age in range(count + 1, total + 1):
        previous = _snapshot_entry(inferior, age)
        if previous[0] & 3 in (1, 3):
            preceding = previous
            break
    return entries, preceding, total


def _snapshot_labels(warnings=None):
    try:
        labels = _load_map(gdb.current_progspace().filename)
    except (OSError, ValueError, struct.error) as exc:
        raise gdb.GdbError("Cannot load trace map. History preserved. %s" % exc)
    if not labels:
        _notice(warnings, "No .zta.trace map in the ELF. Showing any tags numerically.")
    return labels


def _snapshot(inferior, flags, limit):
    snapshot = _read_snapshot(inferior, flags, limit)
    if snapshot is None:
        return
    entries, preceding, total = snapshot
    labels = _snapshot_labels()
    count = len(entries)
    gdb.write("Showing newest %d of %d records, oldest first. Cycles relative to first timed record.\n"
              % (count, total))
    _show(entries, labels, preceding)


def _record_limit(number, usage):
    if number is not None and not re.fullmatch(r"[0-9]{1,3}", number):
        raise gdb.GdbError(usage)
    limit = int(number) if number is not None else _LOG_LIMIT
    if not 1 <= limit <= _LOG_LIMIT:
        raise gdb.GdbError(usage)
    return limit


def _log(number=None, clear=False):
    """Usage: zta log [N]. Inspect the newest 1..127 records (default all)."""
    limit = _record_limit(number, _log.__doc__)
    inferior = _target()
    flags = _trace_status(inferior)
    if flags is not None and flags & _SNAPSHOT:
        if not flags & _PRESENT:
            raise gdb.GdbError("Trace hardware disabled in this bitstream.")
        if clear:
            _direct_control(inferior, 1)
            gdb.write("Trace history cleared. Recording state unchanged.\n")
        else:
            _snapshot(inferior, flags, limit)
        return
    if number is not None:
        raise gdb.GdbError("Indexed snapshots require the updated bitstream. FIFO preserved.")
    # Preserve the original explicit stop/read workflow on older images.
    labels = {}
    if flags is not None:
        if not flags & 0x200:
            raise gdb.GdbError("Trace hardware disabled in this bitstream.")
        if flags & 256:
            raise gdb.GdbError("Trace still recording. Use 'zta log off' and wait for it to stop.")
        if flags & 128:
            gdb.write("Ring wrapped. Older records were overwritten.\n")
        if not clear and flags & 127:
            try:
                labels = _load_map(gdb.current_progspace().filename)
            except (OSError, ValueError, struct.error) as exc:
                raise gdb.GdbError("Cannot load trace map. FIFO preserved. %s" % exc)
            if not labels:
                gdb.write("No .zta.trace map in the ELF. Showing any tags numerically.\n")
    entries = []
    try:
        _drain(inferior, entries, flags, clear)
    except (gdb.GdbError, KeyboardInterrupt):
        gdb.write("Read interrupted. The FIFO may have advanced past the last complete record.\n")
        raise
    finally:
        if entries:
            count = len(entries)
            suffix = "" if count == 1 else "s"
            if clear:
                gdb.write("Discarded %d log record%s.\n" % (count, suffix))
            else:
                gdb.write("Consumed %d record%s. Cycles relative to first timed record.\n" % (count, suffix))
                _show(entries, labels)
            if flags is None and count == _LOG_LIMIT:
                gdb.write("Legacy capture limit reached. Events may be missing.\n")
    if not entries:
        gdb.write("Log FIFO empty.\n")
        if not clear and flags is None:
            gdb.write(_config_hint() + "Check the bitstream, LOG_ENABLED=TRUE and the capture window.\n")


# Profiles measure sampled state over [t[i], t[i+1]). No interval is
# extrapolated from the last sample to the time the CPU stopped.
def _mask(label=None, vm=None):
    return sum(1 << bit for bit, (owner, name) in enumerate(_ACTIVITY)
               if (vm is None or vm == owner) and (label is None or name == label))


_PCORE, _FPU = _mask("PCORE"), _mask("FPU")
_DDR = _mask("DDR read") | _mask("DDR write")
_ENGINES = ("PCORE", "FPU", "DDR read", "DDR write",
            "PCORE read", "PCORE write", "SRAM read", "SRAM write")
_ENGINE_MASKS = [(name, _mask(name)) for name in _ENGINES]


def _profile_config():
    """The trace carries endpoint widths but no clock or physical DP bus width."""
    config = _sw_dir().parent / "HW" / "src" / "config.vhd"
    try:
        text = config.read_text(encoding="utf-8", errors="replace")
    except OSError:
        text = ""

    def integer(name):
        match = re.search(r"^\s*constant\s+" + name + r"\s*:\s*integer\s*:=\s*([0-9][0-9_]*)\s*;",
                          text, re.I | re.M)
        return int(match[1].replace("_", "")) if match else None

    hz = integer("main_clock_c")
    log_bytes = integer("INTERNAL_BUS_LOG2_WIDTH")
    bits = 8 << log_bytes if log_bytes is not None and log_bytes <= 8 else 128
    if hz:
        return hz, "config.vhd", bits
    # A VHDL expression is not a decimal literal. Use the mirrored ZTA
    # parameter also when a firmware checkout lacks the hardware sources.
    try:
        header = (_sw_dir() / "base/config.h").read_text(encoding="utf-8", errors="replace")
    except OSError:
        header = ""
    # Require a complete literal. The first number of an expression like
    # "100 * 1000000" on its own would silently give the wrong units.
    header = re.sub(r"/\*.*?\*/|//[^\n]*", " ", header, flags=re.S)
    match = re.search(r"^\s*#\s*define\s+MAIN_CLOCK_HZ\s+([0-9]+)[uUlL]*\s*$", header, re.M)
    if match and int(match[1]):
        return int(match[1]), "config.h", bits
    return 125000000, "assumed", bits


def _busy(spans, mask):
    return sum(end - start for start, end, state in spans if state & mask)


def _engine_totals(spans):
    # A busy interval counts once, even when both HARTs use the same engine.
    return [[name, _busy(spans, mask)] for name, mask in _ENGINE_MASKS]


def _percent_table(title, duration, rows):
    gdb.write("%-26s %10s %9s\n" % (title, "Cycles", "% time"))
    for name, ticks in rows:
        gdb.write("%-26s %10d %8.1f%%\n" % (name, ticks, 100.0 * ticks / duration))


def _utilization(usage, bits):
    def percent(bounds):
        if not bounds or bounds["low"] is None:
            return "-"
        lo, hi = ("%.1f" % bounds[k] for k in ("low", "high"))
        return (lo if lo == hi else lo + "-" + hi) + "%"

    gdb.write("%-18s %11s %8s %14s %14s\n" %
              ("Engine", "Busy cycles", "% busy", "% active", "% bandwidth"))
    for name, row in usage.items():
        gdb.write("%-18s %11d %7.1f%% %14s %14s\n" %
                  (name, row["cycles"], row["percent"], percent(row.get("activeTime")), percent(row.get("bus"))))
    gdb.write("Transfer activity excludes pending time. Bandwidth weights active cycles by endpoint width / %d bits.\n" % bits)
    gdb.write("Busy time includes pending. Read starts are estimated. Ranges cover missing timing or width information.\n")
    gdb.write("Each row combines both VMs. Concurrent rows can add up to more than 100%.\n")


def _overlaps(spans, duration):
    pairs = (("PCORE + DDR", _PCORE, _DDR), ("PCORE + FPU", _PCORE, _FPU),
             ("FPU + DDR", _FPU, _DDR), ("VM0 + VM1", _mask(vm=0), _mask(vm=1)))
    rows = [(name, sum(b - a for a, b, s in spans if s & left and s & right))
            for name, left, right in pairs]
    rows.append(("All monitored units idle", sum(b - a for a, b, s in spans if not s)))
    _percent_table("Overlap", duration, rows)
    gdb.write("DDR includes reads and writes. VM activity includes compute and local memory.\n")


def _idle_gaps(spans, mask):
    """Group contiguous idle spans even if another engine changes state."""
    gap = []
    for span in spans:
        if not span[2] & mask:
            gap.append(span)
        elif gap:
            yield gap
            gap = []
    if gap:
        yield gap


def _stalls(spans, duration):
    gdb.write("Idle gaps in cycles. Concurrent activity alone cannot establish a stall cause.\n")
    engines = [(name, mask) for name, mask in _ENGINE_MASKS[:2] if _busy(spans, mask)]
    if not engines:
        engines = [("Compute", _PCORE | _FPU)]
    found = False
    for name, mask in engines:
        for gap in _idle_gaps(spans, mask):
            start, end = gap[0][0], gap[-1][1]
            edge = " (window edge)" if start == 0 or end == duration else ""
            gdb.write("%s idle  %d -> %d  %d cycles%s\n" % (name, start, end, end - start, edge))
            activity = [(unit, _busy(gap, bits)) for unit, bits in _ENGINE_MASKS]
            activity.append(("All idle", sum(b - a for a, b, s in gap if not s)))
            gdb.write("  " + ", ".join("%s %d" % (unit, n) for unit, n in activity if n) + "\n")
            found = True
    if not found:
        gdb.write("No idle gaps for the compute engines active in this window.\n")


def _runs(samples, preceding, vm, engine):
    """One interval per busy bit. Preserve all launches sharing that interval."""
    mask = _mask(engine, vm)
    index = 3 if engine == "PCORE" else 4
    previous = preceding[1] if preceding is not None else None
    start = None
    for cycle, entry in samples:
        word, state = entry[:2]
        tag = (entry[index] >> (16 * vm)) & 0xffff
        launch = engine == "PCORE" and bool(word & (1 << (30 + vm)))
        if state & mask:
            if start is None:
                start = cycle
                tags = [tag]
                # A retained prior busy bit proves this interval is clipped,
                # even if the first visible sample accepted another launch.
                left = not launch if previous is None else bool(previous & mask)
                if left and preceding is not None:
                    prior = (preceding[index] >> (16 * vm)) & 0xffff
                    if launch or prior != tag:
                        tags.insert(0, prior)
            elif launch or tag != tags[-1]:
                tags.append(tag)
        elif start is not None:
            if launch or tag != tags[-1]:
                tags.append(tag)
            yield start, cycle, tags, left, False
            start = None
        previous = state
    if start is not None:
        yield start, samples[-1][0], tags, left, True


def _by_source(samples, preceding, labels):
    def source(tag):
        return labels.get(tag, "tag %d" % tag) if tag else "untagged"

    complete, excluded, transfers = {}, [], {}
    for engine in ("PCORE", "FPU"):
        for vm in (0, 1):
            for start, end, tags, left, right in _runs(samples, preceding, vm, engine):
                reasons = []
                if left:
                    reasons.append("partial start")
                if right:
                    reasons.append("partial end")
                if len(tags) > 1:
                    reasons.append("overlap or tag change")
                if not tags[0]:
                    reasons.append("untagged")
                if reasons:
                    names = ", ".join(source(t) for t in tags)
                    excluded.append((start, end, engine, vm, names, ", ".join(reasons)))
                else:
                    key = engine, source(tags[0])
                    complete.setdefault(key, []).append(end - start)

    gdb.write("Complete single-source busy intervals (cycles, both VMs)\n")
    fmt = "%-24s %-7s %5s %8s %8s %9s %9s\n"
    gdb.write(fmt % ("Source", "Engine", "Count", "Min", "Max", "Avg", "Total"))
    for (engine, name), times in sorted(complete.items()):
        gdb.write(fmt % (name, engine, len(times), min(times), max(times),
                         "%.1f" % (sum(times) / len(times)), sum(times)))
    if not complete:
        gdb.write("No complete single-source intervals.\n")
    if excluded:
        gdb.write("Excluded from source timing\n")
        for a, b, engine, vm, names, reason in sorted(excluded):
            gdb.write("  %s VM%d  %d -> %d  %s  (%s)\n" % (engine, vm, a, b, names, reason))

    for _, entry in samples:
        word, _, tag = entry[:3]
        if (word & 3) == 1:
            name = source(tag)
            transfers[name] = transfers.get(name, 0) + 1
    if transfers:
        gdb.write("Transfer issues by source\n")
        for name, count in sorted(transfers.items()):
            gdb.write("  %-24s %5d\n" % (name, count))


def _transfer_item(at, vm, word, tag, src):
    bars, route = [], []
    for bits, direction in ((word >> 2, "read"), (word >> 11, "write")):
        bus, lanes, size, _ = _port(bits)
        if bus == "bus3":
            return None
        unit = bus + " " + direction
        route.append("Scratch" if bus == "SRAM" else bus)
        bars.append(dict(port=bus, unit=unit, lane="%s %s" % (vm, unit),
                         dataBits=8 * size, busBits=8 * size * lanes))
    return dict(at=at, vm=vm, src=src, tag=tag, transfer=True, bars=bars, route=" → ".join(route))


def _resolve_transfer(item, windows, end, starts, ends):
    """Resolve each endpoint independently. Only a paired completion gives a duration."""
    at, vm = item["at"], item["vm"]
    write = starts.get(at) if starts is not None else None
    bounds = []
    for bar in item["bars"]:
        unit = bar["unit"]
        port = ("-" if bar["port"] == "DDR" else vm, unit)
        bounds.append(next((w for w in windows.get(port, ())
                            if w["from"] <= at < w.get("to", end + 1)), None))
    # Destination idle can bound a read. A write can drain past source idle.
    if all(bounds) and bounds[1].get("to", end + 1) < bounds[0].get("to", end + 1):
        bounds[0] = bounds[1]
    for i, (bar, bound) in enumerate(zip(item["bars"], bounds)):
        bar.update(until=at, bound=None)
        if ends is not None:
            finish = ends.get(at, (None, None))[i]
            if finish is not None and at <= finish <= end:
                bar.update(until=finish, bound="end", duration=finish - at)
            continue
        if starts is not None and (write is None or not at <= write <= end):
            continue  # Missing or superseded issue. Never borrow another transfer's busy time.
        if bound:
            if "to" in bound:
                bar.update(until=bound["to"], bound=bound["unit"] + " idle")
            else:
                bar.update(until=end, bound="trace edge")
        if starts is None:
            continue
        estimated = i == 0
        first = max(at, write - _READ_LEAD) if estimated else write
        if estimated and bound and first >= bar["until"]:
            continue  # Fill or a stall can make write minus four later than source idle.
        if not bound or bar["until"] < first:
            bar.update(until=end, bound="trace edge")
        bar["pending"] = dict(start=first, cycles=first - at, estimated=estimated)


def _activity_items(events, labels, end, starts=None, ends=None):
    """Each launch and transfer has its own identity, even for repeated LOG IDs."""
    items, windows, opened = [], {}, {}
    for at, vm, unit, action, tag in events:
        if not unit:
            continue
        src = labels.get(tag, "tag %d" % tag) if tag else ""
        if unit == "Transfer":
            item = _transfer_item(at, vm, action, tag, src)
            if item:
                items.append(item)
            continue
        port = (vm, unit)
        closing = action in ("idle", "ended")
        if unit not in ("PCORE", "FPU"):
            spans = windows.setdefault(port, [])
            if not closing:
                spans.append({"from": at, "unit": unit})
            elif spans and "to" not in spans[-1]:
                spans[-1]["to"] = at
            else:
                spans.append({"from": 0, "to": at, "unit": unit})
            continue
        if not closing:
            bar = dict(unit=unit, lane="%s %s" % port, until=end, bound="trace edge")
            start = None if action == "active at first sample" else at
            item = dict(at=start, vm=vm, src=src, tag=tag, bars=[bar])
            items.append(item)
            opened.setdefault(port, []).append(item)
            continue
        launches = opened.pop(port, [])
        for item in launches:
            bar = item["bars"][0]
            bar.update(until=at, bound=unit + " idle")
            if len(launches) == 1 and action == "ended" and (not tag or item["tag"] == tag):
                bar["bound"] = "end"
                if item["at"] is not None:
                    item["duration"] = at - item["at"]

    # A status edge and an issue can share a record. Resolve after all edges
    # are known. A later issue alone is never evidence of data or completion.
    following = {}
    for item in reversed(items):
        if item.get("transfer"):
            _resolve_transfer(item, windows, end, starts, ends)
        for bar in item["bars"]:
            if "pending" in bar:
                first = bar["pending"]["start"]
                # One physical port per direction, shared across HARTs.
                nxt = following.get(bar["unit"])
                if nxt is not None and first < nxt < bar["until"]:
                    bar.update(until=nxt, bound="next data")
                following[bar["unit"]] = first
            bar["span"] = bar["until"] - (item["at"] or 0)
            if "pending" in bar:
                bar["pending"]["fraction"] = (bar["pending"]["cycles"] / bar["span"]
                                               if bar["span"] else 0)
    # Assign concurrent instances to different rows. The renderer only
    # needs to scale the supplied positions to its viewport.
    slots = {}
    for item in items:
        for bar in item["bars"]:
            lane = slots.setdefault(bar["lane"], [])
            slot = next((i for i, t in enumerate(lane) if t <= (item["at"] or 0)), len(lane))
            if slot == len(lane):
                lane.append(bar["until"])
            else:
                lane[slot] = bar["until"]
            bar["slot"] = slot
    return items


def _time_scale(items, end, hz):
    """Supply all times used in labels, including durations and the ruler."""
    ticks = {0, end}
    for item in items:
        ticks.update((item["at"], item.get("duration")))
        for bar in item["bars"]:
            ticks.update((bar["until"], bar.get("duration")))
            if "pending" in bar:
                ticks.update((bar["pending"]["start"], bar["pending"]["cycles"]))
    return {t: t * 1e6 / hz for t in ticks if t is not None}


def _sample_spans(entries):
    timed = [(cycle, e) for cycle, e in _cycles(entries) if cycle is not None]
    spans = [(a, b, row[1] & 0x3fff) for (a, row), (b, _) in zip(timed, timed[1:]) if b > a]
    return timed, spans


def _bus_usage(spans, mask, issues, gaps, bits, duration):
    """Weight only the solid portions of transfer bars on this physical port.

    Pending on one HART can overlap data on the other. Switch owners at
    first data, never subtract summed pending times from a shared busy bit.
    """
    runs = []
    for a, b, state in spans:
        if not state & mask:
            continue
        if runs and runs[-1][1] == a and a not in gaps:
            runs[-1][1] = b
        else:
            runs.append([a, b])

    weighted = active = unknown = 0
    for start, stop in runs:
        # An issue without a matching first write gives no usable start.
        # Preserve that uncertainty until the next observed handoff. The
        # same applies to work already in flight at the capture boundary.
        changes = []
        for issue, bar in issues:
            if not start <= issue < stop:
                continue
            if not changes and issue - start > _ISSUE_LAG:
                changes.append((start, stop, None))
            if "pending" not in bar:
                changes.append((issue, stop, None))
                continue
            first = bar["pending"]["start"]
            changes.append((first, bar["until"], min(bar["busBits"], bits)))

        if not changes:
            unknown += stop - start
            continue
        # Clip to busy, idle, logging gaps and the next data handoff. In
        # particular, leave [busy start, first data) out of both bounds.
        changes.sort(key=lambda c: c[0])
        changes.append((stop, stop, None))
        for (first, until, width), (handoff, _, _) in zip(changes, changes[1:]):
            ticks = max(0, min(stop, until, handoff) - first)
            if width is None:
                unknown += ticks
            else:
                active += ticks
                weighted += ticks * width

    capacity = duration * bits
    available = active > 0 or unknown == 0
    return dict(bits=bits, activeCycles=active, unknownCycles=unknown,
                low=100.0 * weighted / capacity if available else None,
                high=100.0 * (weighted + unknown * bits) / capacity if available else None)


def _activity_usage(entries, spans, items, engines, bits, duration):
    if not engines:
        return {}
    issues = {}
    for item in items:
        if item.get("transfer"):
            for bar in item["bars"]:
                issues.setdefault(bar["unit"], []).append((item["at"], bar))
    # A PRINT can displace a descriptor. A logging gap or a simultaneous
    # issue can also hide a width change, even when busy stays asserted.
    gaps = set()
    interrupted = False
    for at, entry in _cycles(entries):
        if at is None:
            interrupted = True
        elif interrupted or entry[1] & (1 << 14):
            gaps.add(at)
            interrupted = False
    usage = {}
    for name, ticks in engines:
        row = dict(cycles=ticks, percent=100.0 * ticks / duration)
        if name not in ("PCORE", "FPU"):
            bus = _bus_usage(spans, _mask(name), issues.get(name, ()), gaps, bits, duration)
            row["bus"] = bus
            # The same solid intervals contribute to both percentages. Only
            # bandwidth scales them by the width of each transfer endpoint.
            active = bus["activeCycles"]
            row["activeTime"] = dict(low=100.0 * active / duration if bus["low"] is not None else None,
                                     high=100.0 * (active + bus["unknownCycles"]) / duration
                                     if bus["high"] is not None else None)
        usage[name] = row
    return usage


def _activity_data(entries, preceding, total, labels, warnings, config=None):
    flags = entries.flags
    timed, spans = _sample_spans(entries)
    end = timed[-1][0] if timed else 0
    hz, origin, bits = config or _profile_config()
    events = list(_events(entries, preceding))
    starts = _first_writes(entries) if flags & _FIRST_WRITES else None
    ends = _transfer_ends(entries) if flags & _COMPLETIONS else None
    items = _activity_items(events, labels, end, starts, ends)
    unknown = any((e[0] & 3) == 0 for e in entries)
    compact = bool(flags & _COMPACT)
    note = ""
    if not entries:
        note = "No events yet." if flags & _RECORDING else "Trace recording is stopped."
    elif unknown:
        note = "Unknown record. Engine statistics unavailable."
        warnings.append(note)
    elif flags & _MARKER_FAULT:
        note = "Completion monitor fault. Reset the target to restore timing."
    elif flags & _BUSY:
        note = "Accelerator still active. Some timings may be missing."
    elif compact:
        note = "Compact transaction capture"
    elif not end:
        note = "Waiting for two distinct timestamps."
    rows = [[at, vm, _event_text(unit, action), labels.get(tag, "tag %d" % tag) if tag else ""]
            for at, vm, unit, action, tag in events]
    # Use the entire captured window, including busy spans that started before
    # the oldest transaction. Bar lengths can overlap or have estimated ends.
    engines = [] if compact or unknown or not end else _engine_totals(spans)
    usage = _activity_usage(entries, spans, items, engines, bits, end)
    return dict(items=items, rows=rows, cycles=end, hz=hz, clockSource=origin, engines=engines, usage=usage,
                microseconds=_time_scale(items, end, hz), readLeadCycles=_READ_LEAD,
                records=len(entries), available=total, timed=len(timed), wrapped=bool(flags & _WRAPPED),
                recording=bool(flags & _RECORDING), compact=compact, firstWrites=starts is not None,
                ends=ends is not None, note=note, warnings=warnings)


def _profile_target():
    inferior = _target()
    flags = _trace_status(inferior)
    if flags is None or not flags & _SNAPSHOT:
        raise gdb.GdbError("Profiling requires snapshot hardware. Legacy FIFO preserved.")
    if not flags & _PRESENT:
        raise gdb.GdbError("Trace hardware disabled in this bitstream.")
    return inferior, flags


def _activity_snapshot(limit=_LOG_LIMIT):
    """One non-destructive snapshot for both GDB clients. Keep stdout clean for JSON."""
    inferior, flags = _profile_target()
    warnings = []
    entries, preceding, total = _read_snapshot(inferior, flags, limit, warnings)
    labels = _snapshot_labels(warnings) if entries else {}
    return _activity_data(entries, preceding, total, labels, warnings)


_PENDING_SCHEMA = "zta.pending.v1"


def _pending_stats(values):
    known = [n for n in values if n is not None]
    return dict(count=len(values), measured=len(known), missing=len(values) - len(known),
                min_cycles=min(known, default=None), max_cycles=max(known, default=None),
                avg_cycles=sum(known) / len(known) if known else None,
                total_cycles=sum(known) if known else None)


def _pending_report(trace):
    """Count each issue once. Read estimates never enter measured totals."""
    transfers, groups = [], {}
    for item in trace["items"]:
        if not item.get("transfer"):
            continue
        read, write = item["bars"]
        rp, wp = read.get("pending", {}), write.get("pending", {})
        key = (item["tag"], item["vm"], read["port"], write["port"])
        desc = dict(log_id=key[0], hart=key[1], source=item["src"] or None,
                    src=key[2], dst=key[3])
        transfers.append(dict(desc, issue_cycle=item["at"], first_write_cycle=wp.get("start"),
                              pending_cycles=wp.get("cycles"), estimated_first_read_cycle=rp.get("start"),
                              estimated_read_pending_cycles=rp.get("cycles"),
                              read_bus_bits=read["busBits"], read_data_bits=read["dataBits"],
                              write_bus_bits=write["busBits"], write_data_bits=write["dataBits"]))
        groups.setdefault(key, (desc, []))[1].append(wp.get("cycles"))
    summary = [dict(desc, **_pending_stats(values)) for desc, values in groups.values()]
    summary.sort(key=lambda g: (g["total_cycles"] is None, -(g["total_cycles"] or 0),
                                g["log_id"], g["hart"], g["src"], g["dst"]))
    window = {k: trace[k] for k in ("records", "available", "timed", "cycles", "hz",
                                     "wrapped", "recording", "compact")}
    window.update(clock_source=trace["clockSource"], timer_bits=17)
    warnings = list(trace["warnings"])
    if not trace["firstWrites"]:
        warnings.append("First DP writes unavailable on this bitstream. Pending time is unknown.")
    return dict(schema=_PENDING_SCHEMA, window=window, first_writes=trace["firstWrites"],
                read_lead_cycles=trace["readLeadCycles"], warnings=warnings,
                summary=_pending_stats([t["pending_cycles"] for t in transfers]),
                groups=summary, transfers=transfers)


def _print_pending(report):
    stats = report["summary"]
    gdb.write("Pending from issue to first accepted DP write (cycles). "
              "%d measured, %d unknown.\n" % (stats["measured"], stats["missing"]))
    if not stats["count"]:
        gdb.write("No transfer issues in this window.\n")
        return
    gdb.write("%-22s %5s %4s %-13s %5s %5s %7s %8s %7s %9s\n" %
              ("Source", "ID", "HART", "Route", "Known", "Miss", "Min", "Avg", "Max", "Total"))
    for g in report["groups"]:
        values = ["-"] * 4
        if g["measured"]:
            values = [g["min_cycles"], "%.1f" % g["avg_cycles"], g["max_cycles"], g["total_cycles"]]
        gdb.write("%-22s %5d %4d %-13s %5d %5d %7s %8s %7s %9s\n" %
                  (g["source"] or "-", g["log_id"], g["hart"], g["src"] + "->" + g["dst"],
                   g["measured"], g["missing"], *values))
    gdb.write("Includes startup and queue time. Overlapping waits add to totals. "
              "Use --json for individual transfers and read estimates.\n")


def _profile_pending(*args):
    """Usage: zta profile pending [N] [--json]. Measure issue to first DP write, newest 1..127 records."""
    options = [a for a in args if a in ("--json", "json")]
    numbers = [a for a in args if a not in options]
    if len(options) > 1 or len(numbers) > 1:
        raise gdb.GdbError(_profile_pending.__doc__)
    try:
        limit = _record_limit(numbers[0] if numbers else None, _profile_pending.__doc__)
        report = _pending_report(_activity_snapshot(limit))
    except (gdb.GdbError, gdb.error, OSError) as exc:
        if not options:
            raise
        report = dict(schema=_PENDING_SCHEMA, error=str(exc))
    if options:
        gdb.write(json.dumps(report, separators=(",", ":"), allow_nan=False) + "\n")
        return
    for warning in report["warnings"]:
        gdb.write(warning + "\n")
    w = report["window"]
    gdb.write("Newest %d of %d records. %d cycles at %g MHz (%s).\n" %
              (w["records"], w["available"], w["cycles"], w["hz"] / 1e6, w["clock_source"]))
    _print_pending(report)


def _profile(number=None, view="summary"):
    """Usage: zta profile [source|overlap|stalls|pending|all] [N]. Profile the newest 1..127 records."""
    limit = _record_limit(number, _profile.__doc__)
    inferior, flags = _profile_target()
    snapshot = _read_snapshot(inferior, flags, limit)
    if snapshot is None:
        if not flags & _RECORDING:
            gdb.write("Recording is stopped. Use 'zta log on' before running the workload.\n")
        return
    entries, preceding, total = snapshot
    if any((entry[0] & 3) == 0 for entry in entries):
        raise gdb.GdbError("Unknown trace record. Cannot profile this window.")
    if entries.flags & _COMPACT and view != "source":
        raise gdb.GdbError("Compact trace omits memory busy edges. Use zta profile source or "
                           "zta profile pending, or reset for full capture.")
    samples, spans = _sample_spans(entries)
    if len(samples) < 2 or not samples[-1][0]:
        gdb.write("Need two timed records at distinct cycles. Try a larger window or run longer.\n")
        return
    duration = samples[-1][0]
    config = _profile_config()
    hz, origin, bits = config
    gdb.write("Newest %d of %d records, %d timed. %d cycles (%.3f us at %g MHz, %s).\n" %
              (len(entries), total, len(samples), duration, duration * 1e6 / hz, hz / 1e6, origin))
    gdb.write("17-bit timer assumes less than 131072 cycles between timed records.\n")
    labels = _snapshot_labels() if view in ("source", "all") else {}
    if view in ("summary", "all"):
        trace = _activity_data(entries, preceding, total, labels, [], config)
        _utilization(trace["usage"], bits)
    if view in ("source", "all"):
        _by_source(samples, preceding, labels)
    if view in ("overlap", "all"):
        _overlaps(spans, duration)
    if view in ("stalls", "all"):
        _stalls(spans, duration)
    if view == "all":
        report = _pending_report(trace)
        for warning in report["warnings"]:
            gdb.write(warning + "\n")
        _print_pending(report)


# Scratch addresses in .m code are byte offsets. The RISC-V data bus
# exposes both 16 KiB banks through a read-only AXI window.
_SRAM_BASE = 0x40000000
_SRAM_SIZE = 32768
_INSPECT_PORT = _BASE + (_FREE << 9) + 16
_INSPECT_ID = 0x5a51
_XREG_CAP = 1 << 4
_XREG_REQUEST = 1 << 20
_IMU_CAP = 1 << 5
_IMU_REQUEST = _XREG_REQUEST | (1 << 18)
_IMU_KINDS = ("int", "uint", "ptr")
_TYPES = {"i8": "b", "u8": "B", "x8": "B", "i16": "h", "u16": "H", "x16": "H",
          "i32": "i", "u32": "I", "x32": "I", "fp16": "e", "bf16": "H", "fp32": "f"}


def _number(text, what):
    if not re.fullmatch(r"(?:[0-9]{1,10}|0[xX][0-9a-fA-F]{1,8})", text):
        raise gdb.GdbError("Expected a nonnegative decimal or hex %s." % what)
    return int(text, 16 if text.lower().startswith("0x") else 10)


def _inspect_idle(inferior, wait=False):
    """Require quiet hardware. CPU halt alone does not stop the accelerator."""
    deadline = time.monotonic() + 0.1
    quiet = 0
    while True:
        flags = _trace_status(inferior)
        if flags is None or (flags & (_SNAPSHOT | _PRESENT)) != (_SNAPSHOT | _PRESENT):
            raise gdb.GdbError("Inspection requires the snapshot build with LOG_ENABLED.")
        if not flags & _BUSY and _free(inferior) == 127:
            quiet += 1
            if not wait or quiet == 2:
                return
            continue
        quiet = 0
        if not wait or time.monotonic() >= deadline:
            raise gdb.GdbError("Accelerator busy. Retry at an idle breakpoint.")
        time.sleep(0.001)


def _values(raw, fmt):
    for (value,) in struct.iter_unpack("<" + _TYPES[fmt], raw):
        if fmt.startswith("x"):
            yield "0x%0*x" % (int(fmt[1:]) // 4, value)
        elif fmt == "bf16":
            yield "%.7g" % struct.unpack("<f", struct.pack("<I", value << 16))[0]
        elif fmt.startswith("fp"):
            yield "%.9g" % value
        else:
            yield str(value)


def _dump(raw, fmt, first, step):
    values = list(_values(raw, fmt))
    width = max(map(len, values))
    cols = 8
    while cols > 1 and 13 + cols * (width + 1) >= (gdb.parameter("width") or 80):
        cols //= 2
    for i in range(0, len(values), cols):
        prefix = "0x%08x" % (first + i * step) if step else "[%d]" % (first + i)
        gdb.write("%-11s %s\n" % (prefix, " ".join(v.rjust(width) for v in values[i:i+cols])))


def _sram(offset, count="8", fmt="x32"):
    """Usage: zta sram BYTE_OFFSET [COUNT [TYPE]]
Read scratch with a byte offset or a RISC-V address in 0x40000000..0x40007fff.
COUNT is elements (default 8). TYPE is x32 (default), x16, x8, i8, u8, i16,
u16, i32, u32, fp16, bf16 or fp32. Example: zta sram 0x3000 8 fp32."""
    offset = _number(offset, "address")
    if offset >= _SRAM_BASE:
        offset -= _SRAM_BASE
    count = _number(count, "count")
    if fmt not in _TYPES:
        raise gdb.GdbError(_sram.__doc__)
    size = struct.calcsize("<" + _TYPES[fmt])
    stop = offset + size * count
    if not 1 <= count <= 256 or stop > _SRAM_SIZE or offset % size:
        raise gdb.GdbError("Use 1..256 elements aligned to %d bytes within 32 KiB of SRAM." % size)
    inferior = _target()
    _inspect_idle(inferior, wait=True)
    # Always use aligned word transactions, including for byte and halfword views.
    raw = bytearray()
    for pos in range(offset & ~3, stop, 4):
        raw.extend(inferior.read_memory(_SRAM_BASE + pos, 4))
    _inspect_idle(inferior)
    gdb.write("SRAM +0x%04x   count %d   %s   byte addresses\n" % (offset, count, fmt))
    _dump(raw[offset % 4:offset % 4 + count * size], fmt, _SRAM_BASE + offset, size)


def _pcore_status(inferior):
    status = _read(inferior, _FREE, 4)
    if status >> 16 != _INSPECT_ID:
        raise gdb.GdbError("PCORE readback needs the Step 5 FPGA build. No request sent.")
    return status


def _probe(inferior, address, previous):
    # Only write the readback selector. Never touch the DP templates, VM,
    # run register, scratch, or program data. Alternate bit 23 for freshness.
    seq = (previous ^ 8) & 8
    command = 0x5a000000 | (seq << 20) | address
    inferior.write_memory(_INSPECT_PORT, command.to_bytes(4, "little"))
    deadline = time.monotonic() + 0.25
    while True:
        status = _pcore_status(inferior)
        if (status & 8) == seq:
            state = status & 7
            if state == 2:
                break
            if state == 3:
                raise gdb.GdbError("PCORE port busy or invalid response. Retry at an idle breakpoint.")
            if state == 4:
                raise gdb.GdbError("FPGA timed out waiting for PCORE data.")
        if time.monotonic() >= deadline:
            raise gdb.GdbError("No fresh PCORE response. Check the bitstream and debug connection.")
        time.sleep(0.001)
    words = (12,) if address & _XREG_REQUEST else range(8, 12)
    raw = b"".join(_read(inferior, _FREE, sub).to_bytes(4, "little") for sub in words)
    if _pcore_status(inferior) != status:
        raise gdb.GdbError("PCORE response changed during read. Use a single debugger.")
    return raw, status


def _probe_start(core, xreg=False):
    inferior = _target()
    _inspect_idle(inferior, wait=True)
    status = _pcore_status(inferior)
    cores = (status >> 8) & 255
    if not 1 <= cores <= 32 or core >= cores:
        raise gdb.GdbError("Invalid core. This FPGA reports %d PCOREs." % cores)
    if (status & 7) == 1:
        raise gdb.GdbError("Another PCORE read is pending.")
    if xreg and not status & _XREG_CAP:
        raise gdb.GdbError("XREGISTER reads require the Step 5.2 FPGA build. No request sent.")
    return inferior, status


def _imu_slot(slot):
    return ("I" if slot < 4 else "P") + str(slot % 4)


def _imu_read(vm, core, tid, first, count, fmt, pointer_width=None):
    if vm > 1 or core >= 32 or tid >= 16 or first + count > 8:
        raise gdb.GdbError("Use VM 0..1, a valid core and thread 0..15.")
    if fmt not in ("i13", "u13", "x13", "i16", "u16", "x16"):
        raise gdb.GdbError("Use i13, u13 or x13 for an IMU register.")
    inferior, status = _probe_start(core)
    if status & (_IMU_CAP | _XREG_CAP) != (_IMU_CAP | _XREG_CAP):
        raise gdb.GdbError("Integer and pointer reads require the Step 5.3 FPGA build. No request sent.")
    lines = []
    for slot in range(first, first + count):
        address = _IMU_REQUEST | (vm << 21) | (core << 12) | (slot << 7) | (tid << 3)
        data, status = _probe(inferior, address, status)
        raw = int.from_bytes(data, "little")
        if raw >= 8192:
            raise gdb.GdbError("Invalid IMU response. Expected a zero-extended 13-bit value.")
        text = {"x": "0x%04x" % raw, "i": str((raw ^ 4096) - 4096), "u": str(raw)}[fmt[0]]
        if pointer_width is not None:
            # The compiler counts whole vectors for vint16*, individual elements
            # for int16*. These are PCORE indices, never CPU byte addresses.
            offset = raw & 4095
            space = "shared" if raw & 4096 else "private"
            text += "   %s " % space
            if pointer_width > 1:
                text += "vector %d, " % offset
            text += "element %d" % (offset * pointer_width)
        lines.append("%s  %s" % (_imu_slot(slot), text))
    _inspect_idle(inferior)
    gdb.write("IMU VM%d core %d thread %d   13-bit registers\n%s\n" %
              (vm, core, tid, "\n".join(lines)))


def _imu_bank(bank, vm, core, thread, slot=None, fmt=None):
    index = _number(slot, "register") if slot is not None else 0
    _check_index(index, 4)
    _imu_read(_number(vm, "VM"), _number(core, "core"), _number(thread, "thread"),
              bank + index, 4 if slot is None else 1, fmt or ("x13" if bank else "i13"))


def _xreg_read(vm, core, tid, threads, first, count, fmt):
    if (vm > 1 or core >= 32 or tid >= threads or first + count > (128 // threads) * 8
            or fmt not in ("i32", "u32", "x32")):
        raise gdb.GdbError(_xreg.__doc__)
    inferior, status = _probe_start(core, xreg=True)
    raw = bytearray()
    for index in range(first, first + count):
        slot, lane = divmod(index, 8)
        # Same row order as encode_mu_parm and result_raddr_r in instr_decoder2.
        row = slot * threads + tid
        address = _XREG_REQUEST | (vm << 21) | (core << 12) | (row << 3) | lane
        data, status = _probe(inferior, address, status)
        raw.extend(data)
    _inspect_idle(inferior)
    gdb.write("XREGISTER VM%d core %d thread %d%s   count %d   %s   slot.lane\n" %
              (vm, core, tid, " (compact)" if threads == 8 else "", count, fmt))
    values = list(_values(raw, fmt))
    columns = 8 if (gdb.parameter("width") or 80) >= 110 else 4
    for i in range(0, count, columns):
        slot, lane = divmod(first + i, 8)
        gdb.write("[%d.%d]  %s\n" % (slot, lane, " ".join(values[i:i+columns])))


def _xreg(vm, core, thread, slot, fmt="i32"):
    """Usage: zta xreg VM CORE THREAD SLOT [TYPE]
Read eight 32-bit accumulator lanes. THREAD is 0..15, or T/8 for compact layout.
SLOT is a vector number (0..7 normally, 0..15 compact). TYPE is i32, u32 or x32.
Example: zta xreg 0 0 0 0 x32"""
    compact = thread.endswith("/8")
    tid = _number(thread[:-2] if compact else thread, "thread")
    _xreg_read(_number(vm, "VM"), _number(core, "core"), tid, 8 if compact else 16,
               8 * _number(slot, "slot"), 8, fmt)


def _pcore(vm, core, thread, index="0", count="8", fmt="i16"):
    """Usage: zta pcore VM CORE THREAD [INDEX [COUNT [TYPE]]]
Read private or shared 16-bit PCORE elements. VM and CORE are zero-based.
THREAD is 0..15, T/8 for the compact layout, or shared. INDEX defaults to 0.
COUNT defaults to 8. TYPE is i16 (default), u16, x16, fp16 or bf16.
Examples: zta pcore 0 0 0 0 8 i16, zta pcore 1 0 shared 0 8 x16."""
    vm, core = _number(vm, "VM"), _number(core, "core")
    index, count = _number(index, "index"), _number(count, "count")
    if vm > 1 or core >= 32 or fmt not in ("i16", "u16", "x16", "fp16", "bf16"):
        raise gdb.GdbError(_pcore.__doc__)
    addr = (vm << 21) | (core << 12)
    if thread == "shared":
        limit = 2048
        addr |= 1 << 19
        name = "shared"
    else:
        compact = thread.endswith("/8")
        tid = _number(thread[:-2] if compact else thread, "thread")
        if tid >= (8 if compact else 16):
            raise gdb.GdbError(_pcore.__doc__)
        limit = 256 if compact else 128
        addr |= (int(compact) << 22) | (tid << 8)
        name = "thread %d%s" % (tid, " (compact)" if compact else "")
    if not 1 <= count <= 256 or index + count > limit:
        raise gdb.GdbError("Use 1..256 elements within indices 0..%d." % (limit - 1))
    inferior, status = _probe_start(core)
    raw = bytearray()
    for word in range(index & ~7, index + count, 8):
        vector, status = _probe(inferior, addr | word, status)
        raw.extend(vector)
    _inspect_idle(inferior)
    gdb.write("PCORE VM%d core %d %s   count %d   %s   element indices\n" %
              (vm, core, name, count, fmt))
    start = (index % 8) * 2
    _dump(raw[start:start + 2 * count], fmt, index, 0)


# Symbol selection is local to GDB. Only an actual read touches the device.
_selection = {"vm": 0, "core": 0, "thread": 0}


def _select(key, value=None):
    if value is not None:
        index = _number(value, key)
        limit = {"vm": 2, "core": 32, "thread": 16}[key]
        if index >= limit:
            raise gdb.GdbError("Select %s 0..%d." % (key, limit - 1))
        _selection[key] = index
    gdb.write("VM%d core %d thread %d\n" % tuple(_selection[k] for k in ("vm", "core", "thread")))


def _product(shape):
    count = 1
    for extent in shape:
        count *= extent
    return count


def _symbols():
    try:
        filename = gdb.current_progspace().filename
        data = _elf_section(filename, b".zta.symbols")
        imu = _elf_section(filename, b".zta.iregs")
        if not data and not imu:
            raise gdb.GdbError("No .zta.symbols in this ELF. Rebuild the compiler and kernels for Step 5.1.")
        table = {}
        for raw in (data + b"\0" + imu).split(b"\0"):
            if not raw:
                continue
            version, module, name, kind, *numbers = raw.decode("ascii").split()
            if (version != "v1" or not re.fullmatch(r"[\w.-]+\.m", module)
                    or not re.fullmatch(r"\w+::\w+", name) or kind not in ("private", "shared", "xreg") + _IMU_KINDS
                    or not 3 <= len(numbers) <= 6 or any(not re.fullmatch(r"\d{1,5}", n) for n in numbers)):
                raise ValueError("bad symbol record")
            base, threads, lanes, *dims = map(int, numbers)
            key = module + "!" + name
            if (key in table or threads not in (2, 4, 8, 16) or lanes not in (1, 2, 4, 8)
                    or 0 in dims or (kind not in _IMU_KINDS and base % lanes)):
                raise ValueError("invalid or duplicate symbol " + key)
            if kind in _IMU_KINDS:
                if (base >= 8 or dims or (kind == "ptr" and base < 4)
                        or (kind != "ptr" and lanes != 1)):
                    raise ValueError("invalid IMU register for " + key)
                table[key] = (kind, base, threads, lanes, dims)
                continue
            shape = dims + ([lanes] if lanes > 1 else [])
            limit = 2048 if kind == "shared" else 2048 // threads
            if kind == "xreg":
                if lanes != 8:
                    raise ValueError("invalid XREGISTER width for " + key)
                limit = 1024 // threads
            if base + _product(shape) > limit:
                raise ValueError("out-of-range symbol " + key)
            table[key] = (kind, base, threads, lanes, dims)
        return table
    except (ValueError, struct.error) as exc:
        raise gdb.GdbError("Cannot read .zta.symbols or .zta.iregs. %s" % exc)


def _list_symbols(pattern=""):
    """Usage: zta symbols [TEXT]
List matching PCORE class variables from the loaded ELF. Offsets count 16-bit elements or 8-lane XREGISTER slots."""
    for key, (kind, base, threads, lanes, dims) in sorted(_symbols().items()):
        if pattern in key:
            shape = "".join("[%d]" % n for n in dims)
            if kind in _IMU_KINDS:
                desc = "%-7s %s" % (kind, _imu_slot(base))
                if kind == "ptr":
                    desc += "   %d element(s) per index" % lanes
            elif kind == "xreg":
                desc = "xreg    slot %-5d lanes 8" % (base // 8)
            else:
                desc = "%-7s index %-4d lanes %d" % (kind, base, lanes)
            gdb.write("%-46s %s\n" % (key + shape, desc))


def _indexed(part):
    match = re.fullmatch(r"([A-Za-z_]\w*)((?:\[\w+\])*)", part)
    if not match:
        raise gdb.GdbError("Use a name followed by optional nonnegative integer indices.")
    return match[1], [_number(i, "index") for i in re.findall(r"\[(\w+)\]", match[2])]


def _check_index(i, extent):
    if i >= extent:
        raise gdb.GdbError("Index %d outside 0..%d." % (i, extent - 1))


def _bounded(count):
    if count > 256:
        gdb.write("Showing the first 256 of %d elements. Add indices to narrow the selection.\n" % count)
    return min(count, 256)


def _print_pcore(expr, fmt):
    scope, _, part = expr.partition("::")
    name, indices = _indexed(part)
    symbol = scope + "::" + name
    matches = [(key, item) for key, item in _symbols().items()
               if key == symbol or key.endswith("!" + symbol)]
    if not matches:
        hint = "" if _elf_section(gdb.current_progspace().filename, b".zta.iregs") else (
            " For integer and pointer names rebuild the compiler and firmware for Step 5.3.")
        raise gdb.GdbError("Unknown PCORE symbol. Use 'zta symbols' to list class variables." + hint)
    if len(matches) > 1:
        raise gdb.GdbError("Qualify the symbol with its module. Choose " + " or ".join(k for k, _ in matches))
    key, (kind, base, threads, lanes, dims) = matches[0]
    if kind in _IMU_KINDS:
        if indices:
            raise gdb.GdbError("An IMU symbol selects one register. Use 'zta pcore' for pointed-to data.")
        _check_index(_selection["thread"], threads)
        gdb.write("%s\n" % expr)
        default = {"int": "i13", "uint": "u13", "ptr": "x13"}[kind]
        return _imu_read(_selection["vm"], _selection["core"], _selection["thread"],
                         base, 1, fmt or default, lanes if kind == "ptr" else None)
    shape = dims + ([lanes] if lanes > 1 else [])
    if len(indices) > len(shape):
        raise gdb.GdbError("Too many indices for " + key)
    for i in indices:
        _check_index(i, shape.pop(0))
        base += i * _product(shape)
    thread = "shared"
    if kind in ("private", "xreg"):
        if threads not in (8, 16):
            raise gdb.GdbError("Unsupported private layout for %d threads." % threads)
        _check_index(_selection["thread"], threads)
        thread = str(_selection["thread"]) + ("/8" if threads == 8 else "")
    count = _bounded(_product(shape))
    gdb.write("%s\n" % expr)
    if kind == "xreg":
        return _xreg_read(_selection["vm"], _selection["core"], _selection["thread"],
                          threads, base, count, fmt or "i32")
    _pcore(str(_selection["vm"]), str(_selection["core"]), thread, str(base), str(count), fmt or "i16")


def _workspace(pointer):
    """Resolve the pointer once. Field offsets come from DWARF, never from a CPU dereference."""
    name, at, addr = pointer.partition("@")
    if not re.fullmatch(r"[A-Za-z_]\w*", name):
        raise gdb.GdbError("Use a structure pointer or TYPE@BYTE_OFFSET.")
    if at:
        offset = _number(addr, "workspace base")
        try:
            typ = gdb.lookup_type(name)
        except gdb.error:
            typ = gdb.lookup_type("struct " + name)
    else:
        _target()
        try:
            value = gdb.selected_frame().read_var(name)
        except (gdb.error, ValueError):
            raise gdb.GdbError("Cannot find %s in this frame. Select the kernel frame or use TYPE@OFFSET." % name)
        ptr = value.type.strip_typedefs()
        if ptr.code != gdb.TYPE_CODE_PTR:
            raise gdb.GdbError("%s must be a pointer to a structure." % name)
        typ = ptr.target()
        if typ.strip_typedefs().code not in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
            raise gdb.GdbError("%s must point to a structure or union." % name)
        if value.is_optimized_out or getattr(value, "is_unavailable", False):
            raise gdb.GdbError("%s is optimized out or unavailable. Specify the known base with %s@OFFSET."
                               % (name, typ.name or "TYPE"))
        offset = int(value)
    typ = typ.strip_typedefs()
    if typ.code not in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
        raise gdb.GdbError("Expected an SRAM structure or union.")
    if offset >= _SRAM_BASE:
        offset -= _SRAM_BASE
    if not 0 <= offset < _SRAM_SIZE:
        raise gdb.GdbError("Workspace base is outside SRAM.")
    return offset, typ


def _fields(pointer):
    """Usage: zta fields PTR | zta fields TYPE@OFFSET
Show named fields and SRAM byte offsets. Example: zta fields ws"""
    offset, typ = _workspace(pointer)
    gdb.write("SRAM +0x%04x   %s   %d bytes\n" % (offset, pointer, typ.sizeof))
    for field in typ.fields():
        if field.name and field.bitpos is not None:
            suffix = " (bit field)" if field.bitsize else ""
            gdb.write("+0x%04x  %s->%-16s %s%s\n" %
                      (offset + field.bitpos // 8, pointer, field.name, field.type, suffix))


def _sram_member(offset, typ, part):
    name, indices = _indexed(part)
    if typ.code not in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
        raise gdb.GdbError("Expected a structure before " + name)
    field = next((f for f in typ.fields() if f.name == name), None)
    if field is None:
        raise gdb.GdbError("Unknown field %s. Use 'zta fields' to see the layout." % name)
    if field.bitsize or field.bitpos is None or field.bitpos % 8:
        raise gdb.GdbError("Bit fields and dynamic offsets are unsupported.")
    offset += field.bitpos // 8
    typ = field.type.strip_typedefs()
    for i in indices:
        if typ.code != gdb.TYPE_CODE_ARRAY:
            raise gdb.GdbError("Too many indices for " + name)
        lo, hi = typ.range()
        if lo != 0:
            raise gdb.GdbError("Expected a zero-based C array.")
        _check_index(i, hi + 1)
        typ = typ.target().strip_typedefs()
        offset += i * typ.sizeof
    return offset, typ


def _print_sram(expr, fmt):
    pointer, path = expr.split("->", 1)
    offset, typ = _workspace(pointer)
    for part in path.split("."):
        offset, typ = _sram_member(offset, typ, part)
    length = typ.sizeof
    while typ.code == gdb.TYPE_CODE_ARRAY:
        typ = typ.target().strip_typedefs()
    if typ.code not in (gdb.TYPE_CODE_INT, gdb.TYPE_CODE_FLT, gdb.TYPE_CODE_ENUM, gdb.TYPE_CODE_BOOL):
        raise gdb.GdbError("Select a numeric field. Pointer chasing is unsupported.")
    if not length or offset + length > _SRAM_SIZE:
        raise gdb.GdbError("Selected field is empty or outside SRAM.")
    if not fmt:
        if typ.code == gdb.TYPE_CODE_FLT:
            prefix = "fp"
        elif typ.code == gdb.TYPE_CODE_BOOL:
            prefix = "u"
        else:
            prefix = "i" if typ.is_signed else "u"
        fmt = prefix + str(8 * typ.sizeof)
    if fmt not in _TYPES:
        raise gdb.GdbError("Unsupported format %s. See 'help zta sram'." % fmt)
    width = struct.calcsize("<" + _TYPES[fmt])
    if offset % width or length % width:
        raise gdb.GdbError("Format must fit the selection exactly and be naturally aligned.")
    count = _bounded(length // width)
    gdb.write("%s\n" % expr)
    _sram(str(offset), str(count), fmt)


def _print_symbol(expr, fmt=None):
    """Usage: zta print CLASS::VAR[INDEX] [TYPE] | zta print PTR->FIELD[INDEX] [TYPE]
PCORE uses the selected VM/core/thread. The last optional vector index picks a lane.
SRAM uses the selected frame's pointer, or an explicit TYPE@OFFSET base.
Examples: zta print llm_vision_encoder::w[0] x16
          zta print llm_vision_encoder::_A[0] x32
          zta print llm_vision_encoder::idx
          zta print resize_box::p_in
          zta print ws->scale[0]
          zta print projection_ws@0->o[0][0] i32"""
    if "->" in expr:
        _print_sram(expr, fmt)
    elif "::" in expr:
        _print_pcore(expr, fmt)
    else:
        raise gdb.GdbError(_print_symbol.__doc__)


def _source_path(symtab):
    """Prefer GDB's source path, including any set substitute-path mapping."""
    path = Path(symtab.fullname())
    if path.is_file():
        return path.resolve()
    path = _sw_dir() / symtab.filename
    if path.is_file():
        return path.resolve()
    raise gdb.GdbError("Cannot open %s. Restore the matching generated files or use 'set substitute-path'." %
                       symtab.fullname())


def _read_source(path):
    return path.read_text(encoding="utf-8", errors="replace").splitlines()


def _instruction(path, lines, number):
    """Check that the .m source still matches the comments at this call."""
    call = _CALL.match(lines[number - 1])
    if not call:
        return None
    macro, filename, label = call.groups()
    first = int(label)
    original = path.with_suffix("")
    if original.name != filename or first < 1:
        raise gdb.GdbError("Invalid source label at %s:%d." % (path, number))
    if not original.is_file():
        return first, first, macro, []
    src = _read_source(original)
    body = []
    for text in src[first - 1:]:
        text = text.lstrip()
        if not text.startswith(">"):
            break
        body.append(text[1:].rstrip())
        if text.split("//", 1)[0].rstrip().endswith(";"):
            break
    comments = [s.lstrip() for s in lines[number - 1 - len(body):number - 1]]
    if not body or comments != ["// " + s for s in body]:
        raise gdb.GdbError("Source mismatch at %s:%d. Rebuild and reload the matching Step 0 ELF." %
                           (filename, first))
    return first, first + len(body) - 1, macro, body


def _describe(path, number, instruction):
    first, _, macro, body = instruction
    gdb.write("%s:%d  ->  %s:%d  %s()\n" %
              (path.stem, first, path.name, number, macro))
    for line in body:
        gdb.write("    >%s\n" % line)


def _where():
    """Show the selected RISC-V frame and its original .m instruction, when mapped."""
    frame = gdb.selected_frame()
    sal = frame.find_sal()
    if not sal.symtab or not sal.line:
        raise gdb.GdbError("No source line for this frame. Load the ELF with debug information.")
    gdb.write("0x%x  %s  " % (frame.pc(), frame.name() or "??"))
    if not sal.symtab.filename.endswith(".m.c"):
        gdb.write("%s:%d (outside generated kernel code)\n" % (sal.symtab.filename, sal.line))
        return
    path = _source_path(sal.symtab)
    lines = _read_source(path)
    if sal.line > len(lines):
        raise gdb.GdbError("Generated C file does not match this ELF.")
    op = _instruction(path, lines, sal.line)
    if op:
        _describe(path, sal.line, op)
    else:
        gdb.write("%s:%d (no accelerator call on this line)\n    %s\n" %
                  (path.name, sal.line, lines[sal.line - 1].strip()))


def _resolve(filename):
    # Look up the generated text first. The .m label is not a DWARF line.
    rel = Path(filename + ".c")
    if rel.parent != Path(".") and rel.is_file():
        return rel.resolve()
    sw = _sw_dir()
    candidates = [sw / rel, sw.parent / rel] if rel.parent != Path(".") else []
    if rel.parent == Path("."):
        candidates.extend(k / rel for k in (sw / "apps").glob("*/kernels"))
    paths = {p.resolve() for p in candidates if p.is_file()}
    if not paths and rel.is_file():
        return rel.resolve()
    if not paths:
        raise gdb.GdbError("Cannot find %s. Generate Step 0 kernels or give the full .m path." % rel)
    if len(paths) != 1:
        raise gdb.GdbError("Specify a unique kernel path, for example apps/llm/kernels/vlm.m:760.")
    return paths.pop()


def _break_at(argument):
    """Set a RISC-V breakpoint on a labeled macro, e.g. zta break vlm.m:760."""
    filename, _, token = argument.rpartition(":")
    if not filename.endswith(".m") or not token.isdecimal() or int(token) < 1:
        raise gdb.GdbError("Usage: zta break FILE.m:LINE")
    requested = int(token)
    path = _resolve(filename)
    lines = _read_source(path)
    matches = []
    for number, line in enumerate(lines, 1):
        call = _CALL.match(line)
        if call and int(call[3]) <= requested:
            matches.append((int(call[3]), number))
    if not matches:
        raise gdb.GdbError("No matching macro. Check the source line and regenerate with Step 0.")
    first = max(x[0] for x in matches)
    number = next(n for label, n in matches if label == first)
    op = _instruction(path, lines, number)
    if not op or not op[0] <= requested <= op[1]:
        raise gdb.GdbError("No accelerator macro at %s. Use a '>' instruction." % argument)
    # Optimized DWARF may give a line a zero-length range. Avoid silently
    # stopping in the next C statement or a neighboring accelerator command.
    spec = "%s.c:%d" % (filename, number)
    try:
        _, locations = gdb.decode_line(spec)
    except gdb.error as exc:
        raise gdb.GdbError("Cannot resolve %s. Check the ELF and build with DEBUG=yes. %s" % (spec, exc))
    addresses = set()
    for loc in locations or []:
        actual = gdb.find_pc_line(loc.pc)
        if (loc.line == number and actual.line == number and actual.symtab
                and _source_path(actual.symtab) == path):
            addresses.add(loc.pc)
    if not addresses:
        # At -O3 GCC may mark the end of an expanded macro as its only
        # statement boundary. Inspect non-statement rows as well, but never
        # accept a PC that GDB resolves to a different line or source file.
        for loc in locations or []:
            if not loc.symtab or _source_path(loc.symtab) != path:
                continue
            for row in loc.symtab.linetable():
                if row.line != number:
                    continue
                actual = gdb.find_pc_line(row.pc)
                if actual.line == number and actual.symtab and _source_path(actual.symtab) == path:
                    _describe(path, number, op)
                    gdb.write("Optimized code. Using the first exact instruction range for this line.\n")
                    gdb.Breakpoint("*0x%x" % row.pc)
                    return
            break
        raise gdb.GdbError("No exact executable location at %s. Rebuild with DEBUG=yes (-O0 -ggdb)." % spec)
    _describe(path, number, op)
    if len(addresses) == len(locations):
        gdb.Breakpoint(spec)
    else:
        gdb.write("Skipped ambiguous optimized locations. Setting only exact PC breakpoints.\n")
        for pc in sorted(addresses):
            gdb.Breakpoint("*0x%x" % pc)


class _ZtaCommand(gdb.Command):
    """ZTACHIP kernel source, DP status and hardware trace commands."""

    def __init__(self, name, action, help_text, prefix=False, nargs=(0,)):
        self.nargs = nargs
        self.action = action
        self.__doc__ = help_text
        super().__init__(name, gdb.COMMAND_USER, gdb.COMPLETE_NONE, prefix)

    def invoke(self, arg, from_tty):
        self.dont_repeat()
        args = gdb.string_to_argv(arg)
        if len(args) not in self.nargs:
            raise gdb.GdbError(self.__doc__)
        try:
            self.action(*args)
        except (OSError, gdb.error) as exc:
            raise gdb.GdbError(str(exc))


def _help():
    gdb.write("zta status | zta break FILE.m:LINE | zta where | zta log [N|on|off|clear]\n")
    gdb.write("zta profile [source|overlap|stalls|pending|all] [N]\n")
    gdb.write("zta profile pending [N] [--json]\n")
    gdb.write("zta ireg VM CORE THREAD [SLOT [TYPE]] | zta preg VM CORE THREAD [SLOT [TYPE]]\n")
    gdb.write("zta xreg VM CORE THREAD SLOT [i32|u32|x32]\n")
    gdb.write("zta vm [N] | zta core [N] | zta thread [N] | zta symbols [TEXT]\n")
    gdb.write("zta print CLASS::VAR[INDEX] [TYPE] | zta fields PTR | zta print PTR->FIELD [TYPE]\n")
    gdb.write("zta sram BYTE_OFFSET [COUNT [TYPE]]\n")
    gdb.write("zta pcore VM CORE THREAD [INDEX [COUNT [TYPE]]]\n")


_ZtaCommand("zta", _help, "ZTACHIP source, status and trace commands. See help zta.", True)
_ZtaCommand("zta status", _status, _status.__doc__)
_ZtaCommand("zta break", _break_at, _break_at.__doc__, nargs=(1,))
_ZtaCommand("zta where", _where, _where.__doc__)
_ZtaCommand("zta log", _log, _log.__doc__, prefix=True, nargs=(0, 1))
_ZtaCommand("zta log on", lambda: _control(True), "Enable recording (legacy FPGA queues LOG_ON).")
_ZtaCommand("zta log off", lambda: _control(False), "Pause recording (legacy FPGA queues LOG_OFF).")
_ZtaCommand("zta log clear", lambda: _log(clear=True), "Discard captured records without changing the logging state.")

_ZtaCommand("zta profile", _profile, _profile.__doc__, prefix=True, nargs=(0, 1))
_ZtaCommand("zta profile pending", _profile_pending, _profile_pending.__doc__, nargs=(0, 1, 2))
for _view, _details in (
    ("source", "Time complete PCORE/FPU intervals and count transfer issues by source."),
    ("overlap", "Measure concurrent engine and VM activity."),
    ("stalls", "Show compute idle gaps and other activity during each gap."),
    ("all", "Run all five reports on a single snapshot."),
):
    _ZtaCommand("zta profile " + _view, lambda number=None, view=_view: _profile(number, view),
                "Usage: zta profile %s [N]. %s" % (_view, _details), nargs=(0, 1))

_ZtaCommand("zta sram", _sram, _sram.__doc__, nargs=(1, 2, 3))
_ZtaCommand("zta xreg", _xreg, _xreg.__doc__, nargs=(4, 5))
_ZtaCommand("zta pcore", _pcore, _pcore.__doc__, nargs=(3, 4, 5, 6))

for _key in _selection:
    _ZtaCommand("zta " + _key, lambda value=None, key=_key: _select(key, value),
                "Usage: zta %s [N]. Select for symbolic PCORE reads or show the selection." % _key,
                nargs=(0, 1))
_ZtaCommand("zta symbols", _list_symbols, _list_symbols.__doc__, nargs=(0, 1))
_ZtaCommand("zta fields", _fields, _fields.__doc__, nargs=(1,))
_ZtaCommand("zta print", _print_symbol, _print_symbol.__doc__, nargs=(1, 2))

for _cmd, _bank in (("ireg", 0), ("preg", 4)):
    _ZtaCommand("zta " + _cmd, lambda *args, bank=_bank: _imu_bank(bank, *args),
                "Usage: zta %s VM CORE THREAD [SLOT [TYPE]]\n"
                "Read slots 0..3 (default all). TYPE is i13, u13 or x13." % _cmd, nargs=(3, 4, 5))
