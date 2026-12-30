// SPDX-License-Identifier: Apache-2.0
'use strict';
const vscode = require('vscode');
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { randomBytes } = require('node:crypto');
const project = require('./project');
const models = require('./models');
const download = require('./download');
const board = require('./board');
const jtag = require('./jtag');
const host = require('./host');
const native = require('./native');
const serial = require('./serial');
const { createSerialPanel } = require('./serialPanel');
const { breakOnMain, createBreakpoints, createTree, normalizeBreakpointStop } = require('./breakpoints');
const { createInspector } = require('./inspector');

function activate(context) {
    const { window: ui, workspace, debug, commands, tasks, Uri } = vscode;
    const register = (d) => {
        context.subscriptions.push(d);
        return d;
    };
    const state = context.workspaceState;
    // Keep diagnostics in the extension host log. Builds use the task terminal.
    const diagnostic = (s) => console.info('[ZTACHIP]', s.trimEnd());
    const log = { append: diagnostic, appendLine: diagnostic };
    const views = new Map();
    const projectView = 'ztachip.project';
    const memoryView = 'ztachip.memoryView';
    const riscvView = 'ztachip.riscvView';
    const activityView = 'ztachip.activityView';
    function send(m) {
        for (const [id, entry] of views) {
            if (!entry.ready) continue;
            if (id === projectView && m.type !== 'state') continue;
            if (id === riscvView && !['state', 'reset'].includes(m.type)) continue;
            if (id !== memoryView && ['catalog', 'result'].includes(m.type)) continue;
            const message = id === memoryView && m.type === 'stop' ? { ...m, trace: undefined } : m;
            void entry.panel.webview.postMessage(message);
        }
    }
    const safe =
        (fn) =>
        (...args) =>
            Promise.resolve()
                .then(() => fn(...args))
                .catch((err) => ui.showErrorMessage(err.message));
    const consoleView = register(createSerialPanel(vscode, configureWebview, () => job, pasteMicroPython));
    const savedTargets = state.get('targets', {});
    let folder,
        selection,
        job,
        phase,
        loading,
        revision = 0,
        lastTrace,
        lastFrame;
    let kernels = [],
        port = '',
        boardTest = '',
        devices = [],
        uart = state.get('serial', 'auto'),
        error = '';
    const config = () => workspace.getConfiguration('ztachip', folder?.uri);
    const boardSettings = () => jtag.settings(state.get('jtag', {}), config());
    const inspector = register(createInspector(send));
    const builds = register(
        native.observeBuild(vscode, log, () => {
            if (!builds.running) revision++;
            render();
        }),
    );
    const breaks = register(createBreakpoints(vscode, ({ rows }) => tree.update(rows)));
    const tree = register(createTree(vscode, breaks, safe, updateBreakpoints));
    function updateBreakpoints(force = false) {
        if (!selection || selection.target === 'pc-sim') return;
        if (tree.visible)
            breaks
                .sync(folder.uri.fsPath, selection, revision, force)
                .catch((e) => log.appendLine(e.message));
    }
    let launchBusy, gdbSession, serialActive, panelAction, pendingDDR;
    function stopId() {
        if (job?.debug && job.remote && job.paused && job.frame?.id !== undefined && (job.trace || job.issue))
            return job.session.id + '/' + job.seq;
    }
    function offerDDR() {
        const entry = views.get(memoryView);
        if (!pendingDDR || !entry?.ready || !entry.panel.visible) return;
        if (pendingDDR.stopId === stopId())
            void entry.panel.webview.postMessage(pendingDDR);
        pendingDDR = undefined;
    }
    function render() {
        const busy = !!job || builds.running || !!panelAction;
        if (launchBusy !== busy) {
            launchBusy = busy;
            void commands.executeCommand('setContext', 'ztachip.launchBusy', busy);
        }
        // Only FPGA and Verilator have accelerator debug registers.
        const debugging = !!(job?.debug && job.remote && job.session);
        if (debugging !== gdbSession) {
            gdbSession = debugging;
            void commands.executeCommand('setContext', 'ztachip.gdbSession', debugging);
        }
        const connected = !!job?.serial;
        if (connected !== serialActive) {
            serialActive = connected;
            void commands.executeCommand('setContext', 'ztachip.serialActive', connected);
        }
        inspector.sync(job, phase);
        if (pendingDDR && pendingDDR.stopId !== stopId()) pendingDDR = undefined;
        consoleView.update(job, selection, port);
        updateBreakpoints();
        send({
            type: 'state',
            selection,
            tftpDir: state.get('tftpDir', ''),
            jtag: selection?.target === 'fpga' ? { ...boardSettings(), devices, uart, boardTest } : undefined,
            kernels,
            targets: project.modes,
            error,
            phase,
            loadPercent: job?.loadPercent,
            busy: !!job,
            panelAction,
            attached: !!job?.session,
            building: builds.running,
            paused: !!job?.paused,
            stopId: stopId(),
            debug: !!job?.debug,
            frame: job?.paused ? job.frame : lastFrame,
            issue: job?.paused ? job.issue : undefined,
            waiting: !!job?.paused && job.remote && job.debug && !job.trace && !job.issue,
        });
    }
    function resetSelection() {
        lastTrace = lastFrame = undefined;
        tree.update([]);
        send({ type: 'reset' });
    }
    function updateProjectContext() {
        void commands.executeCommand('setContext', 'ztachip.pcSim', selection?.target === 'pc-sim');
        void commands.executeCommand('setContext', 'ztachip.workspace', !!folder);
        void commands.executeCommand(
            'setContext',
            'ztachip.kernelTarget',
            !!selection && selection.target !== 'pc-sim',
        );
    }
    function transition(j, next) {
        if (job !== j) return;
        if (phase === 'loading' && next !== phase) endDownload(j);
        phase = next;
        render();
    }
    function beginDownload(j) {
        try {
            const total = download.loadBytes(j.file);
            if (!total) return;
            j.progress = download.progress(total, (percent) => {
                if (job !== j || phase !== 'loading') return;
                j.loadPercent = percent;
                if (percent === 100) {
                    j.mirror?.dispose();
                    j.mirror = undefined;
                }
                const view = views.get(projectView);
                if (view?.ready) void view.panel.webview.postMessage({ type: 'progress', percent });
            }, (message) => {
                if (job === j && phase === 'loading') void ui.showWarningMessage(message);
            });
            if (j.debug) j.mirror = download.mirror(j.progress.line);
        } catch (e) {
            log.appendLine('FPGA load progress unavailable. ' + e.message);
        }
    }
    function endDownload(j) {
        j.mirror?.dispose();
        j.progress?.dispose();
        j.mirror = j.progress = j.loadPercent = undefined;
    }
    function refresh() {
        if (loading) return loading;
        if (job) return Promise.resolve();
        loading = (async () => {
            const prev = folder;
            folder = native.projectFolder(workspace);
            if (prev?.uri.fsPath !== folder?.uri.fsPath) {
                resetSelection();
            }
            selection = undefined;
            error = '';
            if (!folder) throw Error('Open the ztachip folder containing Makefile, SW and tools.');
            if (process.platform !== 'linux')
                throw Error('Open this workspace on Linux to use the toolchain.');
            kernels = await project.kernelsAt(folder.uri.fsPath);
            selection = project.select(state.get('selection', {}), kernels);
            devices = selection.target === 'fpga' ? jtag.devices() : [];
            revision++;
        })()
            .catch((e) => {
                error = e.message;
            })
            .finally(() => {
                loading = undefined;
                updateProjectContext();
                render();
            });
        return loading;
    }
    async function requireProject(scope) {
        if (!selection || loading) await refresh();
        if (!selection || !folder) throw Error(error || 'Open a ZTACHIP project.');
        if (scope && scope.uri.fsPath !== folder.uri.fsPath)
            throw Error('Select the ZTACHIP workspace folder.');
    }
    async function selectSerialPort() {
        await requireProject();
        if (job || builds.running) return;
        devices = jtag.devices();
        const selected = await ui.showQuickPick(
            [{ label: 'Auto', value: 'auto' }, ...devices.map((p) => ({
                label: p.file, description: p.serial, value: p.file,
            })), { label: 'Off', value: '' }],
            { title: 'FPGA serial port', placeHolder: 'Select a USB UART' },
        );
        if (selected) await configureBoard({ field: 'uart', value: selected.value });
    }
    async function testConnection() {
        const j = job = { choice: { ...selection }, root: folder.uri.fsPath, testing: true };
        boardTest = 'Connecting…';
        transition(j, 'connecting');
        try {
            const gdb = await project.findGDB('fpga', config().get('riscvGDB'), j.root);
            if (job !== j) return;
            await prepareBoard(j);
            if (job !== j) return;
            const pc = await board.probe(j.root, gdb, j.endpoint);
            boardTest = 'Connected to ' + j.endpoint + ' · PC ' + pc;
        } catch (err) {
            boardTest = 'Connection failed. ' + err.message.slice(-500);
        } finally {
            finish(j);
        }
    }
    async function configureBoard({ field, value }) {
        if (job || builds.running) return;
        devices = jtag.devices();
        const prefs = state.get('jtag', {});
        if (field === 'test') return testConnection();
        boardTest = '';
        try {
            if (field === 'uart') {
                if (!['', 'auto', ...devices.map((p) => p.file)].includes(value)) throw Error('Refresh serial ports.');
                uart = value;
                await state.update('serial', uart);
            } else if (field === 'browse' || field === 'executable') {
                const binary = field === 'executable';
                const files = await ui.showOpenDialog({
                    title: binary ? 'Choose a trusted OpenOCD executable' : 'Choose a trusted OpenOCD configuration',
                    canSelectMany: false,
                    filters: binary ? undefined : { 'OpenOCD configuration': ['cfg', 'tcl'] },
                });
                if (files?.length && !job)
                    await state.update('jtag', { ...prefs, [binary ? 'binary' : 'file']: files[0].fsPath });
            } else if (field === 'bundled') {
                await state.update('jtag', { ...prefs, binary: '' });
            } else if (field === 'defaults') {
                uart = 'auto';
                await state.update('serial', undefined);
                await state.update('jtag', undefined);
            } else if (field !== 'refresh') {
                await state.update('jtag', jtag.change(prefs, field, value, devices));
            }
        } finally {
            render();
        }
    }
    async function prepareBoard(j) {
        devices = jtag.devices();
        const prefs = boardSettings();
        const candidates = jtag.candidates(devices, prefs);
        const { endpoint, auto, env } = jtag.connection(prefs);
        j.endpoint = endpoint;
        j.reset = prefs.profile === 'digilent' ? 'reset halt' : prefs.reset;
        port = uart === 'auto' || j.testing ? '' : uart;
        let device = devices.find((p) => p.file === port);
        if (port && !device) throw Error('Serial port ' + port + ' unavailable. Select Auto or Off under JTAG.');
        if (prefs.profile === 'digilent' && prefs.adapter && device?.digilent && prefs.adapter !== device.serial)
            throw Error('Select a UART on the same Digilent board as the JTAG adapter.');
        if (candidates.length > 1) {
            if (!device?.digilent) {
                device = await ui.showQuickPick(candidates.map((p) => ({
                    ...p, label: p.serial || p.file, description: p.file,
                })), { title: 'Choose the Digilent board for this launch' });
                if (!device || job !== j) throw Error('Board selection cancelled.');
            }
            if (!device.serial) throw Error('Connect one board at a time or use a custom OpenOCD configuration.');
            env.ZTA_JTAG_SERIAL = device.serial;
        } else if (uart === 'auto') {
            device = candidates[0];
        }
        if (uart === 'auto') port = device?.file || '';
        if (job !== j) return;
        if (auto) {
            transition(j, 'connecting');
            j.board = board.acquire(j.root, endpoint, log, (message) => {
                if (job !== j) return;
                void ui.showErrorMessage(message);
                if (j.session) void debug.stopDebugging(j.session);
                finish(j);
            }, env);
            await j.board.ready;
        }
    }
    async function choose(field, value) {
        if (job || builds.running || !selection) return;
        if (['mode', 'target', 'kernel'].includes(field)) {
            const next = { ...selection, [field]: value };
            if (field === 'mode') next.target = savedTargets[value];
            selection = project.select(next, kernels);
            devices = selection.target === 'fpga' ? jtag.devices() : [];
            savedTargets[selection.mode] = selection.target;
            resetSelection();
            updateProjectContext();
            await state.update('selection', selection);
            await state.update('targets', savedTargets);
        }
        render();
    }
    async function setupWorkspace() {
        await requireProject();
        const written = await native.installDefaults(folder.uri.fsPath);
        render();
        ui.showInformationMessage(
            written.length
                ? 'Set up ' + written.join(' and ') + ' in .vscode. Custom configurations were kept.'
                : 'Existing VS Code files were kept. Choose ZTACHIP in Run and Debug.',
        );
    }
    async function source(key) {
        if (!folder || !selection) return;
        if (!lastTrace?.rows?.some((r) => r[3] === key)) return;
        await breaks.openLabel(folder.uri.fsPath, job?.choice || selection, key);
    }

    // The standard build task and debug launcher share Make flags. Never
    // execute a command line supplied by a webview or launch.json.
    async function taskFor(existing, action) {
        await requireProject(existing?.scope?.uri ? existing.scope : undefined);
        return native.buildTask(vscode, folder, project.flags(selection, kernels), existing, action);
    }
    register(
        tasks.registerTaskProvider('ztachip', {
            async provideTasks() {
                try {
                    return [await taskFor(), await taskFor(undefined, 'rebuild')];
                } catch {
                    return [];
                }
            },
            async resolveTask(t) {
                if (!['build', 'rebuild'].includes(t.definition.action)) return;
                try {
                    return await taskFor(t);
                } catch (e) {
                    log.appendLine(e.message);
                    void ui.showErrorMessage(e.message);
                    return undefined;
                }
            },
        }),
    );
    async function saveEdits() {
        const edits = (workspace.textDocuments || []).filter(
            (d) => d.isDirty && d.uri.scheme === 'file' && workspace.getWorkspaceFolder(d.uri) === folder,
        );
        if (!(await Promise.all(edits.map((d) => d.save()))).every(Boolean))
            throw Error('Save your edits before starting.');
    }
    function updateTerminal() {
        void commands.executeCommand('setContext', 'ztachip.microPythonTerminal', !!job?.serial?.paste);
    }
    async function pasteMicroPython() {
        const s = job?.serial;
        if (!s?.paste) throw Error('Start a MicroPython serial session first.');
        const code = await vscode.env.clipboard.readText();
        if (job?.serial !== s || job.paused)
            throw Error('Continue to the MicroPython prompt before pasting.');
        await s.paste(code);
    }
    function finish(j) {
        if (job !== j) return;
        endDownload(j);
        job = undefined;
        j.cancel = true;
        j.entry?.dispose();
        clearTimeout(j.startTimer);
        j.cancelSub?.dispose();
        j.serial?.stop();
        consoleView.clear();
        updateTerminal();
        if (j.child?.exitCode === null) j.child.kill();
        j.board?.dispose();
        j.adapter?.finish();
        phase = undefined;
        lastTrace = lastFrame = undefined;
        send({ type: 'reset' });
        render();
    }
    async function openSerial(j, file) {
        const target = j.choice.target;
        j.serial = serial.open(
            j.root,
            target,
            file,
            j.debug,
            (message) => {
                if (job !== j) return;
                j.serial = undefined;
                updateTerminal();
                render();
                if (message) ui.showWarningMessage(message);
                if (target === 'fpga' && (j.debug || j.child)) return;
                if (j.debug && j.session) void debug.stopDebugging(j.session);
                finish(j);
            },
            log,
            j.choice.mode === 'micro-python',
            (data) => {
                if (job === j) consoleView.write(data);
            },
        );
        updateTerminal();
        render();
        return j.serial.ready;
    }
    async function freeRun(j) {
        if (job !== j) throw Error('Launch cancelled.');
        if (j.choice.target === 'fpga') {
            if (port) await openSerial(j, port);
            if (job !== j) return;
            beginDownload(j);
            const proc = (j.child = spawn(j.gdb, ['-q', '-nx', '--interpreter=mi2', j.file], { cwd: j.root }));
            await download.runBoard(proc, project.boardRun(j.endpoint, j.reset), (line) => j.progress?.line(line), log);
            j.child = undefined;
            j.board?.dispose();
            if (job !== j) return;
            if (!j.serial) {
                // The board is autonomous after disconnecting GDB.
                if (job === j) ui.showInformationMessage('Board running. Serial is off.');
                setTimeout(() => finish(j), 0);
            }
        } else await openSerial(j, j.file);
        transition(j, 'running');
    }

    async function resolve(scope, configIn, token) {
        let j;
        try {
            await requireProject(scope);
            if (job || builds.running || panelAction === 'model') throw Error('A ZTACHIP build or session is already active.');
            const choice = { ...selection },
                root = folder.uri.fsPath;
            const withDebug = !configIn.noDebug,
                remote = choice.target !== 'pc-sim';
            if (withDebug && !vscode.extensions.getExtension('ms-vscode.cpptools'))
                throw Error('Install Microsoft C/C++ for F5 debugging.');
            j = job = {
                root,
                choice,
                debug: withDebug,
                remote,
                token: randomBytes(12).toString('hex'),
                seq: 0,
            };
            lastTrace = lastFrame = undefined;
            transition(j, 'building');
            send({ type: 'reset' });
            consoleView.clear();
            await saveEdits();
            const args = project.flags(choice, kernels, withDebug);
            const built = await native.beforeLaunch(tasks, native.buildTask(vscode, folder, args), token);
            if (!built || token.isCancellationRequested || job !== j) {
                finish(j);
                return undefined;
            }
            j.file = await project.program(root, args);
            transition(j, 'loading');
            if (withDebug || choice.target === 'fpga')
                j.gdb = await project.findGDB(choice.target, config().get('riscvGDB'), root);
            if (token.isCancellationRequested || job !== j) {
                finish(j);
                return undefined;
            }
            j.cancelSub = token.onCancellationRequested(() => finish(j));
            if (choice.target === 'fpga') {
                await prepareBoard(j);
                if (job !== j || token.isCancellationRequested) {
                    finish(j);
                    return undefined;
                }
                transition(j, 'loading');
            }
            let result;
            if (withDebug) {
                // VS Code opens Run and Debug on a breakpoint by default.
                // Set only the project workspace, never the global preference.
                const debugSettings = workspace.getConfiguration('debug');
                if (debugSettings.get('openDebug') !== 'neverOpen') {
                    try {
                        await debugSettings.update(
                            'openDebug',
                            'neverOpen',
                            vscode.ConfigurationTarget.Workspace,
                        );
                    } catch (e) {
                        log.appendLine('Could not keep the current sidebar open. ' + e.message);
                    }
                    if (job !== j || token.isCancellationRequested) {
                        finish(j);
                        return undefined;
                    }
                }
                if (choice.target === 'fpga' && port) await openSerial(j, port);
                if (choice.target === 'pc-sim' && process.platform === 'linux') {
                    j.endpoint = await openSerial(j, j.file);
                    if (!/^\/dev\/pts\/\d+$/.test(j.endpoint)) throw Error('Invalid PC Sim terminal.');
                }
                if (choice.target === 'verilator') {
                    j.endpoint = await openSerial(j, j.file);
                    if (!/^127\.0\.0\.1:\d+$/.test(j.endpoint)) throw Error('Invalid simulator endpoint.');
                }
                if (choice.target === 'fpga' && job === j) beginDownload(j);
                result = project.debugConfig(
                    choice,
                    root,
                    j.file,
                    j.gdb,
                    j.endpoint,
                    path.join(context.extensionPath, 'zta_panel.py'),
                    j.mirror?.file,
                    j.reset,
                );
            } else result = { ...native.profile, noDebug: true };
            if (job !== j || token.isCancellationRequested) {
                finish(j);
                return undefined;
            }
            if (withDebug && remote) j.entry = breakOnMain(vscode);
            // If VS Code aborts before creating an adapter, reclaim the
            // simulator. Actual FPGA downloads are never on this timer.
            j.startTimer = setTimeout(() => {
                if (!j.session) finish(j);
            }, 60000);
            return { ...result, ztaSession: j.token };
        } catch (e) {
            if (j) finish(j);
            if (!token.isCancellationRequested) ui.showErrorMessage(e.message);
            return undefined;
        }
    }
    const configs = async (scope) => {
        try {
            await requireProject(scope);
            return [{ ...native.profile }];
        } catch {
            return [];
        }
    };
    register(
        debug.registerDebugConfigurationProvider('ztachip', {
            provideDebugConfigurations: configs,
            resolveDebugConfiguration: resolve,
        }),
    );
    register(
        debug.registerDebugConfigurationProvider(
            'ztachip',
            { provideDebugConfigurations: configs },
            vscode.DebugConfigurationProviderTriggerKind.Dynamic,
        ),
    );
    function attach(j, session) {
        j.session = session;
        clearTimeout(j.startTimer);
        j.cancelSub?.dispose();
        // startDebugging can await the whole transfer. Once there is a session
        // the user can stop it, even while the original click is still pending.
        if (panelAction === 'debug' || panelAction === 'run') panelAction = undefined;
    }
    register(
        debug.registerDebugAdapterDescriptorFactory('ztachip', {
            createDebugAdapterDescriptor(session) {
                const j = job;
                if (!j || j.debug || session.configuration.ztaSession !== j.token)
                    throw Error('Run the ZTACHIP launch configuration again.');
                attach(j, session);
                render();
                const toggle =
                    j.choice.target === 'verilator'
                        ? async (paused) => {
                              const stopped = await j.serial.setPaused(paused);
                              j.paused = stopped;
                              transition(j, stopped ? 'paused' : 'running');
                              return stopped;
                          }
                        : undefined;
                j.adapter = new native.RunAdapter(
                    vscode,
                    () => freeRun(j),
                    () => finish(j),
                    toggle,
                );
                return new vscode.DebugAdapterInlineImplementation(j.adapter);
            },
        }),
    );

    function resumed(j) {
        ++j.seq;
        j.paused = false;
        j.trace = j.frame = undefined;
        transition(j, 'running');
    }
    async function paused(j, body) {
        const seq = ++j.seq;
        const valid = () => job === j && j.paused && j.seq === seq && !j.cancel;
        j.paused = true;
        j.trace = j.issue = undefined;
        j.stopBody = body;
        const hit =
            /breakpoint/i.test(body.reason || '') ||
            body.hitBreakpointIds?.length ||
            /hit breakpoint/i.test(body.text || '');
        const reason = hit ? 'breakpoint' : 'paused';
        j.frame = { source: body.source?.name, line: body.line };
        transition(j, reason);
        if (!j.remote) return;
        try {
            const { stackFrames } = await j.session.customRequest('stackTrace', {
                threadId: body.threadId,
                startFrame: 0,
                levels: 1,
            });
            if (!valid()) return;
            const frame = stackFrames[0];
            if (!frame) throw Error('No frame was reported for this stop.');
            j.entry?.onFrame(frame);
            j.frame = {
                id: frame.id,
                name: frame.name,
                source: frame.source?.name,
                path: frame.source?.path,
                line: frame.line,
            };
            if (!(await project.waitIdle(j.session, frame.id, valid)) || !valid()) return;
            let trace;
            try {
                trace = await project.inspect(j.session, frame.id, 'snapshot');
            } catch (e) {
                trace = { note: 'Could not read activity. ' + e.message };
            }
            if (!valid()) return;
            j.trace = trace;
        } catch (e) {
            if (!valid()) return;
            j.issue = e.message;
            transition(j, reason);
            return;
        }
        if (!valid()) return;
        lastTrace = j.trace;
        lastFrame = j.frame;
        transition(j, reason);
    }
    register(
        debug.registerDebugAdapterTrackerFactory('cppdbg', {
            createDebugAdapterTracker(session) {
                const j = job;
                if (!j?.debug || session.configuration.ztaSession !== j.token) return;
                attach(j, session);
                render();
                return {
                    onDidSendMessage(m) {
                        if (job !== j) return;
                        // The adapter may report a failed launch before its
                        // process exits. Stop mirroring and clear Loading now.
                        if (phase === 'loading' && (
                            (m.type === 'response' && m.command === 'launch' && m.success === false) ||
                            (m.type === 'event' && m.event === 'terminated')
                        )) {
                            finish(j);
                            return;
                        }
                        if (m.type !== 'event') return;
                        if (m.event === 'continued' || (m.event === 'process' && !j.remote && !j.paused))
                            resumed(j);
                        if (m.event === 'stopped') {
                            // VS Code forwards this message to the editor after the tracker returns.
                            if (j.remote) normalizeBreakpointStop(m.body);
                            void paused(j, m.body || {});
                        }
                    },
                    onWillReceiveMessage(m) {
                        if (
                            job === j &&
                            j.paused &&
                            m.type === 'request' &&
                            [
                                'continue',
                                'next',
                                'stepIn',
                                'stepOut',
                                'stepBack',
                                'restart',
                                'terminate',
                                'disconnect',
                            ].includes(m.command)
                        )
                            resumed(j);
                    },
                    onError() {
                        finish(j);
                    },
                    onExit() {
                        finish(j);
                    },
                };
            },
        }),
    );
    register(
        debug.onDidTerminateDebugSession((s) => {
            if (job?.session && job.session.id === s.id) finish(job);
        }),
    );

    // Panel actions always launch this project's configuration, even when
    // another C++ configuration or debug session is selected in VS Code.
    async function executePanelAction(action) {
        if (panelAction || builds.running || !selection) return;
        const current = job;
        if (action === 'continue' || action === 'break') {
            if (!current?.debug || !current.session) return;
            const resume = action === 'continue';
            if (resume ? !current.paused : current.paused || phase !== 'running') return;
            if (debug.activeDebugSession?.id !== current.session.id)
                throw Error('Select your ZTACHIP session in the VS Code debug toolbar first.');
            panelAction = action;
            render();
            try {
                // VS Code updates the source highlight, threads and call stack.
                await commands.executeCommand('workbench.action.debug.' + (resume ? 'continue' : 'pause'));
            } finally {
                panelAction = undefined;
                render();
            }
            return;
        }
        const ending = action === 'stop' || action === 'restart';
        if (ending ? !current?.session : current) return;
        const scope = folder;
        const noDebug = ending ? !current.debug : action === 'run';
        panelAction = action;
        render();
        try {
            if (ending) {
                await native.stopSession(debug, current.session);
                if (action === 'stop' || job || folder !== scope) return;
            }
            // Use the same resolver, save, Make, and GDB setup as F5.
            await debug.startDebugging(scope, { ...native.profile, noDebug }, { noDebug });
        } finally {
            if (panelAction === action) panelAction = undefined;
            render();
        }
    }

    async function prepareModels(m) {
        await requireProject();
        if (job || builds.running || panelAction) return;
        const scope = folder;
        panelAction = m.type === 'generate' ? 'model' : 'browseTftp';
        try {
            if (m.type === 'browseTftp') {
                const paths = await ui.showOpenDialog({
                    title: 'Choose TFTP folder', canSelectFolders: true, canSelectFiles: false,
                    canSelectMany: false, openLabel: 'Use folder',
                });
                if (paths?.length) await state.update('tftpDir', paths[0].fsPath);
            } else {
                render();
                if (m.value !== undefined) await state.update('tftpDir', models.tftpFolder(m.value));
                await models.generate(vscode, scope, m.model, m.value);
            }
        } finally {
            panelAction = undefined;
            render();
        }
    }

    async function message(id, m) {
        if (id === projectView) {
            if (m.type === 'build' || m.type === 'rebuild') return runBuild(m.type);
            if (['debug', 'run', 'continue', 'break', 'stop', 'restart'].includes(m.type))
                return executePanelAction(m.type);
            if (m.type === 'choose') return choose(m.field, m.value);
            if (m.type === 'modelFolder' && typeof m.value === 'string' && !panelAction)
                return state.update('tftpDir', m.value);
            if (m.type === 'listModels') {
                const view = views.get(id);
                const reply = { type: 'modelList', request: m.request };
                try {
                    await requireProject();
                    reply.names = await models.listModels(folder);
                } catch (err) {
                    reply.error = err.message;
                }
                if (view === views.get(id)) return view.panel.webview.postMessage(reply);
                return;
            }
            if (m.type === 'generate' || m.type === 'browseTftp') return prepareModels(m);
            if (m.type === 'jtag' && selection?.target === 'fpga') {
                if (m.field === 'log') {
                    const file = jtag.logPath(boardSettings());
                    if (!fs.existsSync(file)) return ui.showInformationMessage('No local OpenOCD log yet.');
                    return ui.showTextDocument(await workspace.openTextDocument(Uri.file(file)));
                }
                return configureBoard(m);
            }
            if (m.type === 'folder') return commands.executeCommand('vscode.openFolder');
            return;
        }
        if (!gdbSession || !job.remote) return;
        if (id === riscvView) {
            if (!m.stopId || m.stopId !== stopId()) return;
            if (m.type === 'ddr' && host.selector(m.expr)) {
                pendingDDR = { type: 'ddr', stopId: m.stopId, address: m.expr };
                await commands.executeCommand(memoryView + '.focus');
                offerDDR();
            } else if (m.type === 'host') {
                const entry = views.get(id);
                const reply = { type: 'host', id: m.id, stopId: m.stopId };
                try {
                    reply.data = await project.inspect(job.session, job.frame.id, host.command(m));
                } catch (e) {
                    reply.error = e.message;
                }
                if (m.stopId === stopId() && views.get(id) === entry && entry.panel.visible)
                    void entry.panel.webview.postMessage(reply);
            }
            return;
        }
        if (id === activityView && m.type === 'source') return source(m.key);
        if (id === memoryView && ['grid', 'memory', 'catalog'].includes(m.type)) return inspector.receive(m);
        if (m.type === 'retry' && job.paused && job.issue) await paused(job, job.stopBody);
    }
    function configureWebview(panel, filename, receive) {
        const base = Uri.joinPath(context.extensionUri, 'media'),
            web = panel.webview;
        web.options = { enableScripts: true, localResourceRoots: [base] };
        web.onDidReceiveMessage(safe(receive));
        web.html = fs
            .readFileSync(path.join(base.fsPath, filename), 'utf8')
            .replaceAll('@@nonce@@', randomBytes(18).toString('hex'))
            .replaceAll('@@source@@', web.cspSource)
            .replaceAll('@@media@@', web.asWebviewUri(base).toString());
    }
    function registerView(id, filename) {
        const provider = {
            resolveWebviewView(panel) {
                const entry = { panel, ready: false };
                views.set(id, entry);
                function visible() {
                    if (views.get(id) !== entry || !entry.ready) return;
                    if (panel.visible) {
                        render();
                        if ((id === memoryView || id === activityView) && gdbSession) {
                            if (id === activityView && !job.paused && lastTrace)
                                void panel.webview.postMessage({
                                    type: 'previous',
                                    trace: lastTrace,
                                    frame: lastFrame,
                                });
                            inspector.publish();
                        }
                    }
                    void panel.webview.postMessage({ type: 'visible', value: panel.visible });
                    if (id === memoryView) offerDDR();
                }
                panel.onDidDispose(() => {
                    if (views.get(id) === entry) views.delete(id);
                });
                panel.onDidChangeVisibility(visible);
                configureWebview(panel, filename, (m) => {
                    if (views.get(id) !== entry || !m) return;
                    if (m.type === 'ready') {
                        entry.ready = true;
                        visible();
                    } else if (entry.ready && panel.visible) return message(id, m);
                });
                if (id === projectView && !job && !selection) void refresh();
            },
        };
        register(
            ui.registerWebviewViewProvider(id, provider, {
                webviewOptions: { retainContextWhenHidden: true },
            }),
        );
    }
    registerView(projectView, 'view.html');
    registerView(memoryView, 'memory.html');
    registerView(riscvView, 'riscv.html');
    registerView(activityView, 'activity.html');
    async function runBuild(action) {
        await requireProject();
        if (job || builds.running) throw Error('Stop the current session or build before building.');
        await saveEdits();
        await tasks.executeTask(await taskFor(undefined, action));
    }
    const actions = {
        build: () => runBuild('build'),
        rebuild: () => runBuild('rebuild'),
        // Delegate to the same native command as F5 so VS Code honors the
        // selected launch configuration, debugger toolbar and source focus.
        startDebugging: () => commands.executeCommand('workbench.action.debug.start'),
        selectSerialPort,
        openSerial: () => serialActive && commands.executeCommand('ztachip.serial.focus'),
        pasteMicroPython,
        open: () => commands.executeCommand(projectView + '.focus'),
        refresh,
        setup: setupWorkspace,
        inspector: () => gdbSession && commands.executeCommand(memoryView + '.focus'),
        riscv: () => gdbSession && commands.executeCommand(riscvView + '.focus'),
        activity: () => gdbSession && commands.executeCommand(activityView + '.focus'),
        help: () =>
            commands.executeCommand(
                'markdown.showPreview',
                Uri.joinPath(
                    context.extensionUri,
                    fs.existsSync(path.join(context.extensionPath, 'readme.md')) ? 'readme.md' : 'README.md',
                ),
            ),
    };
    for (const [name, fn] of Object.entries(actions))
        register(commands.registerCommand('ztachip.' + name, safe(fn)));
    register(
        workspace.onDidChangeWorkspaceFolders(() => {
            if (!job) void native.setupDefaults(workspace, log).then(refresh);
        }),
    );
    register({
        dispose() {
            if (job) finish(job);
        },
    });
    void commands.executeCommand('setContext', 'ztachip.workspace', !!native.projectFolder(workspace));
    return native.setupDefaults(workspace, log).then(refresh);
}
module.exports = { activate };
