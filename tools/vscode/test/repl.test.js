// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const { createRepl } = require('../repl');
test('Friendly REPL sends Ctrl+E and Ctrl+D with normalized and echoed Python in between', async () => {
    const writes = [];
    const repl = createRepl((data) => {
        writes.push(data);
        if (data === '\x05') {
            repl.output('\r\npaste mode\r\n==');
            repl.output('= ');
        } else if (data !== '\x04') repl.output(data.replaceAll('\r', '\r\n=== '));
    });
    await assert.rejects(repl.paste('print(1)'), /prompt/);
    repl.output('Boot\r\n>>> ');
    await assert.rejects(repl.paste('print(10)\x04'), /control/);
    assert(!writes.length);
    const program = 'for x in range(3):\r\n    print(x)\n#' + 'a'.repeat(140);
    await repl.paste(program);
    assert.equal(writes[0], '\x05');
    assert.equal(writes.at(-1), '\x04');
    assert(writes.every((w) => w.length <= 48));
    assert.equal(writes.slice(1, -1).join(''), program.replace(/\r?\n/g, '\r'));
    repl.manual('\x05');
    repl.manual('\x04');
    assert.deepEqual(writes.slice(-2), ['\x05', '\x04']);
});
test('Missing echo and user cancellation never submit partial code', async () => {
    const writes = [];
    const repl = createRepl((data) => writes.push(data), 20);
    repl.output('>>> ');
    const paste = repl.paste('print(3)');
    repl.output('paste mode\r\n=== ');
    await assert.rejects(paste, /acknowledge/);
    assert.deepEqual(writes, ['\x05', 'print(3)']);
    repl.output('>>> ');
    const again = repl.paste('print(4)');
    repl.manual('\x03');
    await assert.rejects(again, /cancelled/);
    assert(!writes.includes('\x04'));
});
