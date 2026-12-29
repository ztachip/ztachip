#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Read, write and inspect named ztachip ZUF v1 files. See README.md."""
import argparse
from dataclasses import dataclass
from pathlib import Path
import struct

MAGIC = b'ZTACHIP!'
VERSION = struct.pack('<4I', 0, 0, 0, 1)
HEADER_SIZE = 44
U32, FLOAT, BFLOAT, STRING, U8, FP16 = range(1, 7)
WIDTH = {U32: 4, FLOAT: 4, BFLOAT: 2, U8: 1, FP16: 2}
TYPES = ('EOF', 'u32', 'float', 'bfloat', 'string', 'bytes', 'fp16')
IDENTITY = ('model.name', 'model.component')


def check(ok, message):
    if not ok:
        raise ValueError(message)


def header(size):
    check(HEADER_SIZE < size < 2**32, 'Invalid ZUF size')
    return MAGIC + struct.pack('>I', size) + VERSION + bytes(16)


def identity_value(value):
    raw = value.encode('ascii')
    check(1 <= len(raw) <= 63 and raw.strip() and raw.isascii()
          and all(32 <= b <= 126 for b in raw), 'Invalid model name or component')
    return value


def validate_payload(kind, count, raw):
    if kind == STRING:
        check(count > 0 and raw.endswith(b'\0') and raw.count(b'\0') == count,
              'Invalid string count or terminator')
    else:
        check(kind in WIDTH and count * WIDTH[kind] == len(raw), 'Invalid typed payload length')


def record_header(pos, kind, name, count, size):
    key = name.encode('utf-8')
    check(0 < len(key) <= 1023 and b'\0' not in key, 'Invalid key')
    fixed = 11 + len(key)
    gap = -(pos + fixed) % 16
    return (struct.pack('<BI', kind, fixed + gap + size) + key + b'\0' +
            struct.pack('<IB', count, 64 + gap) + bytes(gap))


class ZUF:
    """Write one named file. Use as a context manager. Existing files are protected."""
    def __init__(self, path, model, component):
        identity_value(model)
        identity_value(component)
        self.path = Path(path)
        self.keys = set()
        self.f = self.path.open('xb')
        try:
            self.f.write(bytes(HEADER_SIZE))
            self.string('model.name', model)
            self.string('model.component', component)
        except BaseException:
            self.abort()
            raise

    def __enter__(self):
        return self

    def __exit__(self, exc_type, value, tb):
        if exc_type:
            self.abort()
        else:
            self.close()

    def abort(self):
        if not self.f.closed:
            self.f.close()
            self.path.unlink(missing_ok=True)

    def close(self):
        if self.f.closed:
            return
        try:
            self.f.write(b'\0')
            h = header(self.f.tell())
            self.f.seek(0)
            self.f.write(h)
            self.f.close()
        except BaseException:
            self.abort()
            raise

    def item(self, kind, name, count, data, *, alignment=16):
        """Append a typed little-endian payload. Return its byte offset in the file."""
        check(name not in self.keys, 'Duplicate key: ' + name)
        check(16 <= alignment <= 4096 and alignment & (alignment-1) == 0,
              'Alignment must be a power of two from 16 to 4096')
        validate_payload(kind, count, data)
        pos = self.f.tell()
        prefix = record_header(pos, kind, name, count, len(data))
        if (pos + len(prefix)) % alignment:
            # The v1 gap is only 0..15. Insert a normal byte record for larger gaps.
            pad = 'zta.pad.' + name
            start = pos + len(record_header(pos, U8, pad, 0, 0))
            n = -(start + len(record_header(start, kind, name, count, len(data)))) % alignment
            self.item(U8, pad, n, bytes(n))
            prefix = record_header(self.f.tell(), kind, name, count, len(data))
        self.f.write(prefix)
        offset = self.f.tell()
        check(offset % alignment == 0, 'Invalid alignment for ' + name)
        self.f.write(data)
        self.keys.add(name)
        return offset

    def u32(self, name, value):
        return self.item(U32, name, 1, struct.pack('<I', value))

    def ints(self, name, values):
        return self.item(U32, name, len(values), struct.pack('<%dI' % len(values), *values))

    def string(self, name, value):
        return self.strings(name, [value])

    def strings(self, name, values):
        data = b''.join(s.encode('utf-8') + b'\0' for s in values)
        return self.item(STRING, name, len(values), data)

    def blob(self, name, data, *, alignment=16):
        return self.item(U8, name, len(data), data, alignment=alignment)


@dataclass(frozen=True)
class Entry:
    kind: int
    count: int
    offset: int
    size: int

    def payload(self, data):
        """Return a view into the original bytes, without copying the tensor."""
        return memoryview(data)[self.offset:self.offset+self.size]


def index_zuf(data, *, allow_legacy=False):
    """Validate a whole file and return its ordered key to Entry mapping."""
    check(len(data) >= 45 and data[:HEADER_SIZE] == header(len(data)),
          'Invalid ZUF signature, version, length or reserved bytes')
    entries, p = {}, HEADER_SIZE
    while p < len(data):
        kind = data[p]
        if kind == 0:
            check(p == len(data)-1, 'Trailing data after EOF')
            if not allow_legacy or any(k in entries for k in IDENTITY):
                identity(data, entries)
            return entries
        check(1 <= kind <= 6 and p+5 <= len(data), 'Invalid record')
        end = p + struct.unpack_from('<I', data, p+1)[0]
        check(p+12 <= end < len(data), 'Invalid record length')
        k = data.find(b'\0', p+5, min(end, p+1029))
        check(k >= p+6 and k+6 <= end, 'Invalid key')
        name = data[p+5:k].decode('utf-8')
        count = struct.unpack_from('<I', data, k+1)[0]
        gap = data[k+5]-64
        offset = k+6+gap
        check(0 <= gap <= 15 and offset <= end and offset % 16 == 0,
              'Invalid alignment: '+name)
        check(name not in entries, 'Duplicate key: '+name)
        validate_payload(kind, count, data[offset:end] if kind == STRING else memoryview(data)[offset:end])
        entries[name] = Entry(kind, count, offset, end-offset)
        p = end
    raise ValueError('Missing EOF')


def string(data, entries, key):
    e = entries.get(key)
    check(e is not None and e.kind == STRING and e.count == 1, 'Expected one string: ' + key)
    return data[e.offset:e.offset+e.size-1].decode('utf-8')


def identity(data, entries):
    check(tuple(entries)[:2] == IDENTITY, 'Missing ZUF identity. Upgrade or regenerate this model.')
    return tuple(identity_value(string(data, entries, k)) for k in IDENTITY)


def read(path, model, component):
    """Return (bytes, entries) only for the exact requested name and component."""
    data = Path(path).read_bytes()
    entries = index_zuf(data)
    actual = identity(data, entries)
    check(actual == (model, component),
          f'Expected {model}/{component}, got {actual[0]}/{actual[1]}')
    return data, entries


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    parser.add_argument('--list', action='store_true', help='show all typed entries and offsets')
    parser.add_argument('--expect', nargs=2, metavar=('MODEL','COMPONENT'),
                        help='fail on an identity mismatch')
    args = parser.parse_args()
    try:
        data = args.file.read_bytes()
        entries = index_zuf(data)
        name, part = identity(data, entries)
        print(f'{name}/{part}  ZUF v1  {len(data)} bytes  {len(entries)} records')
        if args.expect and args.expect != [name, part]:
            parser.error('Expected ' + '/'.join(args.expect))
        if args.list:
            print('     offset       bytes       count  type     key')
            for key, e in entries.items():
                print(f'{e.offset:11} {e.size:11} {e.count:11}  {TYPES[e.kind]:8} {key}')
    except (ValueError, OSError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
