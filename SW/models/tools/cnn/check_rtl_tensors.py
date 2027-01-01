#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare every live CNN tensor in a Gen1 RTL replay to the PC scalar run."""
import argparse
from collections import Counter
from pathlib import Path
import numpy as np

from cnn_format import CONV, POOL, read_graph, zuf
from yolov10n import ATTENTION


def jobs(trace):
    """Commit DDR data at J (hardware completion), never at a CPU submission."""
    writes = []
    batches = Counter()
    with trace.open() as stream:
        for line in stream:
            kind, *fields = line.split()
            if kind == 'W':
                _, address, strobe, data = fields
                addr, mask = int(address, 16), int(strobe, 16)
                word = bytes.fromhex(data)[::-1]
                # The bus can mask either end of a beat, or disjoint runs.
                if mask == 0xffff:
                    writes.append((addr, word))
                    continue
                while mask:
                    first = (mask & -mask).bit_length() - 1
                    # Bits below the first clear bit form one contiguous run.
                    run = mask >> first
                    length = (run ^ (run + 1)).bit_length() - 1
                    writes.append((addr + first, word[first:first + length]))
                    mask ^= ((1 << length) - 1) << first
            elif kind == 'M':
                _, _, count, tag = fields
                batches[int(count), int(tag)] += 1
            elif kind == 'J':
                yield writes, batches
                writes = []
                batches = Counter()
            elif kind != 'D':
                raise ValueError(f'Unknown trace entry {kind}')
    if writes or batches:
        raise ValueError('Trace ends before hardware completion')


def check(stream, label, expected, start=None, scratch=False, dense=False):
    """Collect all slices at their real arena offset, checking each enabled byte."""
    actual = bytearray(len(expected))
    seen = bytearray(len(expected))
    todo = len(expected)
    calls = mapped = 0
    while todo:
        job = next(stream, None)
        if job is None:
            raise ValueError(f'{label}: trace ended with {todo} bytes missing')
        writes, batches = job
        if start is None:
            start = min(addr for addr, _ in writes)
        if dense:
            # A detector slice programs a single table (tag 0), followed
            # by one or more MACs with map zero enabled (tag 4).
            if batches[1, 0] != 1 or not batches[1, 4] or len(batches) != 2:
                raise ValueError(f'{label}: unexpected FPU commands {batches}')
            mapped += batches[1, 4]
        calls += 1
        before = todo
        for address, word in writes:
            lo = address - start
            hi = lo + len(word)
            # Pool writes horizontal maxima and PSA writes transposed keys
            # to their workspace, outside the output tensor.
            if scratch and (hi <= 0 or lo >= len(expected)):
                continue
            if lo < 0 or hi > len(expected) or any(seen[lo:hi]):
                raise ValueError(f'{label}: invalid or repeated write at offset {lo}')
            actual[lo:hi] = word
            seen[lo:hi] = b'\1' * len(word)
            todo -= len(word)
        if before == todo:
            raise ValueError(f'{label}: no output bytes in slice {calls}')
    if actual != expected:
        i = next(j for j, x in enumerate(actual) if x != expected[j])
        raise ValueError(f'{label}: byte {i}, expected {expected[i]:02x}, got {actual[i]:02x}')
    return start, calls, mapped


def verify(directory, trace):
    data = (directory / 'model.zuf').read_bytes()
    entries = zuf.index_zuf(data)
    name, task = zuf.identity(data, entries)
    size, heads, tensors, ops, _ = read_graph(data, entries)
    if (task, size, len(ops)) not in [('detection', 320, 131), ('classification', 224, 79)]:
        raise ValueError('Expected YOLOv10n 320 or MobileNetV3-Small 224')
    detector = task == 'detection'
    stream = jobs(trace)
    for prefix in ([''] if detector else ['', 'frame-']):
        if prefix:
            # The second region is a 420x224x3 horizontal workspace.
            check(stream, 'Resize', (directory / 'resized.rgb').read_bytes(), scratch=True)
        snapshot = (directory / (prefix + 'tensors.bin')).read_bytes()
        pos = layers = calls = mapped = 0
        scores = {}
        # The packed input locates the actual arena for this ELF. Only
        # the base can move. Every subsequent offset comes from the ZUF.
        for i in range(-1, len(ops)):
            kind, dst = (0, 0) if i < 0 else ops[i][:2]
            side, channels, offset = tensors[dst][:3]
            length = side * side * channels
            label = 'Pack' if i < 0 else f'{i:03} {side}x{side}x{channels}'
            expected = snapshot[pos:pos + length]
            if len(expected) != length:
                raise ValueError(f'{label}: truncated PC snapshot')
            pos += length
            dense = detector and kind == CONV and ops[i][6] == 3 and not ops[i][8]
            base, n, fpu = check(stream, label, expected, None if i < 0 else arena + offset,
                                 kind in (POOL, ATTENTION), dense)
            if i < 0:
                arena = base - offset
            if dense:
                layers += 1
                calls += n
                mapped += fpu
            if detector and dst in heads[1::2]:
                scores[dst] = expected
        if pos != len(snapshot):
            raise ValueError('Unconsumed PC tensor data')
        image = 'camera' if prefix else 'planar'
        print(f'{name} {image} input and {len(ops)} outputs match ({pos:,} bytes)')
        if detector:
            if layers != 28:
                raise ValueError(f'Expected 28 dense 3x3 layers, got {layers}')
            # Three post-graph scans. In each 64-byte group the PCORE
            # returns one signed maximum per lane, never one per pixel.
            for index in heads[1::2]:
                blocks = np.frombuffer(scores[index], np.int8).reshape(-1, 8, 8)
                check(stream, f'Maxima {index}', blocks.max(axis=1).tobytes())
            print(f'{layers} dense 3x3 layers, {calls} slices, {mapped} mapped MAC commands')
    if next(stream, None) is not None:
        raise ValueError('Unconsumed RTL jobs')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path, help='build/<model>-replay')
    parser.add_argument('trace', type=Path, help='tools/verilator/build/cnn.trace')
    args = parser.parse_args()
    verify(args.directory, args.trace)
