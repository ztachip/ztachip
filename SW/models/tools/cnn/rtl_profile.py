#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Join the Gen1 replay's per-layer GDB counters to the actual ZUF shapes."""
import argparse
import csv
from pathlib import Path
import re
import sys

from cnn_format import ADD, AVERAGE, CONCAT, CONV, GATE, POOL, SLICE, UP, read_graph, zuf

# Private detector opcodes from yolov10n.py. Keep this log reader usable
# with plain Python on hosts without the ONNX converter environment.
ATTENTION, VALUE = 7, 8


def replay_clock(log, clock_hz=None):
    # A log can outlive the checkout that produced it. --soc-mhz changes
    # only the DDR model, so its AXI banner cannot identify the timer rate.
    rates = {int(hz) for hz in re.findall(r'^RTL clock (\d+) Hz\s*$', log, re.M)}
    if clock_hz is not None:
        rates.add(clock_hz)
    if not rates:
        raise ValueError('Older replay log without an RTL clock. Supply --clock-hz in Hz')
    if len(rates) != 1 or min(rates) <= 0:
        raise ValueError('Invalid or conflicting RTL clock frequencies')
    return rates.pop()


def report(model, log, output, cores=4, clock_hz=None):
    """Require a complete passing replay. Never average partial or repeated runs."""
    data = model.read_bytes()
    entries = zuf.index_zuf(data)
    task = zuf.identity(data, entries)[1]
    _, heads, tensors, ops, _ = read_graph(data, entries)
    if (task, len(heads)) not in [('classification', 1), ('detection', 6)]:
        raise ValueError('Expected one classifier output or six detector heads')
    samples = {}
    for slot, calls, cycles in re.findall(r'^CNN (\w+),(\d+),(\d+)\s*$', log, re.M):
        if slot in samples or not int(calls) or not int(cycles):
            raise ValueError(f'Duplicate or empty profile slot {slot}')
        samples[slot] = int(calls), int(cycles)
    ids = [f'{i:03d}' for i in range(len(ops))]
    if ('PASS cnn, one complete iteration' not in log or
            set(samples) != {'Pack', 'Decode', 'Other', *ids}):
        raise ValueError('Need one passing profiled replay and its matching ZUF')

    hz = replay_clock(log, clock_hz)

    def shape(index):
        side, channels = tensors[index][:2]
        return f'{side}x{side}x{channels}'

    # The numerator counts logical Conv products once, including the
    # mathematical padding taps. Exclude padded channels and duplicate
    # threads. MAC/cycle includes setup, memory, FPU, SPU and waits.
    # This is effective throughput, not a counter of PCORE busy cycles.
    # Gen1 uses 4 PCOREs x 8 lanes. Interleaved threads fill the
    # pipeline. They do not multiply the issue rate. B0/B1 select
    # packed bytes in two separate instructions.
    # Eight cores double available lanes, with the same number of
    # useful products in the fixed graph. Never infer peak from the
    # DDR profile name. Both configurations use the Gen1 timing model.
    peak = cores*8
    rows = csv.writer(output, lineterminator='\n')
    rows.writerow(['id', 'operation', 'input_to_output', 'stride', 'calls',
                   'cycles', 'total_us', 'conv_macs', 'macs_per_cycle', 'effective_mac_pct'])

    def row(slot, name, geometry='', stride='-', macs=0):
        calls, cycles = samples[slot]
        rows.writerow([slot if slot.isdigit() else '-', name, geometry, stride, calls,
                       cycles, f'{cycles*1000000/hz:.3f}', macs or '', f'{macs/cycles:.2f}' if macs else '',
                       f'{100*macs/(peak*cycles):.2f}' if macs else ''])

    row('Pack', 'Pack', shape(0) + ' planar -> NHWC')
    names = {SLICE:'Split', CONCAT:'Concat', ADD:'Add', POOL:'MaxPool5', UP:'Upsample',
             AVERAGE:'GlobalAvg', GATE:'Gate', ATTENTION:'Attention', VALUE:'Value'}
    for slot, op in zip(ids, ops):
        kind, dst, src = op[:3]
        inputs = [shape(i) for i in op[2:6] if i != 0xffffffff]
        geometry = (' * ' if kind == GATE else ' + ').join(inputs) + ' -> ' + shape(dst)
        if kind == CONV:
            k, stride, depthwise = op[6:9]
            side, co = tensors[dst][:2]
            ci = tensors[src][1]
            name = ('DW' if depthwise else 'Conv') + f'{k}x{k}'
            if side == k == 1 and not depthwise:
                name = 'Vector'
            row(slot, name, geometry, stride, side*side*co*k*k*(1 if depthwise else ci))
        else:
            row(slot, names[kind], geometry)
    outputs = ' + '.join(shape(h) for h in heads)
    row('Decode', 'Decode', outputs + (' -> top five' if task == 'classification' else ' -> detections'))
    row('Other', 'Other')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('model', type=Path)
    parser.add_argument('log', type=Path)
    parser.add_argument('--cores',type=int,choices=(4,8),default=4,
                        help='NUM_PCORE used for this hardware simulation')
    parser.add_argument('--clock-hz', type=int,
                        help='RTL main_clock_c in Hz for older logs without a clock line')
    args = parser.parse_args()
    report(args.model, args.log.read_text(), sys.stdout, args.cores, args.clock_hz)
