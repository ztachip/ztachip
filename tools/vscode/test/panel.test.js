// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs/promises');
const os = require('node:os');
const { once } = require('node:events');
const { EventEmitter } = require('node:events');
const { open } = require('../serial');
const { createTree } = require('../breakpoints');

test('Kernel field follows the selected program, including startup and busy states', async () => {
    const media = path.join(__dirname, '../media');
    const html = await fs.readFile(path.join(media, 'view.html'), 'utf8');
    assert.match(html, /<label id="kernelField" hidden>Kernel<select id="kernelChoice"/);
    const controls = new Map();
    function getElementById(id) {
        if (!controls.has(id)) controls.set(id, {
            dataset: {}, querySelector: () => ({}), setAttribute() {}, replaceChildren() {},
        });
        return controls.get(id);
    }
    let receive;
    require('node:vm').runInNewContext(await fs.readFile(path.join(media, 'view.js'), 'utf8'), {
        acquireVsCodeApi: () => ({ postMessage() {} }),
        document: { getElementById },
        window: { addEventListener: (_, handler) => { receive = handler; } },
        Option: class {},
    });
    const field = getElementById('kernelField'), select = getElementById('kernelChoice');
    assert(field.hidden && select.disabled);
    const targets = require('../project').modes;
    for (const mode of ['micro-python', 'standalone-kernel', 'bare-metal', 'standalone-kernel']) {
        for (const busy of [false, true]) {
            const selection = { mode, target: targets[mode][0], kernel: 'canny' };
            receive({ data: { type: 'state', targets, selection, kernels: ['all', 'canny'], busy } });
            assert.equal(field.hidden, mode !== 'standalone-kernel');
            assert.equal(select.disabled, busy || field.hidden);
            if (!field.hidden) assert.equal(select.value, 'canny');
        }
    }
});

test(
    'PC Sim serial connects both ways, handles split CRLF and flushes before exit',
    { timeout: 5000 },
    async (t) => {
        const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'zta-pipe-'));
        t.after(() => fs.rm(dir, { recursive: true, force: true }));
        const exe = path.join(dir, 'echo');
        await fs.writeFile(
            exe,
            "#!/usr/bin/env python3\nimport sys\ns=sys.stdin.buffer.read(4)\nsys.stdout.buffer.write(s+b'\\nPASS\\n')\n",
            { mode: 0o755 },
        );
        const emitter = new EventEmitter();
        const done = once(emitter, 'done');
        let text = '';
        const port = open(
            dir,
            'pc-sim',
            exe,
            false,
            (err) => emitter.emit('done', err),
            { appendLine() {} },
            false,
            (s) => (text += s),
        );
        t.after(() => port.stop());
        await port.ready;
        port.input('abc\n');
        const [error] = await done;
        assert(!error);
        assert.equal(text, 'abc\r\nPASS\r\n');
    },
);
test('PC Sim F5 gives GDB a raw ZTA Serial terminal without launching sim_pc twice',
    { skip: process.platform !== 'linux', timeout: 5000 }, async (t) => {
        const events = new EventEmitter();
        const closed = once(events, 'closed');
        let text = '';
        const port = open(
            os.tmpdir(), 'pc-sim', '/only/gdb/launches/sim_pc', true,
            (error) => events.emit('closed', error),
            { append() {}, appendLine() {} }, true,
            (data) => {
                text += data;
                if (text.endsWith('=== ')) events.emit('prompt');
            },
        );
        t.after(() => port.stop());
        const tty = await port.ready;
        assert.match(tty, /^\/dev\/pts\/\d+$/);
        const launch = require('../project').debugConfig(
            { target: 'pc-sim', mode: 'micro-python' }, os.tmpdir(), 'sim_pc', 'gdb', tty,
        );
        assert.deepEqual(launch.setupCommands, [{ text: '-inferior-tty-set ' + tty, ignoreFailures: false }]);
        assert.equal(launch.stopAtEntry, true);
        assert.equal(launch.miDebuggerServerAddress, undefined);

        // Stand in for the program's stdin/stdout after GDB opens the terminal.
        const program = await fs.open(tty, 'r+');
        t.after(() => program.close());
        async function receive(expected) {
            const buf = Buffer.alloc(expected.length);
            for (let i = 0; i < buf.length;) {
                const { bytesRead } = await program.read(buf, i, buf.length - i, null);
                assert(bytesRead > 0);
                i += bytesRead;
            }
            assert.equal(buf.toString(), expected);
        }
        port.input('\x05');
        await receive('\x05');
        const prompt = once(events, 'prompt');
        await program.write('paste mode\r\n=== ');
        await prompt;
        assert.equal(text, 'paste mode\r\n=== ');
        port.input('x = 42\n\x04');
        await receive('x = 42\r\x04');
        port.stop();
        assert.deepEqual(await closed, [undefined]);
    },
);

test('Kernel breakpoints are native Run and Debug tree items grouped by kernel and object', async () => {
    const reg = {},
        calls = [];
    const sub = { dispose() {} };
    let provider;
    class Item {
        constructor(label, state) {
            Object.assign(this, { label, state });
        }
    }
    const v = {
        window: {
            createTreeView(id, options) {
                assert.equal(id, 'ztachip.kernelBreakpoints');
                provider = options.treeDataProvider;
                return { ...sub, visible: true, onDidChangeVisibility: () => sub };
            },
        },
        commands: {
            registerCommand: (id, fn) => {
                reg[id] = fn;
                return sub;
            },
        },
        EventEmitter: class {
            fire() {}
            dispose() {}
        },
        TreeItem: Item,
        ThemeIcon: Item,
        ThemeColor: Item,
        TreeItemCollapsibleState: { None: 0, Collapsed: 1 },
    };
    const tree = createTree(
        v,
        { action: (id, open) => calls.push([id, open]) },
        (fn) => fn,
        () => {},
    );
    tree.update([
        {
            kernel: 'resize',
            module: 'resize.m',
            objects: ['resize_box'],
            line: 226,
            id: '1-2',
            label: 'PCORE',
        },
    ]);
    const root = provider.getChildren()[0];
    assert.equal(root.label, 'resize');
    const branch = provider.getChildren(root)[0];
    assert.match(branch.label, /resize_box/);
    const site = provider.getChildren(branch)[0];
    const item = provider.getTreeItem(site);
    reg[item.command.command](...item.command.arguments);
    reg['ztachip.openSite'](site);
    assert.deepEqual(calls, [
        ['1-2', false],
        ['1-2', true],
    ]);
    tree.dispose();
});
const { createSerialPanel } = require('../serialPanel');
test('Hidden Serial marks unread, replays buffered bytes once, and rejects stale input without taking editor focus', async (t) => {
    let resolve,
        receive,
        visibility;
    const posted = [], inputs = [], changes = [];
    const sub = { dispose() {} };
    const v = {
        window: {
            createTreeView(id) {
                assert.equal(id, 'ztachip.serialUnread');
                return { ...sub, set badge(value) { changes.push(value?.value); } };
            },
            registerWebviewViewProvider(id, provider) {
                assert.equal(id, 'ztachip.serial');
                resolve = provider.resolveWebviewView;
                return sub;
            },
        },
    };
    const job = { serial: { input: (m) => inputs.push(m) } };
    const stream = createSerialPanel(
        v,
        (_p, name, fn) => {
            assert.equal(name, 'serial.html');
            receive = fn;
        },
        () => job,
    );
    stream.update(job, { target: 'verilator' });
    stream.write('a');
    assert.deepEqual(changes, [1]); // works before the first visit
    const panel = {
        visible: true,
        webview: { postMessage: (m) => posted.push(m) },
        onDidDispose() {},
        onDidChangeVisibility: (fn) => {
            visibility = fn;
        },
    };
    resolve(panel);
    await receive({ type: 'ready' });
    assert.equal(changes.at(-1), undefined);
    assert.equal(posted.at(-1).data, 'a');
    stream.write('b');
    panel.visible = false;
    visibility();
    stream.write('c');
    stream.write('d');
    assert.deepEqual(changes, [1, undefined, 1]); // no tab resizing on bursts
    panel.visible = true;
    visibility();
    visibility();
    assert.equal(changes.at(-1), undefined);
    assert.deepEqual(
        posted.filter((m) => m.type === 'serial').map((m) => m.data),
        ['a', 'b', 'cd'],
    );
    stream.clear();
    await receive({ type: 'input', version: 0, data: 'wrong' });
    await receive({ type: 'input', version: 1, data: 'x' });
    assert.deepEqual(inputs, ['x']);
    panel.visible = false;
    stream.write('exit');
    assert.equal(changes.at(-1), 1);
    stream.update(undefined);
    assert.equal(changes.at(-1), undefined);
    stream.dispose();
});

test('Stop and restart wait for the selected ZTA session even when another debugger exits', async () => {
    const { stopSession } = require('../native');
    const target = { id: 'our-session' };
    let end, finished = false, disposed = false;
    const api = {
        onDidTerminateDebugSession(fn) { end = fn; return { dispose: () => { disposed = true; } }; },
        async stopDebugging(session) { assert.equal(session, target); },
    };
    const stopping = stopSession(api, target).then(() => { finished = true; });
    end({ id: 'some-other-debugger' });
    await new Promise((r) => setImmediate(r));
    assert(!finished && !disposed);
    end(target);
    await stopping;
    assert(finished && disposed);
    disposed = false;
    api.stopDebugging = async () => { throw Error('stop failed'); };
    await assert.rejects(stopSession(api, target), /stop failed/);
    assert(disposed);
});
