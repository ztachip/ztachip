// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs');
const exec = require('node:child_process').execFileSync;
const p = require('../project');
const { breakOnMain, normalizeBreakpointStop } = require('../breakpoints');
const root = path.resolve(__dirname, '../../..');
const list = ['simple', 'resize', 'all'];

test('Program selection accepts precisely the six supported combinations', async () => {
    const choices = await p.kernelsAt(root);
    assert(choices.includes('simple') && choices.includes('all'));
    const allowed = {
        'micro-python': ['pc-sim', 'fpga'],
        'bare-metal': ['pc-sim', 'fpga'],
        'standalone-kernel': ['verilator', 'fpga'],
    };
    assert.deepEqual(p.modes, allowed);
    for (const [mode, targets] of Object.entries(allowed)) {
        for (const target of ['pc-sim', 'fpga', 'verilator']) {
            const selection = { target, mode, kernel: 'simple' };
            if (!targets.includes(target)) {
                assert.throws(() => p.flags(selection, list));
                continue;
            }
            for (const debug of [false, true]) {
                const args = p.flags(selection, choices, debug);
                if (target === 'verilator') assert(args.includes('TARGET=verilator'));
                assert.equal(args.includes('TEST_KERNEL=simple'), mode === 'standalone-kernel');
                assert.equal(args.includes('DEBUG=yes'), debug && mode !== 'standalone-kernel');
                const result = exec('make', ['--no-print-directory', 'config', ...args], {
                    cwd: root,
                    encoding: 'utf8',
                });
                assert.match(result, /^PROGRAM=\//m);
                assert(
                    result.includes(
                        {
                            'bare-metal': 'SW/src/main.cpp',
                            'micro-python': 'ztachip_port/main.c',
                            'standalone-kernel': 'SW/tests/runner.cpp',
                        }[mode],
                    ),
                );
            }
        }
    }
});
test('Selections recover after a target change or a removed test folder', () => {
    assert.deepEqual(p.select({ mode: 'standalone-kernel', target: 'pc-sim', kernel: 'bad' }, list), {
        mode: 'standalone-kernel',
        target: 'verilator',
        kernel: 'simple',
    });
    assert.equal(p.select({ mode: 'micro-python', target: 'verilator' }, list).target, 'pc-sim');
    assert.throws(() => p.flags({ mode: 'standalone-kernel', target: 'fpga', kernel: 'bad' }, list));
});
test('Native PC debugging has no server, FPGA loads, the HW simulator uses its preloaded ELF', () => {
    for (const target of ['pc-sim', 'fpga', 'verilator']) {
        const c = p.debugConfig(
            { mode: target === 'pc-sim' ? 'bare-metal' : 'standalone-kernel', target },
            '/my checkout',
            '/tmp/program',
            'gdb',
            'localhost:3333',
            '/ext/zta_panel.py',
        );
        assert.equal(c.type, 'cppdbg');
        if (target === 'verilator') assert.equal(c.name, 'ZTACHIP • HW simulator');
        if (target === 'pc-sim') {
            assert.equal(c.stopAtEntry, true);
            assert.equal(c.unknownBreakpointHandling, undefined);
            assert(!c.miDebuggerServerAddress && !c.postRemoteConnectCommands);
            continue;
        }
        assert.equal(c.stopAtEntry, false);
        assert.equal(c.unknownBreakpointHandling, 'stop');
        assert.equal(c.launchCompleteCommand, 'exec-continue');
        const cmds = c.postRemoteConnectCommands.map((x) => x.text);
        assert(!cmds.some((cmd) => cmd.includes('break-insert') && cmd.endsWith(' main')));
        assert(cmds.includes('-break-insert -t kernel_failed'));
        assert(cmds.includes('-environment-directory "/my checkout/SW"'));
        assert(cmds.some((s) => s.includes('skip -gfile *.m.h')));
        assert(cmds.some((s) => s.includes('tools/gdb/zta.py')));
        assert.equal(cmds.includes('-target-download'), target === 'fpga');
        if (target === 'fpga') {
            assert(cmds.findIndex((x) => x.includes('reset halt')) < cmds.indexOf('-target-download'));
            assert(cmds.indexOf('-target-download') < cmds.indexOf('-break-insert -t kernel_failed'));
        }
    }
});
function breakpointFixture() {
    class FunctionBreakpoint {
        constructor(functionName, enabled = true, condition) {
            Object.assign(this, { functionName, enabled, condition });
        }
    }
    const debug = {
        breakpoints: [],
        addBreakpoints(bps) {
            this.breakpoints.push(...bps);
        },
        removeBreakpoints(bps) {
            for (const b of bps) {
                const i = this.breakpoints.indexOf(b);
                assert.notEqual(i, -1);
                this.breakpoints.splice(i, 1);
            }
        },
    };
    return { debug, FunctionBreakpoint };
}
test('Remote entry uses a native breakpoint until main, even after an earlier stop', () => {
    for (const name of ['main', 'main()', 'main(int argc, char **argv)']) {
        const v = breakpointFixture();
        const entry = breakOnMain(v);
        entry.onFrame({ name: 'crtStart()' });
        entry.onFrame({ name: 'main_loop()' });
        assert.deepEqual(v.debug.breakpoints.map((b) => b.functionName), ['main']);
        entry.onFrame({ name });
        assert.equal(v.debug.breakpoints.length, 0);
        entry.dispose();
    }
});
test('cppdbg breakpoint exceptions become ordinary stops with the same source and thread', () => {
    const where = { threadId: 1, allThreadsStopped: true, source: { name: 'runner.cpp' }, line: 63 };
    for (const diagnostic of [
        { text: 'Hit breakpoint 2 at 0x38f7a4.' },
        { text: 'Hit breakpoint' },
        { description: 'Hit breakpoint 1.2 at 0x0000ABCD' },
    ]) {
        const body = { ...where, reason: 'exception', ...diagnostic };
        normalizeBreakpointStop(body);
        assert.deepEqual(body, { ...where, reason: 'breakpoint' });
    }
});
test('A real exception at startup and normal debugger events keep their diagnostics', () => {
    for (const body of [
        { reason: 'exception', text: 'Segmentation fault' },
        { reason: 'exception', text: 'SIGTRAP' },
        { reason: 'exception', text: 'Hit breakpoint 1 at 0x42. Illegal instruction' },
        { reason: 'exception', text: 'Bad access', description: 'Hit breakpoint' },
        { reason: 'exception' },
        { reason: 'breakpoint', text: 'Hit breakpoint', hitBreakpointIds: [1] },
        { reason: 'step' },
    ]) normalizeBreakpointStop(Object.freeze(body));
});
test('An aborted launch removes only the temporary breakpoint and preserves user breakpoints', () => {
    const v = breakpointFixture();
    const mine = [
        new v.FunctionBreakpoint('main', false),
        new v.FunctionBreakpoint('main', true, 'argc > 2'),
        new v.FunctionBreakpoint('kernel'),
    ];
    v.debug.addBreakpoints(mine);
    const entry = breakOnMain(v);
    assert.equal(v.debug.breakpoints.length, mine.length + 1);
    entry.dispose();
    assert.deepEqual(v.debug.breakpoints, mine);
    const userMain = new v.FunctionBreakpoint('main');
    v.debug.addBreakpoints([userMain]);
    assert.equal(breakOnMain(v), undefined);
    assert.deepEqual(v.debug.breakpoints, [...mine, userMain]);
});
test('Board run aborts on failure and resumes without a breakpoint', () => {
    const s = p.boardRun('localhost:3333').join(' ');
    assert.match(s, /reset halt.*-target-download.*monitor resume.*disconnect/);
    assert(!s.includes('break'));
    assert.throws(() => p.boardRun('localhost:3333\nquit'));
    assert.throws(() => p.address('host:65536'));
});
test('Probe validation and GDB responses', async () => {
    const args = { vm: 0, core: 0, thread: 0, expr: 'vadd::z[0]' };
    assert.equal(p.probeArgs(args), 'probe 0 0 0 vadd::z[0]');
    assert(p.probeArgs({ ...args, expr: 'ws->scale[0]' }));
    assert(p.probeArgs({ ...args, expr: 'vlm.m!llm_vision_encoder::_A[0] x32' }));
    assert.throws(() => p.probeArgs({ ...args, expr: 'x::y\ncontinue' }));
    assert.throws(() => p.probeArgs({ ...args, thread: 16 }));
    const stub = (result) => ({
        customRequest: async (type, req) => {
            assert.equal(type, 'evaluate');
            assert.equal(req.expression, '-exec zta-ui snapshot');
            assert.equal(req.frameId, 123);
            return { result };
        },
    });
    assert.deepEqual(
        await p.inspect(stub('Trace history empty.\nZTA_UI {"note":"empty"}\n'), 123, 'snapshot'),
        { note: 'empty' },
    );
    await assert.rejects(p.inspect(stub('ZTA_UI {"error":"cannot read"}'), 123, 'snapshot'), /cannot read/);
});
test('Sidebar separates build and execution controls. Accelerator and serial tabs are independent', () => {
    const ids = (filename) => {
        const html = fs.readFileSync(path.join(__dirname, '../media/' + filename + '.html'), 'utf8');
        const controls = Array.from(html.matchAll(/ id="([^"]+)"/g), (m) => m[1]);
        assert.equal(controls.length, new Set(controls).size);
        return controls;
    };
    const project = ids('view');
    for (const id of ['mode', 'kernelChoice', 'targetChoice', 'settings', 'build', 'rebuild', 'execution', 'debug', 'run', 'continue', 'break', 'stop', 'restart', 'runState'])
        assert(project.includes(id));
    for (const id of [
        'graph',
        'grid',
        'tabInspect',
        'tabLog',
        'port',
        'buildState',
        'buildTime',
        'problems',
        'gdb',
        'serial',
    ])
        assert(!project.includes(id));
    const memory = ids('memory'),
        activity = ids('activity');
    for (const id of ['inspector', 'object', 'kind', 'hart', 'core', 'thread', 'grid', 'addr', 'count', 'byteCount'])
        assert(memory.includes(id));
    for (const id of ['activity', 'graph', 'plot', 'detail', 'fit', 'scale']) assert(activity.includes(id));
    for (const id of ['stats', 'profile', 'grid', 'summary']) assert(!activity.includes(id));
    const c = require('../package.json').contributes;
    assert.deepEqual(
        c.viewsContainers.panel.map((v) => v.title),
        ['ZTA Serial', 'ZTA Watch', 'ZTA RISC-V', 'ZTA Activity'],
    );
    assert.equal(c.views.ztachipSerial[0].id, 'ztachip.serial');
    assert.equal(c.views.ztachipSerial[0].when, 'ztachip.serialActive');
    assert.equal(c.views.ztachipSerial.find((v) => v.id === 'ztachip.serialUnread').when, 'false');
    assert(c.commands.some((o) => o.command === 'ztachip.selectSerialPort'));
    assert.doesNotMatch(fs.readFileSync(path.join(__dirname, '../media/view.css'), 'utf8'), /#build\b/);
    for (const panel of ['ztachipMemory', 'ztachipRiscv', 'ztachipActivity'])
        assert.equal(c.views[panel][0].when, 'ztachip.gdbSession');
    assert(!c.keybindings);
    const toolbar = c.menus['editor/title'];
    assert.deepEqual(
        toolbar.map((item) => item.command),
        ['ztachip.build', 'ztachip.rebuild', 'ztachip.startDebugging'],
    );
    for (const key of ['ztachip.build', 'ztachip.rebuild']) {
        assert(c.menus['view/title'].some((m) => m.command === key));
        const cmd = c.commands.find((x) => x.command === key);
        assert(cmd.icon && cmd.enablement.includes('!ztachip.launchBusy'));
    }
    const play = toolbar[2];
    assert.equal(play.when, 'ztachip.workspace');
    assert.equal(c.commands.find((x) => x.command === play.command).icon, '$(debug-start)');
    for (const cmd of ['ztachip.inspector', 'ztachip.riscv', 'ztachip.activity'])
        assert.equal(c.commands.find((x) => x.command === cmd).enablement, 'ztachip.gdbSession');
    assert.equal(c.views.debug[0].id, 'ztachip.kernelBreakpoints');
    assert.deepEqual(c.commands.map((x) => x.command).sort(), [
        'ztachip.activity',
        'ztachip.build',
        'ztachip.help',
        'ztachip.inspector',
        'ztachip.open',
        'ztachip.openSerial',
        'ztachip.openSite',
        'ztachip.pasteMicroPython',
        'ztachip.rebuild',
        'ztachip.refresh',
        'ztachip.riscv',
        'ztachip.selectSerialPort',
        'ztachip.setup',
        'ztachip.startDebugging',
        'ztachip.toggleSite',
    ]);
    assert.equal(c.views.ztachip.length, 1);
});

test('After the GDB stop keep polling until hardware confirms idle, then ignore stale replies', async () => {
    const answers = [false, false, true];
    let valid = true;
    const session = {
        customRequest: async (op, req) => {
            assert.equal(op, 'evaluate');
            assert.equal(req.expression, '-exec zta-ui idle');
            assert.equal(req.frameId, 17);
            return { result: 'ZTA_UI ' + JSON.stringify(answers.shift()) };
        },
    };
    assert.equal(await p.waitIdle(session, 17, () => valid), true);
    assert.equal(answers.length, 0);
    answers.push(true);
    const stopped = p.waitIdle(session, 17, () => valid);
    valid = false;
    assert.equal(await stopped, false);
    await assert.rejects(
        p.waitIdle(
            { customRequest: async () => ({ result: 'ZTA_UI {"error":"bad hardware"}' }) },
            17,
            () => true,
        ),
        /bad hardware/,
    );
});

test('Only PC Sim MicroPython opts out of X11 window manager ping checks', () => {
    const key = 'SDL_VIDEO_X11_NET_WM_PING';
    const old = process.env[key];
    try {
        delete process.env[key];
        const launch = (target, mode) => p.debugConfig({ target, mode }, '/root', 'sim_pc', 'gdb', 'localhost:3333');
        assert.deepEqual(launch('pc-sim', 'micro-python').environment, [{ name: key, value: '0' }]);
        assert.deepEqual(p.pcReplEnv('pc-sim', true), { [key]: '0' });
        assert.equal(launch('pc-sim', 'bare-metal').environment, undefined);
        assert.equal(launch('fpga', 'micro-python').environment, undefined);
        assert.deepEqual(p.pcReplEnv('fpga', true), {});
        assert.deepEqual(p.pcReplEnv('pc-sim', false), {});
        process.env[key] = '1';
        assert.deepEqual(p.pcReplEnv('pc-sim', true), {});
        assert.equal(launch('pc-sim', 'micro-python').environment, undefined);
    } finally {
        if (old === undefined) delete process.env[key];
        else process.env[key] = old;
    }
});
