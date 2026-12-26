// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { boardRun, debugConfig } = require('../project');
const { loadBytes, progress, mirror, runBoard } = require('../download');

test('RV32 download excludes NOBITS heap and non-allocated debug sections', (t) => {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'zta-test-'));
    t.after(() => fs.rmSync(root, { recursive: true, force: true }));
    const file = path.join(root, 'all.elf');
    const elf = Buffer.alloc(52 + 40 * 5);
    elf.writeUInt32BE(0x7f454c46);
    elf[4] = elf[5] = 1;
    elf.writeUInt32LE(52, 32);
    elf.writeUInt16LE(40, 46);
    elf.writeUInt16LE(5, 48);
    for (const [index, type, flags, size] of [
        [1, 1, 6, 224],
        [2, 8, 3, 250000000],
        [3, 1, 0, 64000],
        [4, 1, 3, 776],
    ]) {
        const at = 52 + index * 40;
        elf.writeUInt32LE(type, at + 4);
        elf.writeUInt32LE(flags, at + 8);
        elf.writeUInt32LE(size, at + 20);
    }
    fs.writeFileSync(file, elf);
    assert.equal(loadBytes(file), 1000);
    fs.truncateSync(file, 90);
    assert.equal(loadBytes(file), 0);
});

test('Progress is monotonic and requires a successful load to reach 100%', (t) => {
    const seen = [],
        d = progress(1000, (n) => seen.push(n), assert.fail);
    t.after(d.dispose);
    d.line('3^done');
    d.line('4+download,{section=".data",section-size="776",total-size="250065000"}');
    for (const bytes of [540, 541, 123, 998, 1000]) {
        d.line('4+download,{section-sent="316",total-sent="' + bytes + '",total-size="250065000"}');
    }
    d.line('4^error,msg="Load failed"');
    assert.deepEqual(seen, [0, 54, 99]);
    d.line('4^done,address="0x00000000",load-size="1000"');
    assert.deepEqual(seen, [0, 54, 99, 100]);
});

test('Only the FPGA download is mirrored, including partial MI records', async (t) => {
    const lines = [];
    const m = mirror((line) => lines.push(line));
    t.after(() => m.dispose());
    const config = (target) =>
        debugConfig({ target }, '/root', 'all.elf', 'gdb', 'localhost:3333', null, m.file);
    const cmds = config('fpga').postRemoteConnectCommands.map((c) => c.text);
    const i = cmds.indexOf('-target-download');
    assert.equal(cmds[i - 2], '-gdb-set logging file ' + m.file);
    assert.equal(cmds[i - 1], '-gdb-set logging enabled on');
    assert.equal(cmds[i + 1], '-gdb-set logging enabled off');
    for (const mode of ['verilator', 'pc-sim']) assert(!JSON.stringify(config(mode)).includes(m.file));
    fs.writeFileSync(m.file, '654+download,{total-se');
    await new Promise((resolve) => setTimeout(resolve, 380));
    assert.deepEqual(lines, []);
    fs.appendFileSync(m.file, 'nt="540"}\n654^done,load-size="1000"\n');
    for (let n = 0; !lines.length && n < 20; n++) await new Promise((resolve) => setTimeout(resolve, 75));
    assert.deepEqual(lines, ['654+download,{total-sent="540"}', '654^done,load-size="1000"']);
});

test('A quiet launch, a stalled transfer and a wait after the load are distinct', async (t) => {
    const warnings = [];
    const d = progress(
        1000,
        () => {},
        (s) => warnings.push(s),
        15,
    );
    t.after(d.dispose);
    const wait = () => new Promise((resolve) => setTimeout(resolve, 40));
    await wait();
    assert.match(warnings.shift(), /start of the FPGA transfer/);
    d.line('6+download,{total-sent="546"}');
    await wait();
    assert.match(warnings.shift(), /54%/);
    d.line('6^done,load-size="1000"');
    await wait();
    assert.match(warnings.shift(), /transfer complete/);
    const cancelled = progress(1000, assert.fail, assert.fail, 15);
    cancelled.dispose();
    cancelled.line('6+download,{total-sent="10"}');
    await wait();
    assert.deepEqual(warnings, []);
});

test('Ctrl+F5 never resumes a partially loaded board', async () => {
    const fake = `
        const input = require('node:readline').createInterface({ input:process.stdin });
        input.on('line', s => {
            if (s.includes('monitor resume')) console.log('BAD RESUME');
            const token = parseInt(s, 10);
            if (s === '-gdb-exit') process.exit(0);
            console.log(token + (s.endsWith('-target-download') ? '^error,msg="Load failed"' : '^done'));
        });
    `;
    const lines = [];
    const task = runBoard(
        spawn(process.execPath, ['-e', fake]),
        boardRun('localhost:3333'),
        (s) => lines.push(s),
        { appendLine() {}, append() {} },
    );
    await assert.rejects(task, /Load failed/);
    assert(!lines.includes('BAD RESUME'));
});
