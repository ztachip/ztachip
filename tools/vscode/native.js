// SPDX-License-Identifier: Apache-2.0
'use strict';
const fs = require('node:fs/promises');
const { existsSync } = require('node:fs');
const path = require('node:path');

const profile = { name: 'ZTACHIP', type: 'ztachip', request: 'launch', internalConsoleOptions: 'neverOpen' };
const definition = { type: 'ztachip', action: 'build' };
const defaults = {
    'launch.json': { version: '0.2.0', configurations: [profile] },
    'tasks.json': {
        version: '2.0.0',
        tasks: [
            {
                ...definition,
                label: 'ZTACHIP: Build',
                group: { kind: 'build', isDefault: true },
                presentation: { reveal: 'always', focus: false, panel: 'dedicated' },
                problemMatcher: ['$gcc'],
            },
            {
                type: 'ztachip',
                action: 'rebuild',
                label: 'ZTACHIP: Rebuild',
                group: 'build',
                presentation: { reveal: 'always', focus: false, panel: 'dedicated' },
                problemMatcher: ['$gcc'],
            },
        ],
    },
};

function projectFolder(workspace) {
    return workspace.workspaceFolders?.find((f) =>
        ['Makefile', 'tools/project.mk', 'SW/tests/modules.mk'].every((name) =>
            existsSync(path.join(f.uri.fsPath, name)),
        ),
    );
}
async function setupDefaults(workspace, log) {
    if (!workspace.isTrusted || process.platform !== 'linux') return;
    const folder = projectFolder(workspace);
    if (!folder) return;
    try {
        const created = await installDefaults(folder.uri.fsPath);
        if (created.length) log.appendLine('Set up ' + created.join(' and ') + ' in .vscode.');
    } catch (e) {
        log.appendLine('Could not create VS Code defaults. ' + e.message);
    }
}
async function installDefaults(root) {
    const dir = path.join(root, '.vscode');
    await fs.mkdir(dir, { recursive: true });
    if (!(await fs.lstat(dir)).isDirectory()) throw Error('Skipping linked .vscode directory.');
    const created = [];
    for (const [file, value] of Object.entries(defaults)) {
        try {
            await fs.writeFile(path.join(dir, file), JSON.stringify(value, null, 4) + '\n', { flag: 'wx' });
            created.push(file);
        } catch (e) {
            if (e.code !== 'EEXIST') throw e;
            // The first releases generated only the default Build task.
            // Upgrade that exact template. Leave customized files and links alone.
            if (file !== 'tasks.json') continue;
            const target = path.join(dir, file);
            if (!(await fs.lstat(target)).isFile()) continue;
            const old = { ...value, tasks: value.tasks.slice(0, 1) };
            const current = await fs.readFile(target, 'utf8');
            if (current.replace(/\r\n/g, '\n').trimEnd() !== JSON.stringify(old, null, 4)) continue;
            const updated = JSON.stringify(value, null, 4) + '\n';
            await fs.writeFile(target, current.includes('\r\n') ? updated.replace(/\n/g, '\r\n') : updated);
            created.push(file);
        }
    }
    return created;
}

function buildTask(v, folder, args, existing, action = existing?.definition.action || 'build') {
    if (!['build', 'rebuild'].includes(action)) throw Error('Unknown ZTACHIP task.');
    const force = action === 'rebuild';
    // The SDK owns the release/debug output paths and simulator dependencies.
    const makeArgs = [action, ...args];
    const task = new v.Task(
        existing?.definition || { ...definition, action },
        folder,
        existing?.name || (force ? 'Rebuild' : 'Build'),
        'ZTACHIP',
        new v.ProcessExecution('bash', [path.join(__dirname, 'build.sh'), ...makeArgs], { cwd: folder.uri.fsPath }),
        ['$gcc'],
    );
    task.group = existing?.group || v.TaskGroup.Build;
    task.presentationOptions = {
        reveal: existing?.presentationOptions?.reveal ?? v.TaskRevealKind.Always,
        panel: v.TaskPanelKind.Dedicated,
        clear: true,
        showReuseMessage: false,
        echo: false,
        focus: false,
    };
    return task;
}

// A restart needs a fresh launcher, in particular a new Verilator port.
// Wait for the matching session to terminate before opening its replacement.
async function stopSession(debug, session) {
    let done, timer;
    const ended = new Promise((resolve) => (done = resolve));
    const sub = debug.onDidTerminateDebugSession((s) => {
        if (s.id === session.id) done(true);
    });
    try {
        await debug.stopDebugging(session);
        timer = setTimeout(() => done(false), 10000);
        if (!(await ended)) throw Error('Still waiting for the ZTACHIP session to close.');
    } finally {
        clearTimeout(timer);
        sub.dispose();
    }
}

// Report both standard task builds and builds started by the native launcher.
function observeBuild(v, log, update) {
    const active = new Map();
    let result;
    function end(execution, code) {
        const item = active.get(execution);
        if (!item) return;
        item.progress.dispose();
        active.delete(execution);
        if (active.size) return;
        const kind = code === undefined ? 'stopped' : code === 0 ? 'success' : 'failed';
        const label = item.name + ' ' + { stopped: 'stopped', success: 'succeeded', failed: 'failed' }[kind];
        const elapsed = ((Date.now() - item.started) / 1000).toFixed(1) + ' s';
        log.appendLine(label + ' · ' + elapsed);
        result?.dispose();
        const icon = { success: 'check', failed: 'error', stopped: 'circle-slash' }[kind];
        result = v.window.setStatusBarMessage('$(' + icon + ') ZTACHIP · ' + label + ' · ' + elapsed, 10000);
        update({ kind, label, elapsed });
    }
    const subs = [
        v.tasks.onDidStartTask(({ execution }) => {
            const task = execution.task;
            if (task.definition.type !== 'ztachip' || !['build', 'rebuild'].includes(task.definition.action))
                return;
            const name = task.definition.action === 'rebuild' ? 'Rebuild' : 'Build';
            const label = name + 'ing…';
            result?.dispose();
            log.appendLine(['make', ...(task.execution?.args?.slice(1) || [])].join(' '));
            active.set(execution, {
                name,
                started: Date.now(),
                progress: v.window.setStatusBarMessage('$(sync~spin) ZTACHIP · ' + label),
            });
            update({ kind: 'busy', label });
        }),
        v.tasks.onDidEndTaskProcess(({ execution, exitCode }) => end(execution, exitCode)),
        v.tasks.onDidEndTask(({ execution }) => end(execution, undefined)),
    ];
    return {
        get running() {
            return active.size > 0;
        },
        dispose() {
            for (const sub of subs) sub.dispose();
            for (const item of active.values()) item.progress.dispose();
            result?.dispose();
            active.clear();
        },
    };
}

// Both F5 paths use the same task terminal as Run Build Task. Subscribe
// before executeTask, since an incremental build can finish almost instantly.
async function beforeLaunch(tasks, task, token) {
    let execution, done;
    const ended = new Promise((resolve) => {
        done = resolve;
    });
    const early = new Map();
    const listener = tasks.onDidEndTaskProcess((e) => {
        if (!execution) early.set(e.execution, e.exitCode);
        else if (e.execution === execution) done(e.exitCode);
    });
    // A task can end before the Make process exists, e.g. on immediate termination.
    const taskEnd = tasks.onDidEndTask?.((e) => {
        if (!execution) {
            if (!early.has(e.execution)) early.set(e.execution, undefined);
        } else if (e.execution === execution) done(undefined);
    });
    const cancelled = token?.onCancellationRequested(() => {
        execution?.terminate();
        done(undefined);
    });
    try {
        if (token?.isCancellationRequested) return false;
        execution = await tasks.executeTask(task);
        if (token?.isCancellationRequested) {
            execution.terminate();
            return false;
        }
        if (early.has(execution)) done(early.get(execution));
        const code = await ended;
        if (token?.isCancellationRequested || code === undefined) return false;
        // model.sh already prints the outcome in Terminal. Throwing here
        // would repeat an expected task failure in a notification popup.
        if (task.definition?.action === 'model') return code === 0;
        if (code !== 0) throw Error('Build failed or was cancelled. See the ZTACHIP build task in Terminal.');
        return true;
    } finally {
        listener.dispose();
        taskEnd?.dispose();
        cancelled?.dispose();
    }
}

// Ctrl+F5 must run the simulator or load the board without trying to run a
// RISC-V binary on the host. VS Code owns the lifetime and Stop action.
class RunAdapter {
    constructor(v, start, stop, toggle) {
        this.output = new v.EventEmitter();
        this.onDidSendMessage = this.output.event;
        this.start = start;
        this.stop = stop;
        this.toggle = toggle;
        this.seq = 0;
    }
    send(msg) {
        this.output.fire({ seq: ++this.seq, ...msg });
    }
    event(event, body = {}) {
        this.send({ type: 'event', event, body });
    }
    finish() {
        if (this.ended) return;
        this.ended = true;
        this.event('terminated');
    }
    async handleMessage(m) {
        if (m.type !== 'request') return;
        const reply = (body = {}, error) =>
            this.send({
                type: 'response',
                request_seq: m.seq,
                command: m.command,
                success: !error,
                body,
                ...(error ? { message: error.message } : {}),
            });
        try {
            switch (m.command) {
                case 'initialize':
                    return reply({ supportsConfigurationDoneRequest: true, supportsTerminateRequest: true });
                case 'launch':
                    this.event('initialized');
                    await this.start();
                    reply();
                    return;
                case 'threads':
                    return reply({ threads: [{ id: 1, name: 'ZTACHIP' }] });
                case 'pause':
                case 'continue': {
                    if (!this.toggle) throw Error('Use F5 to pause this target.');
                    const paused = await this.toggle(m.command === 'pause');
                    reply({ allThreadsContinued: !paused });
                    this.event(paused ? 'stopped' : 'continued', {
                        threadId: 1,
                        reason: 'pause',
                        allThreadsStopped: paused,
                        allThreadsContinued: !paused,
                    });
                    return;
                }
                case 'stackTrace':
                    return reply({ stackFrames: [], totalFrames: 0 });
                case 'disconnect':
                case 'terminate':
                    reply();
                    this.stop();
                    this.finish();
                    return;
                default:
                    return reply();
            }
        } catch (e) {
            reply({}, e);
            if (m.command === 'launch') {
                this.stop();
                this.finish();
            }
        }
    }
    dispose() {
        if (!this.ended) this.stop();
        this.output.dispose();
    }
}
module.exports = {
    projectFolder,
    setupDefaults,
    observeBuild,
    stopSession,
    profile,
    defaults,
    buildTask,
    installDefaults,
    beforeLaunch,
    RunAdapter,
};
