# SPDX-License-Identifier: Apache-2.0
"""Loaded into the same GDB Python namespace as the checkout's zta.py."""
import json
import time
import re
import gdb


def _ui_idle():
    """Check both HARTs and the DP queue without resuming the CPU.

    In Verilator each debug load clocks the SoC. Use short batches so GDB
    can process Continue, Step or Disconnect between requests. Match the
    SDK's _inspect_idle double-sample rule, including the FIFO free count.
    """
    inferior = _target()
    deadline = time.monotonic() + 0.02
    quiet = 0
    for _ in range(16):
        flags = _trace_status(inferior)
        if flags is None or (flags & (_SNAPSHOT | _PRESENT)) != (_SNAPSHOT | _PRESENT):
            raise gdb.GdbError("Cannot confirm ZTA idle. Use snapshot hardware with LOG_ENABLED.")
        if not flags & _BUSY and _free(inferior) == 127:
            quiet += 1
            if quiet == 2:
                return True
            continue
        quiet = 0
        if time.monotonic() >= deadline:
            break
    return False


def _ui_trace():
    # All transaction timing, including unknowns, comes from the SDK.
    if "_activity_snapshot" not in globals():
        return dict(note="Update tools/gdb/zta.py to 0.8.4 or later and restart debugging.")
    return _activity_snapshot()


def _ui_catalog():
    """Report ELF-backed objects and optional context. Never guess a live class."""
    _target()
    symbols = _symbols()
    items = [[key, kind, base, threads, lanes, dims]
             for key, (kind, base, threads, lanes, dims) in sorted(symbols.items())]
    result = dict(items=items)
    try:
        status = _pcore_status(_target())
        cores = (status >> 8) & 255
        if 1 <= cores <= 32:
            result["cores"] = cores
    except (gdb.error, gdb.GdbError):
        pass
    try:
        cur = gdb.lookup_global_symbol("kernel_current")
        addr = int(cur.value()) if cur else 0
        if 0x4000 <= addr <= _SRAM_BASE - 64:
            name = bytes(_target().read_memory(addr, 64)).split(b"\0", 1)[0].decode("ascii", errors="replace")
            if re.fullmatch(r"\w{1,60}", name):
                result["test"] = name
    except (gdb.error, gdb.GdbError, ValueError, TypeError):
        pass
    try:
        sal = gdb.selected_frame().find_sal()
        if sal.symtab and sal.line and sal.symtab.filename.endswith(".m.c"):
            path = _source_path(sal.symtab)
            site = _instruction(path, _read_source(path), sal.line)
            if site:
                result["site"] = path.with_suffix("").name + ":" + str(site[0])
    except (OSError, gdb.error, gdb.GdbError, IndexError):
        pass
    return result


def _ui_grid(vm, core, tid, name, first, count):
    """One bounded page. Reuse the firmware-aware probe and freshness handshake."""
    vm, core, tid, first, count = map(int, (vm, core, tid, first, count))
    sym = _symbols().get(name)
    if not sym:
        raise ValueError("Unknown PCORE symbol.")
    kind, base, threads, lanes, dims = sym
    imu = kind in _IMU_KINDS
    length = 1 if imu else _product(dims) * lanes
    if (vm not in (0, 1) or not 0 <= core < 32 or not 0 <= tid < threads
            or not 1 <= count <= (8 if kind == "xreg" else 64)
            or first < 0 or first + count > length):
        raise ValueError("Invalid HART, core, thread or variable page.")
    if kind in ("private", "xreg") and threads not in (8, 16):
        raise ValueError("Unsupported private layout for %d threads." % threads)
    inferior, status = _probe_start(core, xreg=kind == "xreg")
    prefix = (vm << 21) | (core << 12)
    begin, end = base + first, base + first + count
    raw = bytearray()
    if imu:
        if status & (_IMU_CAP | _XREG_CAP) != (_IMU_CAP | _XREG_CAP):
            raise ValueError("Integer and pointer readback unavailable.")
        address = prefix | _IMU_REQUEST | (base << 7) | (tid << 3)
        raw, status = _probe(inferior, address, status)
        if int.from_bytes(raw, "little") >= 8192:
            raise ValueError("Invalid 13-bit register response.")
    elif kind == "xreg":
        for index in range(begin, end):
            slot, lane = divmod(index, 8)
            address = prefix | _XREG_REQUEST | ((slot * threads + tid) << 3) | lane
            data, status = _probe(inferior, address, status)
            raw.extend(data)
    else:
        prefix |= (1 << 19) if kind == "shared" else ((threads == 8) << 22) | (tid << 8)
        for word in range(begin & ~7, end, 8):
            data, status = _probe(inferior, prefix | word, status)
            raw.extend(data)
        offset = (begin % 8) * 2
        raw = raw[offset:offset + count * 2]
    _inspect_idle(inferior)
    width = "I" if imu or kind == "xreg" else "H"
    return [val for (val,) in struct.iter_unpack("<" + width, raw)]


# Only C/C++ data selectors reach GDB. Do not invoke functions, overloaded
# operators, visualizers or string printers while inspecting a stopped CPU.
_UI_NAME = r"[A-Za-z_]\w*"
_UI_ROOT = _UI_NAME + r"(?:::" + _UI_NAME + r")*"
_UI_PATH = re.compile(_UI_ROOT + r"(?:(?:\.|->)" + _UI_NAME + r"|\[(?:\d{1,10}|0[xX][0-9a-fA-F]{1,8})\])*")
_UI_MEMBERS = 32


def _ui_ram(addr, size):
    # The host stack can be in TCM. Never follow a selector into MMIO or
    # the scratch aperture. The final DDR dump has a stricter lower bound.
    if addr < 0 or size < 1 or addr + size > _SRAM_BASE:
        raise ValueError("Host object is outside RISC-V RAM.")


def _ui_type(value):
    typ = value.type.strip_typedefs()
    if value.address is not None:
        _ui_ram(int(value.address), typ.sizeof)
    if typ.code not in (gdb.TYPE_CODE_ARRAY, gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
        if value.is_optimized_out or getattr(value, "is_unavailable", False):
            raise ValueError("Optimized out or unavailable in this frame.")
    return typ


def _ui_ref(value):
    if value.type.strip_typedefs().code in (gdb.TYPE_CODE_REF, gdb.TYPE_CODE_RVALUE_REF):
        value = value.referenced_value()
    return value


def _ui_host_value(expr):
    if len(expr) > 128 or not _UI_PATH.fullmatch(expr):
        raise ValueError("Use a variable name, member or array index.")
    name = re.match(_UI_ROOT, expr)[0]
    value = _ui_ref(gdb.parse_and_eval(name))
    for step in re.finditer(r"(->|\.)(\w+)|\[(\w+)\]", expr[len(name):]):
        typ = _ui_type(value)
        if step[1] == "->" or (step[3] and typ.code == gdb.TYPE_CODE_PTR):
            if typ.code != gdb.TYPE_CODE_PTR:
                raise ValueError("Expected a pointer.")
            addr = int(value)
            if not addr:
                raise ValueError("Null pointer.")
            typ = typ.target().strip_typedefs()
            if typ.code in (gdb.TYPE_CODE_VOID, gdb.TYPE_CODE_FUNC):
                raise ValueError("Expected a pointer to a data object.")
            index = _number(step[3], "index") if step[3] else 0
            addr += index * typ.sizeof
            _ui_ram(addr, typ.sizeof)
            value = gdb.Value(addr).cast(typ.pointer()).dereference()
            if step[3]:
                continue
        if step[3]:
            if typ.code != gdb.TYPE_CODE_ARRAY or typ.range()[0] != 0:
                raise ValueError("Expected a zero-based C array.")
            index = _number(step[3], "index")
            _check_index(index, typ.range()[1] + 1)
            value = value[index]
        else:
            if typ.code not in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
                raise ValueError("Expected a structure before " + step[2])
            value = value[step[2]]
        value = _ui_ref(value)
    _ui_type(value)
    return value


def _ui_ddr_address(expr):
    take_address = expr.startswith("&")
    value = _ui_host_value(expr[1:] if take_address else expr)
    typ = value.type.strip_typedefs()
    if not take_address:
        if typ.code == gdb.TYPE_CODE_PTR or (typ.code == gdb.TYPE_CODE_INT and not expr.endswith("]")):
            return int(value)
    if value.address is None:
        raise ValueError("This variable has no memory address. It may live in a register.")
    return int(value.address)


def _ui_host_row(expr, value=None):
    row = dict(expr=expr)
    try:
        if value is None:
            value = _ui_host_value(expr[1:] if expr.startswith("&") else expr)
            if expr.startswith("&"):
                if value.address is None:
                    raise ValueError("No address in memory.")
                value = value.address
        value = _ui_ref(value)
        row["type"] = str(value.type)[:128]
        typ = _ui_type(value)
        storage = int(value.address) if value.address is not None else None
        if storage is not None:
            row["address"] = "0x%08x" % storage
        if typ.code == gdb.TYPE_CODE_PTR:
            addr = int(value)
            row["value"] = "0x%08x" % addr
            if 0x4000 <= addr < _SRAM_BASE:
                row["ddr"] = expr
            if not expr.startswith("&") and 0 < addr < _SRAM_BASE:
                row["expand"] = typ.target().strip_typedefs().code in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION)
        elif typ.code == gdb.TYPE_CODE_ARRAY:
            lo, hi = typ.range()
            row["value"] = "%d elements" % (hi - lo + 1)
            row["expand"] = hi >= lo == 0
        elif typ.code in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
            row["value"] = "%d bytes" % typ.sizeof
            row["expand"] = True
        elif typ.code in (gdb.TYPE_CODE_INT, gdb.TYPE_CODE_BOOL, gdb.TYPE_CODE_ENUM, gdb.TYPE_CODE_FLT):
            row["value"] = value.format_string(raw=True)[:128]
            if typ.code == gdb.TYPE_CODE_INT:
                number = int(value)
                row["hex"] = "0x%0*x" % (2 * typ.sizeof, number % (1 << (8 * typ.sizeof)))
                if not expr.endswith("]") and 0x4000 <= number < _SRAM_BASE:
                    row["ddr"] = expr
        else:
            row["value"] = "—"
        if storage is not None and 0x4000 <= storage < _SRAM_BASE and "ddr" not in row:
            row["ddr"] = "&" + expr
    except Exception as exc:
        row["error"] = str(exc)[:200]
    return row


def _ui_host(watches):
    _target()
    if len(watches) > 16:
        raise ValueError("Watch up to 16 variables.")
    frame = gdb.selected_frame()
    result = dict(watches=[_ui_host_row(w) for w in watches], arguments=[], locals=[])
    try:
        block = frame.block()
    except RuntimeError:
        result["note"] = "No local debug symbols in this frame."
        return result
    seen = set()
    while block and not (block.is_global or block.is_static):
        for sym in block:
            name = sym.name
            if not (sym.is_variable or sym.is_argument) or not name or name in seen or not re.fullmatch(_UI_NAME, name):
                continue
            if len(seen) == 64:
                result["note"] = "Showing 64 names. Use Watch to inspect another variable."
                return result
            seen.add(name)
            try:
                row = _ui_host_row(name, frame.read_var(sym))
            except Exception as exc:
                row = dict(expr=name, error=str(exc)[:200])
            result["arguments" if sym.is_argument else "locals"].append(row)
        if block.function:
            break
        block = block.superblock
    return result


def _ui_members(expr, first):
    _target()
    value = _ui_host_value(expr)
    typ = value.type.strip_typedefs()
    separator = "."
    if typ.code == gdb.TYPE_CODE_PTR:
        typ = typ.target().strip_typedefs()
        if not int(value) or typ.code not in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
            raise ValueError("Expected a structure pointer.")
        _ui_ram(int(value), typ.sizeof)
        separator = "->"
    if typ.code == gdb.TYPE_CODE_ARRAY and typ.range()[0] == 0:
        total = typ.range()[1] + 1
        names = ("[%d]" % i for i in range(first, min(first + _UI_MEMBERS, total)))
    elif typ.code in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION):
        fields = [separator + f.name for f in typ.fields() if f.name and re.fullmatch(_UI_NAME, f.name)]
        total = len(fields)
        names = fields[first:first + _UI_MEMBERS]
    else:
        raise ValueError("This variable has no expandable fields.")
    rows = [_ui_host_row(expr + suffix) for suffix in names]
    return dict(items=rows, total=total)


def _ui_address(expr, space):
    """Resolve bounded C selectors. Never ask GDB to evaluate user code."""
    if re.fullmatch(r"0[xX][0-9a-fA-F]{1,8}|[0-9]{1,10}", expr):
        return _number(expr, "address")
    if space == "ddr":
        return _ui_ddr_address(expr)
    address_of = expr.startswith("&")
    root, arrow, rest = (expr[1:] if address_of else expr).partition("->")
    if arrow:
        # ws may be an offset. Never dereference it as a host/DDR pointer.
        base, typ = _workspace(root)
        for part in rest.split("."):
            base, typ = _sram_member(base, typ, part)
        if not 0 <= base < _SRAM_SIZE:
            raise ValueError("Field is outside scratch memory.")
        return _SRAM_BASE + base

    components = root.split(".")
    name, indices = _indexed(components[0])
    value = gdb.parse_and_eval(name)
    if value.is_optimized_out or getattr(value, "is_unavailable", False):
        raise ValueError(name + " is optimized out or unavailable.")
    typ = value.type.strip_typedefs()
    if not indices and len(components) == 1 and not address_of:
        if typ.code in (gdb.TYPE_CODE_PTR, gdb.TYPE_CODE_INT):
            return int(value)
    if typ.code == gdb.TYPE_CODE_PTR and indices:
        base, typ = int(value), typ.target().strip_typedefs()
        base += indices.pop(0) * typ.sizeof
    else:
        if value.address is None:
            raise ValueError("Variable has no memory address.")
        base = int(value.address)
    for i in indices:
        if typ.code != gdb.TYPE_CODE_ARRAY or typ.range()[0] != 0:
            raise ValueError("Expected a zero-based C array.")
        _check_index(i, typ.range()[1] + 1)
        typ = typ.target().strip_typedefs()
        base += i * typ.sizeof
    for part in components[1:]:
        base, typ = _sram_member(base, typ, part)
    return base


def _ui_memory(space, expr, size):
    target = _target()
    size = int(size)
    if space not in ("scratch", "ddr") or not 1 <= size <= 256:
        raise ValueError("Invalid memory page.")
    addr = _ui_address(expr, space)
    if space == "scratch":
        if 0 <= addr < _SRAM_SIZE:
            addr += _SRAM_BASE
        lo, hi = _SRAM_BASE, _SRAM_BASE + _SRAM_SIZE
    else:
        # Gen1. Do not touch TCM, the scratch aperture or control registers.
        lo, hi = 0x4000, _SRAM_BASE
    if not lo <= addr < hi:
        raise ValueError("Use %s byte addresses 0x%08x to 0x%08x." % (space, lo, hi - 1))
    size = min(size, hi - addr)
    if space == "scratch":
        _inspect_idle(target, wait=True)
        raw = bytearray()
        for pos in range(addr & ~3, addr + size, 4):
            raw.extend(target.read_memory(pos, 4))
        _inspect_idle(target)
        raw = raw[addr % 4:addr % 4 + size]
    else:
        _inspect_idle(target)
        raw = bytes(target.read_memory(addr, size))
        _inspect_idle(target)
    return dict(address=addr, data=list(raw), low=lo, high=hi)


class _ZtaUi(gdb.Command):
    def __init__(self):
        super().__init__("zta-ui", gdb.COMMAND_USER)

    def invoke(self, args, from_tty):
        self.dont_repeat()
        try:
            if args == "idle":
                data = _ui_idle()
            elif args == "snapshot":
                data = _ui_trace()
            elif args == "objects":
                data = _ui_catalog()
            elif re.fullmatch(r"grid [01] \d{1,2} \d{1,2} [\w.-]+\.m!\w+::\w+ \d{1,5} \d{1,3}", args):
                data = _ui_grid(*args.split()[1:])
            elif args == "host" or re.fullmatch(r"host(?: &?[\w.:\[\]>-]{1,128}){1,16}", args):
                data = _ui_host(args.split()[1:])
            elif re.fullmatch(r"members [\w.:\[\]>-]{1,128} \d{1,10}", args):
                _, expr, first = args.split()
                data = _ui_members(expr, int(first))
            elif re.fullmatch(r"memory (ddr|scratch) [&\w.:@\[\]>-]{1,128} \d{1,3}", args):
                data = _ui_memory(*args.split()[1:])
            elif args == "symbols":
                data = [[name, kind, dims, lanes]
                        for name, (kind, _, _, lanes, dims) in sorted(_symbols().items())]
            else:
                # Validate before forwarding a symbol to the existing bounded reader.
                match = re.fullmatch(r"probe ([01]) (\d{1,2}) (\d{1,2}) ([\w.!@:\[\]>-]{1,192})(?: (\w{1,8}))?", args)
                if not match:
                    raise ValueError("Select a symbol or enter a field such as ws->scale[0].")
                vm, core, thread, expr, fmt = match.groups()
                for key, value in zip(("vm", "core", "thread"), (vm, core, thread)):
                    gdb.execute("zta " + key + " " + value, to_string=True)
                data = gdb.execute("zta print " + expr + (" " + fmt if fmt else ""), to_string=True)
        except Exception as exc:
            data = dict(error=str(exc))
        # Other GDB output (e.g. a wrapped-ring warning) may precede the reply.
        gdb.write("ZTA_UI " + json.dumps(data, separators=(",", ":")) + "\n")


_ZtaUi()
