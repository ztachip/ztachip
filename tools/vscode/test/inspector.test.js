// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const os = require('node:os');
const fs = require('node:fs/promises');
const { execFileSync } = require('node:child_process');
const { timeline: layout } = require('../media/timeline');

// These are integration cases. The webview must never reconstruct raw events.
function timeline(trace) {
    const output = execFileSync('python3', ['-B', path.join(__dirname, 'activity.py')], {
        input: JSON.stringify(trace), encoding: 'utf8',
    });
    return layout(JSON.parse(output));
}

test('Activity displays the upper estimates for time and bandwidth on both HARTs', () => {
    const usage = {
        PCORE: { percent: 80 },
        'PCORE read': { percent: 80, activeTime: { low: 60, high: 60 }, bus: { activeCycles: 60, low: 30, high: 30 } },
        'PCORE write': { percent: 80, activeTime: { low: 56, high: 56 }, bus: { activeCycles: 56, low: 56, high: 56 } },
        'DDR read': { percent: 80, activeTime: { low: 60, high: 70 }, bus: { activeCycles: 60, low: 30, high: 40 } },
        'DDR write': { percent: 80, activeTime: { low: null, high: null }, bus: { activeCycles: 0, low: null, high: null } },
        FPU: { percent: 35 },
        'SRAM read': { percent: 0, activeTime: { low: 0, high: 0 }, bus: { activeCycles: 0, low: 0, high: 0 } },
        'SRAM write': { percent: 80, activeTime: { low: 37.56, high: 37.56 }, bus: { activeCycles: 38, low: 20, high: 20 } },
    };
    const { lanes } = layout({ cycles: 100, usage });
    for (const vm of [0, 1]) {
        const groups = lanes.filter((l) => l.vm === vm).map((l) => [l.group, l.time, l.bandwidth]);
        assert.deepEqual(groups, [
            ['PCORE execution', '80.0%', '—'],
            ['PCORE read', '60.0%', '30.0%'],
            ['PCORE write', '56.0%', '56.0%'],
            ['DDR read', '70.0%', '40.0%'],
            ['DDR write', '—', '—'],
            ['FPU execution', '35.0%', '—'],
            ['Scratch read', '0.0%', '0.0%'],
            ['Scratch write', '37.6%', '20.0%'],
        ]);
    }
    assert.equal(lanes[2].usage.percent, 80);
});

test('An older SDK never substitutes raw transfer busy time for active time', () => {
    const usage = {
        'PCORE read': { percent: 80 },
        'DDR read': { percent: 80, bus: { low: 40, high: 40 } },
        'DDR write': { percent: 80, bus: { activeCycles: 60, low: 30, high: 30 } },
    };
    const { lanes } = layout({ cycles: 100, usage });
    assert(lanes.every((l) => l.time === '—'));
    assert(lanes.every((l) => l.bandwidth === (l.unit === 'DDR write' ? '30.0%' : '—')));
    assert(layout({}).lanes.every((l) => l.time === '—' && l.bandwidth === '—'));
});

test('The renderer uses the SDK result verbatim and ignores raw records', () => {
    const rows = [[2, 0, 'Transfer  DDR V8 X2 -> SRAM V4 X1', 'a.m:1']];
    assert.deepEqual(layout({ rows }).items, []);
    const items = [{ at: 1, bars: [{ lane: '1 FPU', slot: 2, span: 7, until: 8 }] }];
    const view = layout({ rows, cycles: 11, items });
    assert.equal(view.items, items);
    assert.equal(view.lanes.find((l) => l.id === '1 FPU').slots, 3);
    assert.equal(view.end, 11);
});

const { catalog, requestCommand, createInspector } = require('../inspector');
const { sites, createBreakpoints } = require('../breakpoints');

test('Repeated transfers use per-issue DP endpoints across HARTs and independent widths', () => {
    const tx = 'Transfer  DDR V8 X2 -> PCORE V8 X1';
    const { items } = timeline({
        cycles: 99,
        rows: [
            [0, '-', 'DDR read started', ''],
            [1, 0, tx, 'a.m:7'],
            [2, 1, tx, 'a.m:7'],
            [3, 0, tx, 'a.m:7'],
            [4, 0, tx, 'a.m:7'],
            [99, '-', 'DDR read ended', ''],
        ],
        ends: { 1: [14, 21], 2: [17, 23], 3: [null, 28] },
    });
    assert.deepEqual(items.map((it) => it.bars.map((bar) => bar.duration)), [
        [13, 20], [15, 21], [undefined, 25], [undefined, undefined],
    ]);
    assert.deepEqual(items[0].bars.map((bar) => bar.busBits), [128, 64]);
    assert.equal(items[2].bars[1].slot, 1);
    assert.equal(items[3].bars[0].until, 4);
});

test('Wrapped, unfinished and issue-only events have no duration', () => {
    const t = timeline({
        cycles: 600,
        rows: [
            [0, 1, 'PCORE active at first sample', 'a.m:4'],
            [55, 1, 'PCORE ended', 'a.m:4'],
            [80, 0, 'PCORE started', 'a.m:4'],
            [100, 0, 'PCORE launched while busy', 'a.m:7'],
            [101, '-', 'DDR read started', ''],
            [103, 0, 'Transfer  DDR V8 X1 -> PCORE V8 X1', 'a.m:9'],
            [105, 1, 'Transfer  DDR V8 X1 -> PCORE V8 X1', 'a.m:10'],
            [200, 0, 'PCORE idle', ''],
            [210, 0, 'SRAM write started', ''],
            [605, 0, 'PRINT ignored', ''],
        ],
    });
    const [left, first, relaunch, issue, second] = t.items;
    assert.equal(left.at, null);
    assert.equal(left.bars[0].until, 55);
    assert.equal(first.at, 80);
    assert.equal(relaunch.at, 100);
    assert.equal(first.src, 'a.m:4');
    assert.equal(relaunch.src, 'a.m:7');
    assert.equal(first.bars[0].until, 200);
    assert.equal(relaunch.bars[0].until, 200);
    assert.notEqual(first.bars[0].slot, relaunch.bars[0].slot);
    assert.equal(t.items.length, 5);
    assert.equal(t.lanes.length, 16);
    assert.deepEqual(
        [...new Set(t.lanes.map((lane) => lane.group))],
        [
            'PCORE execution',
            'PCORE read',
            'PCORE write',
            'DDR read',
            'DDR write',
            'FPU execution',
            'Scratch read',
            'Scratch write',
        ],
    );
    assert(t.lanes.every((l, i) => l.label === 'HART ' + (i % 2)));
    assert(t.lanes.every((l) => l.hint));
    assert.deepEqual(
        issue.bars.map((x) => x.lane),
        ['0 DDR read', '0 PCORE write'],
    );
    assert.deepEqual(
        second.bars.map((x) => x.lane),
        ['1 DDR read', '1 PCORE write'],
    );
    assert.equal(issue.bars[0].until, 600);
    assert.equal(issue.bars[0].bound, 'trace edge');
    assert.equal(issue.bars[1].bound, null);
    for (const hart of [0, 1])
        for (const resource of ['PCORE', 'SRAM', 'DDR'])
            for (const dir of ['read', 'write'])
                assert(t.lanes.some((l) => l.id === hart + ' ' + resource + ' ' + dir));
    for (const it of [left, first, relaunch, issue, second]) assert(!('duration' in it));
});
test('Two complete intervals on different HARTs stay independent', () => {
    const t = timeline({
        rows: [
            [0, 0, 'FPU started', 'q.m:5'],
            [12, 1, 'FPU started', 'q.m:8'],
            [18, 1, 'FPU ended', 'q.m:8'],
            [26, 0, 'FPU ended', 'q.m:5'],
        ],
    });
    assert.deepEqual(
        t.items.map((x) => [x.src, x.duration]),
        [
            ['q.m:5', 26],
            ['q.m:8', 6],
        ],
    );
});
const m = '> EXE_LOCKSTEP(foo::run,np);\n> BARRIER;\n';
const c =
    '//  EXE_LOCKSTEP(foo::run,np);\nZTA_EXE_1(); // kern.m:1\n//  BARRIER;\nZTA_BARRIER_2(); // kern.m:2\n';
test('Breakpoint candidates must match the generated comments and module', () => {
    const found = sites('kern.m', m, c);
    assert.deepEqual(
        found.map((x) => [x.objects, x.line, x.cLine]),
        [
            [['foo'], 1, 2],
            [['Module'], 2, 4],
        ],
    );
    assert.equal(sites('kern.m', m.replace('foo', 'bar'), c).length, 1);
    assert.deepEqual(sites('wrong.m', m, c), []);
});
async function fixture(t) {
    const root = await fs.mkdtemp(path.join(os.tmpdir(), 'zta-'));
    t.after(() => fs.rm(root, { recursive: true, force: true }));
    const dir = path.join(root, 'SW/apps/example/kernels');
    await fs.mkdir(dir, { recursive: true });
    await fs.writeFile(path.join(dir, 'kern.m'), m);
    await fs.writeFile(path.join(dir, 'kern.m.c'), c);
    return root;
}
test('Tree and Activity open the same verified .m.c line used by native breakpoints', async (t) => {
    const root = await fixture(t);
    let message, opened, openedLine;
    class Position {
        constructor(line) {
            this.line = line;
        }
    }
    class Location {
        constructor(uri, start) {
            this.uri = uri;
            this.range = { start };
        }
    }
    class SourceBreakpoint {
        constructor(location) {
            this.location = location;
            this.enabled = true;
        }
    }
    const debug = {
        onDidChangeBreakpoints: () => ({ dispose() {} }),
        breakpoints: [],
        addBreakpoints(bs) {
            this.breakpoints.push(...bs);
        },
        removeBreakpoints(bs) {
            this.breakpoints = this.breakpoints.filter((b) => !bs.includes(b));
        },
    };
    const tree = createBreakpoints(
        {
            debug,
            Position,
            Location,
            SourceBreakpoint,
            Range: class { constructor(line) { this.line = line; } },
            Uri: { file: (fsPath) => ({ fsPath }) },
            window: {
                showTextDocument(uri, options) {
                    opened = uri.fsPath;
                    openedLine = options.selection.line;
                },
            },
        },
        (m) => (message = m),
    );
    await tree.sync(root, { mode: 'standalone-kernel', kernel: 'example' }, 0);
    const id = message.rows[0].id;
    await tree.action(id, false);
    assert(message.rows[0].enabled);
    assert.equal(debug.breakpoints[0].location.range.start.line, 1);
    assert(debug.breakpoints[0].location.uri.fsPath.endsWith('kern.m.c'));
    await tree.action(id, true);
    assert(opened.endsWith('kern.m.c'));
    assert.equal(openedLine, 1);
    await tree.openLabel(root, { mode: 'bare-metal' }, 'kern.m:2');
    assert(opened.endsWith('kern.m.c'));
    assert.equal(openedLine, 3);
    await assert.rejects(tree.openLabel(root, { mode: 'bare-metal' }, 'kern.m:9'), /Rebuild/);
    await tree.action(id, false);
    assert.equal(debug.breakpoints.length, 0);
});
test('Catalog resolves linked objects and gives a PC label priority over previous activity', async (t) => {
    const root = await fixture(t);
    const base = {
        items: [
            ['kern.m!foo::x', 'private', 0, 8, 8, [3]],
            ['kern.m!other::y', 'shared', 0, 8, 8, [1]],
        ],
    };
    assert.equal((await catalog(root, {}, {}, {}, base)).selected, undefined);
    const d = await catalog(
        root,
        { source: 'kern.m.c' },
        {},
        { rows: [[20, 0, 'PCORE started', 'kern.m:2']] },
        { ...base, site: 'kern.m:1' },
    );
    assert.equal(d.kernel, 'example');
    assert.equal(d.selected, 'kern.m!foo');
    const v = { type: 'grid', key: 'kern.m!foo::x', core: 0, vm: 0, thread: 7, first: 0, count: 8 };
    assert.equal(requestCommand(v, d), 'grid 0 0 7 kern.m!foo::x 0 8');
    for (const bad of [{ thread: 8 }, { vm: 2 }, { key: v.key + '\ncontinue' }, { count: 999 }])
        assert.throws(() => requestCommand({ ...v, ...bad }, d));
});
test('Memory requests accept simple symbols and reject arbitrary commands', () => {
    const q = { type: 'memory', space: 'ddr', address: 'data.z', count: 128 };
    assert.equal(
        requestCommand({ ...q, space: 'scratch', address: 'projection_ws@0->y2[0][0]' }),
        'memory scratch projection_ws@0->y2[0][0] 128',
    );
    assert.equal(requestCommand(q), 'memory ddr data.z 128');
    for (const bad of [{ space: 'mmio' }, { address: 'p()' }, { address: 'x\ncontinue' }, { count: 257 }])
        assert.throws(() => requestCommand({ ...q, ...bad }));
});
test('Continuing rejects new reads and suppresses late replies from the previous stop', async () => {
    const msgs = [];
    let receive,
        done,
        reads = 0;
    const inspector = createInspector((m) => msgs.push(m));
    receive = inspector.receive;
    const job = {
        debug: true,
        remote: true,
        paused: true,
        trace: {},
        frame: { id: 1 },
        choice: {},
        session: {
            customRequest: async (_, req) => {
                if (req.expression.endsWith('objects')) return { result: 'ZTA_UI {"items":[]}' };
                reads++;
                return new Promise((r) => (done = r));
            },
        },
    };
    job.trace = undefined;
    inspector.sync(job, 'breakpoint');
    inspector.publish();
    assert(msgs[0].pendingStop);
    const req = { type: 'memory', id: 1, epoch: msgs[0].epoch, space: 'scratch', address: '0', count: 8 };
    receive(req);
    assert.equal(reads, 0);
    job.trace = {};
    inspector.sync(job, 'breakpoint');
    req.epoch = msgs.at(-1).epoch;
    receive(req);
    assert.equal(reads, 1);
    job.paused = false;
    inspector.sync(job, 'running');
    done({ result: 'ZTA_UI []' });
    receive({ ...req, id: 2 });
    await new Promise((r) => setImmediate(r));
    assert.equal(reads, 1);
    assert(!msgs.some((m) => m.type === 'result'));
    assert.equal(msgs.at(-1).state, 'Running');
});

test('Standalone selects the kernel folder, including renamed and multiple modules, and rejects other reads', async () => {
    const root = path.resolve(__dirname, '../../..');
    const items = [
        'vector_add.m!vadd',
        'vlm.m!llm_vision_encoder',
        'llm.m!llm_other',
        'main.m!support',
        'resize.m!resize_box',
    ].map((name) => [name + '::x', 'private', 0, 16, 8, [4]]);
    const load = (mode, kernel, test) =>
        catalog(
            root,
            { path: 'SW/apps/resize/kernels/resize.m.c', source: 'resize.m.c' },
            { mode, kernel },
            { rows: [[45, 1, 'PCORE started', 'resize.m:226']] },
            { items, test, cores: 4 },
        );
    const mode = 'standalone-kernel';
    const simple = await load(mode, 'simple', 'resize');
    assert.deepEqual(
        simple.objects.map((o) => o.object),
        ['vadd'],
    );
    assert.equal(simple.selected, 'vector_add.m!vadd');
    const read = {
        type: 'grid',
        vm: 0,
        core: 0,
        thread: 0,
        key: 'resize.m!resize_box::x',
        first: 0,
        count: 8,
    };
    assert.throws(() => requestCommand(read, simple));
    const llm = await load(mode, 'llm');
    assert.deepEqual(
        llm.objects.map((o) => o.module),
        ['vlm.m', 'llm.m'],
    );
    const current = await load(mode, 'all', 'llm');
    assert.deepEqual(current.objects, llm.objects);
    const next = await load(mode, 'all', 'resize');
    assert.equal(next.objects.length, 1);
    assert.equal(requestCommand(read, next), 'grid 0 0 0 resize.m!resize_box::x 0 8');
    assert.throws(() => requestCommand({ ...read, core: 4 }, next));
    const before = await catalog(root, { source: 'runner.cpp' }, { mode, kernel: 'all' }, {}, { items });
    assert.equal(before.objects.length, 0);
    assert.match(before.error, /No active kernel/);
    for (const m of ['bare-metal', 'micro-python']) {
        const full = await load(m, 'simple', 'resize');
        assert.equal(full.objects.length, items.length);
        assert.equal(full.selected, 'resize.m!resize_box');
    }
});

test('Resize Activity shows overlapping DDR reads separately on each HART and the same HART', () => {
    const read = 'Transfer  DDR V8 X1 -> PCORE V8 X1';
    const t = timeline({
        cycles: 652,
        rows: [
            [301, 1, 'PCORE write started'],
            [301, '-', 'DDR read started'],
            [303, 1, read, 'resize.m:210'],
            [325, 1, 'Transfer  DDR V1 X1 -> PCORE V1 X1', 'resize.m:211'],
            [345, 0, 'PCORE write started'],
            [347, 0, read, 'resize.m:224'],
            [417, 1, 'PCORE write ended'],
            [447, 1, 'PCORE write started'],
            [449, 1, read, 'resize.m:224'],
            [555, 0, 'PCORE write ended'],
            [646, '-', 'DDR read ended'],
            [652, 1, 'PCORE write ended'],
        ],
    });
    assert.equal(t.items.length, 4);
    assert.deepEqual(
        t.items.map(({ at, bars: [r, w] }) => [at, r.lane, r.slot, r.until, w.lane, w.slot, w.until]),
        [
            [303, '1 DDR read', 0, 417, '1 PCORE write', 0, 417],
            [325, '1 DDR read', 1, 417, '1 PCORE write', 1, 417],
            [347, '0 DDR read', 0, 555, '0 PCORE write', 0, 555],
            [449, '1 DDR read', 0, 646, '1 PCORE write', 0, 652],
        ],
    );
    for (const i of t.items) assert(!('duration' in i));
    assert.equal(t.lanes.find((l) => l.id === '1 DDR read').slots, 2);
    assert.equal(t.lanes.find((l) => l.id === '1 PCORE write').slots, 2);
    assert.equal(t.lanes.find((l) => l.id === '0 DDR read').slots, 1);
});

test('A write can drain after its source goes idle. The opposite HART and direction stay separate', () => {
    const t = timeline({
        rows: [
            [0, 0, 'SRAM read started'],
            [0, '-', 'DDR write started'],
            [0, '-', 'DDR read started'],
            [2, 0, 'Transfer  SRAM V8 X2 -> DDR V8 X2', 'vlm.m:341'],
            [3, 1, 'SRAM read started'],
            [4, 1, 'Transfer  DDR V8 X2 -> PCORE V8 X2', 'vlm.m:303'],
            [9, 1, 'Transfer  SRAM V8 X2 -> DDR V8 X2', 'vlm.m:341'],
            [21, '-', 'DDR read ended'],
            [23, 0, 'SRAM read ended'],
            [25, 1, 'SRAM read ended'],
            [50, '-', 'DDR write ended'],
        ],
    });
    const [a, read, b] = t.items;
    assert.deepEqual(
        read.bars.map((e) => e.lane),
        ['1 DDR read', '1 PCORE write'],
    );
    for (const i of [a, b]) {
        assert.deepEqual(
            i.bars.map((e) => e.lane),
            [i.vm + ' SRAM read', i.vm + ' DDR write'],
        );
        assert.equal(i.bars[1].until, 50);
        assert.equal(i.bars[1].bound, 'DDR write idle');
        assert.equal(i.duration, undefined);
    }
    assert.deepEqual([a.bars[0].until, b.bars[0].until], [23, 25]);
});

test('DDR issue bounds handle clipped history, idle edges and a DDR copy without fabricating durations', () => {
    const read = 'Transfer  DDR V8 X2 -> SRAM V8 X2';
    const t = timeline({
        cycles: 110,
        rows: [
            [0, 0, read, 'q.m:2'],
            [0, '-', 'DDR read active at first sample'],
            [11, '-', 'DDR read ended'],
            [11, 0, read, 'q.m:2'],
            [40, '-', 'DDR read started'],
            [41, '-', 'DDR write started'],
            [60, 1, 'Transfer  DDR V8 X2 -> DDR V8 X2', 'q.m:3'],
            [90, '-', 'DDR read ended'],
        ],
    });
    const [clipped, unmatched, copy] = t.items.filter((x) => x.transfer);
    assert.equal(clipped.bars[0].until, 11);
    assert.equal(clipped.duration, undefined);
    assert.equal(unmatched.bars[0].bound, null);
    assert.equal(unmatched.bars[0].until, unmatched.at);
    assert.deepEqual(
        copy.bars.map((tx) => [tx.lane, tx.until, tx.bound]),
        [
            ['1 DDR read', 90, 'DDR read idle'],
            ['1 DDR write', 110, 'trace edge'],
        ],
    );
    assert.equal(copy.duration, undefined);
    assert.equal(t.items.length, 3);
});

test('Local transfers link PCORE and Scratch on the issuing HART only', () => {
    const t = timeline({
        rows: [
            [0, 1, 'PCORE read started'],
            [0, 0, 'PCORE read started'],
            [0, 1, 'SRAM write started'],
            [2, 1, 'Transfer  PCORE V1 X2 -> SRAM V1 X2', 'vlm.m:313'],
            [5, 1, 'Transfer  PCORE V1 X2 -> SRAM V1 X2', 'vlm.m:321'],
            [10, 0, 'PCORE read ended'],
            [20, 1, 'PCORE read ended'],
            [30, 1, 'SRAM write ended'],
        ],
    });
    assert.equal(t.items.length, 2);
    for (const [slot, item] of t.items.entries()) {
        assert.deepEqual(
            item.bars.map((x) => [x.lane, x.until, x.slot]),
            [
                ['1 PCORE read', 20, slot],
                ['1 SRAM write', 30, slot],
            ],
        );
    }
});

test('Overlapping PCORE launches keep unique source instances and no aggregate bar', () => {
    const t = timeline({
        cycles: 2655,
        rows: [
            [885, 0, 'PCORE started', 'vlm.m:305'],
            [1672, 0, 'PCORE ended', 'vlm.m:305'],
            [1772, 0, 'PCORE started', 'vlm.m:305'],
            [1782, 0, 'PCORE launched while busy', 'vlm.m:308'],
            [2655, 0, 'PCORE idle', ''],
        ],
    });
    assert.deepEqual(
        t.items.map((i) => [i.at, i.src, i.duration, i.bars[0].slot]),
        [
            [885, 'vlm.m:305', 787, 0],
            [1772, 'vlm.m:305', undefined, 0],
            [1782, 'vlm.m:308', undefined, 1],
        ],
    );
});

test('Each transfer endpoint retains its own bus width and per-element data width', () => {
    const { items } = timeline({
        rows: [
            [0, 0, 'Transfer  DDR V8 X2 -> PCORE V8 X1', 'sample.m:1'],
            [3, 1, 'Transfer  PCORE V4X2 -> SRAM V1 X2 scatter-vector', 'sample.m:2'],
            [4, 0, 'Transfer  SRAM V1 X1 -> DDR V8X1', 'sample.m:3'],
        ],
    });
    assert.deepEqual(
        items.map((i) => i.bars.map((b) => [b.busBits, b.dataBits])),
        [
            [
                [128, 16],
                [64, 8],
            ],
            [
                [64, 16],
                [16, 16],
            ],
            [
                [8, 8],
                [64, 8],
            ],
        ],
    );
});

test('Activity labels use plain route names while both endpoints retain their own bit widths', () => {
    const { items } = timeline({ rows: [[2, 0, 'Transfer  DDR V8 X2 -> SRAM V4X1 scatter-thread', 'a.m:1']] });
    assert.equal(items[0].route, 'DDR → Scratch');
    assert.deepEqual(items[0].bars.map((b) => [b.busBits, b.dataBits]), [[128, 16], [32, 8]]);
});

test('Pending uses first DP writes and separate read estimates across HARTs', () => {
    const op = 'Transfer  DDR V8 X2 -> PCORE V8 X2';
    const { items } = timeline({
        cycles: 2020,
        rows: [
            [0, '-', 'DDR read active at first sample'],
            [0, 0, 'PCORE write started'],
            [1158, 0, op, 'vector_add.m:22'],
            [1420, 0, op, 'vector_add.m:24'],
            [1680, 1, 'PCORE write started'],
            [1682, 1, op, 'vector_add.m:22'],
            [1729, 0, 'PCORE write ended'],
            [2014, '-', 'DDR read ended'],
            [2020, 1, 'PCORE write ended'],
        ],
        firstWrites: { 1158: 1201, 1420: 1468, 1682: 1726 },
    });
    assert.deepEqual(items.map(i => i.bars.map(b => b.pending.cycles)), [[39, 43], [44, 48], [40, 44]]);
    assert.deepEqual(items.map(i => i.bars.map(b => b.until)), [[1464, 1468], [1722, 1726], [2014, 2020]]);
    assert.deepEqual(items[1].bars.map(b => b.pending.estimated), [true, false]);
    assert(items.every(i => i.bars.every(b => b.duration === undefined)));
    assert.notEqual(items[0].bars[0].slot, items[1].bars[0].slot);
});

test('Pending never claims a missing start, a pre-issue read or a read after idle', () => {
    const op = 'Transfer  DDR V8 X1 -> SRAM V8 X1';
    const { items } = timeline({
        cycles: 80,
        rows: [
            [0, '-', 'DDR read active at first sample'],
            [0, 0, 'SRAM write active at first sample'],
            [2, 0, op], [10, 0, op], [19, 0, op], [27, '-', 'DDR read ended'],
            [75, 0, 'SRAM write ended'],
        ],
        firstWrites: { 10: 13, 19: 57 },
    });
    assert(items[0].bars.every(b => b.bound === null && b.until === 2 && !b.pending));
    assert.equal(items[1].bars[0].pending.start, 10);
    assert.equal(items[2].bars[0].pending, undefined);
    assert.equal(items[2].bars[1].pending.cycles, 38);
    assert.equal(items[2].bars[1].until, 75);
});

test('RISC-V variables and DDR accept data selectors only, with bounded entries and pages', () => {
    const host = require('../host');
    const names = ['data.z', '&kernel_passes', 'req->output', 'obj.p[0]->x', 'ns::frame.rows[0x10]'];
    assert.equal(host.command({ watches: [] }), 'host');
    assert.equal(host.command({ watches: names }), 'host ' + names.join(' '));
    assert.equal(host.command({ parent: 'data.z', first: 32 }), 'members data.z 32');
    for (const address of names) {
        assert.equal(requestCommand({ type: 'memory', space: 'ddr', address, count: 16 }), 'memory ddr ' + address + ' 16');
    }
    for (const address of ['foo()', 'a=1', 'p++', 'p->f;quit', 'a[-1]', 'obj..x', 'a\ncontinue', 'x'.repeat(129)]) {
        assert.throws(() => host.command({ watches: [address] }));
        assert.throws(() => requestCommand({ type: 'memory', space: 'ddr', address, count: 16 }));
    }
    assert.throws(() => host.command({ watches: Array(17).fill('x') }));
    for (const first of [-1, 2.5, '3', 0x100000000]) assert.throws(() => host.command({ parent: 'foo', first }));
});
