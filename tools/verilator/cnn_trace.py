#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Summarize a ZTA_CNN_TRACE replay and optionally compare its AXI writes."""
import argparse
from collections import Counter
import csv
import sys


def regions(writes):
    # Boot and heap placement differ between ELFs. Keep gaps within a
    # beat, relative addresses, strobes, multiplicity and enabled bytes.
    # A resize job writes several distinct, independently relocated planes.
    result = []
    previous = None
    for address, mask, payload in sorted(writes):
        if previous is None or address > previous + 16:
            origin = address
            result.append([])
        result[-1].append((address - origin, mask, payload))
        previous = address
    return result


def read(path):
    # The dispatcher can submit the next job before this job has
    # finished. Split DP pushes at the submitter's completion command
    # and AXI writes at the corresponding *hardware* indication.
    jobs, pushes, ends, writes = [], [], [], []
    batches = Counter()
    total = 0
    with open(path) as trace:
        for line in trace:
            kind, *fields = line.split()
            if kind == 'D':
                pushes.append(tuple(map(int, fields)))
                if pushes[-1][1] == 6:
                    jobs.append(pushes)
                    pushes = []
            elif kind == 'M':
                batches[int(fields[2]), int(fields[3])] += 1
            elif kind == 'W':
                _, address, be, data = fields
                mask = int(be, 16)
                values = bytes.fromhex(data)[::-1]
                payload = bytes(x for i, x in enumerate(values) if mask & (1 << i))
                total += len(payload)
                writes.append((int(address, 16), mask, payload))
            elif kind == 'J':
                cycle, queued, active = map(int, fields)
                ends.append((cycle, active, regions(writes)))
                writes = []
            else:
                raise ValueError(f'Unexpected record {kind} in {path}')
    if not ends or len(jobs) != len(ends) or writes or pushes:
        raise ValueError(f'Incomplete trace in {path}')
    print(f'{path}  {len(jobs)} jobs, {total} enabled bytes, '
          f'batches by (commands, final map tag) {dict(batches)}', file=sys.stderr)
    return jobs, ends


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace')
    parser.add_argument('--compare', help='reference trace of the same graph and inputs')
    args = parser.parse_args()
    jobs, ends = read(args.trace)
    if args.compare:
        _, ref = read(args.compare)
        if len(ends) != len(ref):
            sys.exit('Job count differs')
        for i, (actual, expected) in enumerate(zip(ends, ref)):
            if actual[2] != expected[2]:
                sys.exit(f'AXI write mismatch in job {i}')
        print('All enabled bytes and strobes match', file=sys.stderr)
    out = csv.writer(sys.stdout)
    out.writerow('job module cycles active_core_cycles pushes fpu_launches raw_empty dry quiet '
                 'setup_quiet final_quiet between_submissions_quiet'.split())
    for i, (p, (cycle, active, _)) in enumerate(zip(jobs, ends)):
        # Module 1 loads programs and coefficients. Start the body at
        # the first transfer of the main kernel, excluding its setup gap.
        modules = Counter(x[2] // 512 for x in p if x[2] >= 1024)
        module = modules.most_common(1)[0][0] if modules else 0
        first = next((j for j, x in enumerate(p) if x[2] // 512 == module), 0)
        body = p[first+1:-1]
        out.writerow([i, module, cycle - ends[i-1][0] if i else '',
                      active - ends[i-1][1] if i else '', len(p), sum(x[1] == 5 for x in p),
                      *(sum(x[k] for x in body) for k in (3, 4, 5)),
                      sum(x[5] for x in p[1:first+1]), p[-1][5], p[0][5]])


if __name__ == '__main__':
    main()
