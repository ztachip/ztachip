// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const os = require('node:os');
const path = require('node:path');
const native = require('../native');
const manifest = require('../package.json').contributes;

test('One default build task and one ZTACHIP launch. User JSONC is preserved', async (t) => {
    const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'zta-task-'));
    t.after(() => fs.rm(dir, { recursive: true, force: true }));
    assert.deepEqual(await native.installDefaults(dir), ['launch.json', 'tasks.json']);
    const file = path.join(dir, '.vscode/launch.json');
    const original = JSON.parse(await fs.readFile(file, 'utf8'));
    assert.deepEqual(original.configurations, manifest.debuggers[0].initialConfigurations);
    assert.equal(original.configurations[0].internalConsoleOptions, 'neverOpen');
    const task = native.defaults['tasks.json'].tasks[0];
    assert.equal(task.type, manifest.taskDefinitions[0].type);
    assert(task.group.isDefault);
    const builtins = JSON.parse(await fs.readFile(path.join(dir, '.vscode/tasks.json'), 'utf8'));
    assert.deepEqual(
        builtins.tasks.map((t) => t.label),
        ['ZTACHIP: Build', 'ZTACHIP: Rebuild'],
    );
    assert.equal(builtins.tasks[1].action, 'rebuild');
    assert.equal(builtins.tasks.filter((t) => t.group?.isDefault).length, 1);
    await fs.writeFile(file, '// mine\n{}');
    await fs.unlink(path.join(dir, '.vscode/tasks.json'));
    assert.deepEqual(await native.installDefaults(dir), ['tasks.json']);
    assert.deepEqual(await native.installDefaults(dir), []);
    assert.equal(await fs.readFile(file, 'utf8'), '// mine\n{}');
});
function launcher() {
    const execution = {
        terminate() {
            this.stopped = true;
        },
    };
    const tasks = {
        onDidEndTaskProcess(fn) {
            this.end = fn;
            return { dispose: () => delete this.end };
        },
        async executeTask() {
            return execution;
        },
    };
    const token = {
        onCancellationRequested(fn) {
            this.cancel = fn;
            return { dispose: () => delete this.cancel };
        },
    };
    return { tasks, token, execution, run: () => native.beforeLaunch(tasks, {}, token) };
}
test('The launcher handles instant Make completion and unrelated task exits', async () => {
    const { tasks, execution, run } = launcher();
    tasks.executeTask = async () => {
        tasks.end({ execution, exitCode: 0 });
        tasks.end({ execution: {}, exitCode: 1 });
        return execution;
    };
    assert.equal(await run(), true);
    assert(!tasks.end);
});
test('Failure or cancellation blocks launch and detaches listeners', async () => {
    const l = launcher();
    const launched = l.run();
    l.tasks.end({ execution: l.execution, exitCode: 2 });
    await assert.rejects(launched, /Build failed/);
    assert(!l.tasks.end && !l.token.cancel);
    const other = launcher();
    const started = other.run();
    await Promise.resolve();
    other.token.isCancellationRequested = true;
    other.token.cancel();
    assert.equal(await started, false);
    assert(other.execution.stopped);
    assert(!other.tasks.end && !other.token.cancel);
});
test('Ctrl+F5 adapter supports the standard launch and stop lifecycle with Verilator pause and resume', async () => {
    const sent = [],
        changes = [];
    class Emitter {
        fire(m) {
            sent.push(m);
        }
        dispose() {}
    }
    const a = new native.RunAdapter(
        { EventEmitter: Emitter },
        () => changes.push('start'),
        () => changes.push('stop'),
        (v) => v,
    );
    const commands = [
        'initialize',
        'launch',
        'configurationDone',
        'threads',
        'pause',
        'continue',
        'terminate',
    ];
    for (const [i, command] of commands.entries())
        await a.handleMessage({ type: 'request', seq: i + 1, command });
    a.finish();
    a.dispose();
    assert.deepEqual(changes, ['start', 'stop']);
    assert.deepEqual(
        sent.filter((m) => m.type === 'response' && m.success).map((m) => m.command),
        commands,
    );
    assert.deepEqual(
        sent.filter((m) => m.type === 'event').map((m) => m.event),
        ['initialized', 'stopped', 'continued', 'terminated'],
    );
});
test('Build status follows task execution and ignores unrelated tasks', () => {
    const events = [],
        listener = {},
        task = { definition: { type: 'ztachip', action: 'build' } };
    const tasks = Object.fromEntries(
        ['onDidStartTask', 'onDidEndTaskProcess', 'onDidEndTask'].map((name) => [
            name,
            (fn) => {
                listener[name] = fn;
                return { dispose() {} };
            },
        ]),
    );
    const observer = native.observeBuild(
        { tasks, window: { setStatusBarMessage: () => ({ dispose() {} }) } },
        { appendLine() {} },
        (m) => events.push(m.kind),
    );
    listener.onDidStartTask({ execution: { task: { definition: { type: 'shell' } } } });
    assert(!observer.running);
    for (const exitCode of [0, 1, undefined]) {
        const execution = { task };
        listener.onDidStartTask({ execution });
        assert(observer.running);
        listener.onDidEndTaskProcess({ execution, exitCode });
        listener.onDidEndTask({ execution });
        assert(!observer.running);
    }
    observer.dispose();
    assert.deepEqual(events, ['busy', 'success', 'busy', 'failed', 'busy', 'stopped']);
});
test('Automatic setup runs in trusted project roots and keeps user settings', async (t) => {
    const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'zta-root-'));
    t.after(() => fs.rm(dir, { recursive: true, force: true }));
    const workspace = { workspaceFolders: [{ uri: { fsPath: dir } }] },
        log = { appendLine() {} };
    await native.setupDefaults(workspace, log);
    for (const name of ['Makefile', 'tools/project.mk', 'SW/tests/modules.mk']) {
        await fs.mkdir(path.dirname(path.join(dir, name)), { recursive: true });
        await fs.writeFile(path.join(dir, name), '');
    }
    await native.setupDefaults(workspace, log);
    await assert.rejects(fs.stat(path.join(dir, '.vscode')));
    workspace.isTrusted = true;
    await native.setupDefaults(workspace, log);
    const tasks = path.join(dir, '.vscode/tasks.json');
    assert.deepEqual(JSON.parse(await fs.readFile(tasks)), native.defaults['tasks.json']);
    await fs.writeFile(tasks, '// unchanged\n{}');
    await native.setupDefaults(workspace, log);
    assert.equal(await fs.readFile(tasks, 'utf8'), '// unchanged\n{}');
});
test('Immediate termination before Make starts also cancels the launch', async () => {
    const l = launcher();
    l.tasks.onDidEndTask = (fn) => {
        l.tasks.finish = fn;
        return { dispose() {} };
    };
    const launched = l.run();
    l.tasks.finish({ execution: l.execution });
    assert.equal(await launched, false);
});
test('Rebuild forces only the selected Make build across all six program/target pairs', () => {
    const project = require('../project');
    const v = {
        Task: class {
            constructor(definition, folder, name, source, execution) {
                Object.assign(this, { definition, folder, name, source, execution });
            }
        },
        ProcessExecution: class {
            constructor(command, args, options) {
                Object.assign(this, { command, args, options });
            }
        },
        TaskGroup: { Build: {} },
        TaskRevealKind: { Always: 1 },
        TaskPanelKind: { Dedicated: 2 },
    };
    const folder = { uri: { fsPath: '/home/example/ztachip' } };
    const types = manifest.taskDefinitions[0].properties.action.enum;
    assert.deepEqual(types, ['build', 'rebuild']);
    assert(manifest.commands.some((c) => c.command === 'ztachip.rebuild'));
    for (const [mode, targets] of Object.entries(project.modes)) {
        for (const target of targets) {
            const args = project.flags({ mode, target, kernel: 'simple' }, ['simple', 'all']);
            const build = native.buildTask(v, folder, args);
            const rebuild = native.buildTask(v, folder, args, undefined, 'rebuild');
            assert.equal(rebuild.name, 'Rebuild');
            assert.equal(rebuild.definition.action, 'rebuild');
            assert.equal(rebuild.execution.command, 'bash');
            assert.equal(rebuild.execution.args[0], path.resolve(__dirname, '../build.sh'));
            assert.equal(build.presentationOptions.showReuseMessage, false);
            assert.equal(rebuild.execution.options.cwd, folder.uri.fsPath);
            assert.deepEqual(build.execution.args.slice(1), ['build', ...args]);
            assert.deepEqual(rebuild.execution.args.slice(1), ['rebuild', ...args]);
            const configured = native.buildTask(v, folder, args, { definition: rebuild.definition });
            assert.deepEqual(configured.execution.args, rebuild.execution.args);
            assert.equal(build.definition.action, 'build');
        }
    }
    assert.throws(() => native.buildTask(v, folder, [], undefined, 'clean'));
});

test('Only the unmodified legacy Build-only template gains a Rebuild entry', async (t) => {
    const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'zta-upgrade-'));
    t.after(() => fs.rm(dir, { recursive: true, force: true }));
    const file = path.join(dir, '.vscode', 'tasks.json');
    await native.installDefaults(dir);
    const both = native.defaults['tasks.json'];
    const old = { ...both, tasks: [both.tasks[0]] };
    await fs.writeFile(file, JSON.stringify(old, null, 4) + '\n');
    assert.deepEqual(await native.installDefaults(dir), ['tasks.json']);
    assert.deepEqual(JSON.parse(await fs.readFile(file)), both);
    assert.deepEqual(await native.installDefaults(dir), []);
    const custom = JSON.stringify({ ...old, tasks: [...old.tasks, { label: 'Mine' }] }, null, 4);
    await fs.writeFile(file, custom);
    await native.installDefaults(dir);
    assert.equal(await fs.readFile(file, 'utf8'), custom);
});

test('Terminal ends with the outcome and passes the Make exit code to the debug launcher', async (t) => {
    const { spawnSync } = require('node:child_process');
    const dir = await fs.mkdtemp(path.join(os.tmpdir(), 'zta task '));
    t.after(() => fs.rm(dir, { recursive: true, force: true }));
    const script = path.resolve(__dirname, '../build.sh');
    await fs.mkdir(path.join(dir, 'tools'));
    await fs.writeFile(path.join(dir, 'tools/project.mk'), '');
    function run(...args) {
        return spawnSync('bash', [script, ...args], { cwd: dir, encoding: 'utf8' });
    }
    for (const action of ['build', 'rebuild']) {
        for (const fail of [false, true]) {
            await fs.writeFile(path.join(dir, 'Makefile'),
                action + ':\n\t@echo compiling\n\t@' + (fail ? 'false' : 'true') + '\n');
            const result = run(action, 'TARGET=pc-sim', 'MODE=bare-metal');
            assert.equal(result.status, fail ? 2 : 0);
            assert.equal(result.stdout.trimEnd().split('\n').at(-1),
                'ZTACHIP ' + action.toUpperCase() + ' COMPLETE - ' + (fail ? 'FAILED (exit 2)' : 'SUCCESS'));
            assert.equal(result.stdout.match(/compiling/g).length, 1);
        }
    }
    await fs.writeFile(path.join(dir, 'Makefile'), 'build:\n\t@echo compiled $(DEBUG)\n');
    const app = run('rebuild', 'TARGET=pc-sim', 'MODE=bare-metal');
    assert.equal(app.status, 0);
    assert.match(app.stdout, /compiled no\ncompiled yes\n/);
    const testBuild = run('rebuild', 'TARGET=fpga', 'MODE=standalone-kernel', 'TEST_KERNEL=simple');
    assert.equal(testBuild.status, 0);
    assert.equal(testBuild.stdout.match(/compiled/g).length, 1);
});
