// SPDX-License-Identifier: Apache-2.0
'use strict';
const fs = require('node:fs/promises');
const path = require('node:path');
const exec = require('node:util').promisify(require('node:child_process').execFile);

const modes = {
    'micro-python': ['pc-sim', 'fpga'],
    'bare-metal': ['pc-sim', 'fpga'],
    'standalone-kernel': ['verilator', 'fpga'],
};

function select(saved, kernels) {
    const mode = Object.hasOwn(modes, saved.mode) ? saved.mode : 'bare-metal';
    const targets = modes[mode];
    const target = targets.includes(saved.target) ? saved.target : targets[0];
    const kernel = kernels.includes(saved.kernel)
        ? saved.kernel
        : kernels.includes('simple')
          ? 'simple'
          : kernels[0];
    return { mode, target, kernel };
}
async function makeInfo(cwd, args) {
    return (await exec('make', ['--no-print-directory', ...args], { cwd, timeout: 15000 })).stdout;
}
async function kernelsAt(cwd) {
    const list = (await makeInfo(cwd, ['list-kernels'])).trim().split(/\s+/);
    if (!list.includes('all') || !list.every((x) => /^[a-z][a-z0-9_]*$/.test(x)))
        throw new Error('Unable to read the kernel list. Check the project Makefile.');
    return list;
}
function flags({ mode, target, kernel }, kernels, debug = false) {
    if (!Object.hasOwn(modes, mode) || !modes[mode].includes(target))
        throw new Error('Select a valid program and target.');
    const result = ['TARGET=' + target, 'MODE=' + mode];
    if (mode === 'standalone-kernel') {
        if (!kernels.includes(kernel)) throw new Error('Select a kernel from this checkout.');
        result.push('TEST_KERNEL=' + kernel);
    }
    // Standalone firmware always uses the SDK’s optimized build with DWARF.
    if (debug && mode !== 'standalone-kernel') result.push('DEBUG=yes');
    return result;
}
async function program(cwd, args) {
    const output = await makeInfo(cwd, ['config', ...args]);
    const file = /^PROGRAM=(.+)$/m.exec(output)?.[1];
    if (!file || !path.isAbsolute(file)) throw new Error('Make did not report a program path.');
    await fs.access(file);
    return file;
}
function command(text) {
    return { text, ignoreFailures: false };
}
// Also cover existing PC Sim binaries before the next SDK rebuild.
// An explicit SDL setting takes precedence. Leave the desktop and other
// simulator modes alone.
function pcReplEnv(target, microPython) {
    return target === 'pc-sim' && microPython && process.env.SDL_VIDEO_X11_NET_WM_PING === undefined
        ? { SDL_VIDEO_X11_NET_WM_PING: '0' }
        : {};
}

function debugConfig({ target, mode }, cwd, program, gdb, endpoint, bridge, progressFile, reset = 'reset halt') {
    const pc = target === 'pc-sim';
    const config = {
        name: 'ZTACHIP • ' + { fpga: 'FPGA', verilator: 'HW simulator', 'pc-sim': 'PC Sim' }[target],
        type: 'cppdbg',
        request: 'launch',
        program,
        cwd,
        MIMode: 'gdb',
        miDebuggerPath: gdb,
        externalConsole: false,
        internalConsoleOptions: 'neverOpen',
        stopAtEntry: pc,
    };
    if (pc) {
        // Only redirect the program. Keep the C++ debugger on its own terminal.
        if (endpoint?.startsWith('/dev/pts/')) config.setupCommands = [command('-inferior-tty-set ' + endpoint)];
        const env = pcReplEnv(target, mode === 'micro-python');
        if (Object.keys(env).length)
            config.environment = Object.entries(env).map(([name, value]) => ({ name, value }));
        return config;
    }
    const quote = (x) => JSON.stringify(x);
    const cli = (x) => '-interpreter-exec console ' + quote(x);
    const fpga = target === 'fpga';
    // Kernel DWARF paths start at SW (apps/.../kernels/name.m.c).
    // Let the native C++ adapter use those lines for F10 and breakpoints.
    const steps = ['-environment-directory ' + quote(path.join(cwd, 'SW'))];
    if (fpga) {
        steps.push('-gdb-set architecture riscv:rv32');
        if (reset !== 'none') steps.push(cli('monitor ' + reset));
        if (progressFile) steps.push('-gdb-set logging file ' + progressFile, '-gdb-set logging enabled on');
        steps.push('-target-download');
        if (progressFile) steps.push('-gdb-set logging enabled off', '-gdb-set logging file gdb.txt');
    }
    steps.push(cli('source ' + path.join(cwd, 'tools/gdb/zta.py')));
    if (bridge) steps.push(cli('source ' + bridge));
    // Keep generated macro helpers out of source-level Step Into.
    steps.push(cli('skip -gfile *.m.h'));
    // The remote entry stop is registered through VS Code (see breakpoints.js).
    // stopAtEntry on this remote also stops on attach in crt.S, before main.
    if (mode === 'standalone-kernel') steps.push('-break-insert -t kernel_failed');
    return {
        ...config,
        miDebuggerServerAddress: endpoint,
        // Keep raw GDB breakpoints (kernel_failed and zta break) as normal stops.
        unknownBreakpointHandling: 'stop',
        setupCommands: [command('-gdb-set remotetimeout ' + (fpga ? '60' : 'unlimited'))],
        postRemoteConnectCommands: steps.map(command),
        launchCompleteCommand: 'exec-continue',
    };
}

function address(value) {
    const match = /^([\w.-]+):(\d{1,5})$/.exec(value);
    if (!match || !+match[2] || +match[2] > 65535) throw new Error('Set OpenOCD to host:port.');
    return value;
}
async function findGDB(target, configured, cwd) {
    if (target === 'pc-sim') {
        await exec('gdb', ['--version'], { timeout: 8000 });
        return 'gdb';
    }
    // Let the checkout resolve the same absolute path as the command line.
    // Pass an explicit preference directly as argv, never through a shell.
    const output = configured
        ? (await exec('python3', ['tools/toolchain/check.py', '--gdb', configured], { cwd, timeout: 25000 })).stdout
        : await makeInfo(cwd, ['zta-gdb', 'TARGET=' + target]);
    const file = output.trim();
    if (!path.isAbsolute(file) || file.includes('\n')) throw Error('Invalid debugger path from the ZTACHIP SDK.');
    return file;
}
function boardRun(endpoint, reset = 'reset halt') {
    // OpenOCD resumes the board. Disconnect without leaving an interactive GDB attached.
    return [
        '-gdb-set remotetimeout 60',
        '-target-select remote ' + address(endpoint),
        '-gdb-set architecture riscv:rv32',
        ...(reset === 'none' ? [] : ['-interpreter-exec console "monitor ' + reset + '"']),
        '-target-download',
        '-interpreter-exec console "monitor resume"',
        '-target-disconnect',
    ];
}
function probeArgs({ expr, vm, core, thread }) {
    if (![vm, core, thread].every((n, i) => Number.isInteger(n) && n >= 0 && n < [2, 32, 16][i]))
        throw new Error('Choose VM 0–1, core 0–31 and thread 0–15.');
    if (typeof expr !== 'string' || !/^[\w.!@:\[\]>-]{1,192}(?: \w{1,8})?$/.test(expr) || !/::|->/.test(expr))
        throw new Error('Choose an accelerator symbol or enter an SRAM field such as ws->scale[0].');
    return ['probe', vm, core, thread, expr].join(' ');
}
async function inspect(session, frameId, cmd) {
    const data = await session.customRequest('evaluate', {
        expression: '-exec zta-ui ' + cmd,
        context: 'repl',
        frameId,
    });
    const line = data.result.split(/\r?\n/).find((s) => s.startsWith('ZTA_UI '));
    if (!line) throw new Error(data.result.slice(0, 300) || 'No response from the ZTACHIP debugger.');
    const reply = JSON.parse(line.slice(7));
    if (reply?.error) throw new Error(reply.error);
    return reply;
}
// Keep at most one GDB evaluation in flight. A resume or a newer stop
// invalidates this frame, including responses that arrive out of order.
async function waitIdle(session, frameId, valid) {
    let delay = 10;
    while (valid()) {
        const ready = await inspect(session, frameId, 'idle');
        if (!valid()) return false;
        if (ready === true) return true;
        if (ready !== false) throw Error('Unexpected accelerator status.');
        await new Promise((resolve) => setTimeout(resolve, delay));
        delay = Math.min(100, delay * 2);
    }
    return false;
}
module.exports = {
    waitIdle,
    modes,
    select,
    kernelsAt,
    flags,
    program,
    pcReplEnv,
    debugConfig,
    address,
    findGDB,
    boardRun,
    probeArgs,
    inspect,
};
