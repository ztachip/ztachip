// SPDX-License-Identifier: Apache-2.0
'use strict';
const path = require('node:path');
const fs = require('node:fs/promises');

// cppdbg sometimes reports a GDB breakpoint as an exception. The editor
// chooses its exception widget from the stop reason, before we see a frame.
// Match the complete MIEngine diagnostic, never a signal or arbitrary fault.
function normalizeBreakpointStop(body) {
    if (body?.reason !== 'exception') return;
    const message = (body.text || body.description || '').trim();
    if (!/^Hit breakpoint(?: \d+(?:\.\d+)?)?(?: at 0x[0-9a-f]+)?\.?$/i.test(message)) return;
    body.reason = 'breakpoint';
    delete body.text;
    delete body.description;
}

// A raw GDB tbreak can be reported as an exception by cppdbg. Let the
// adapter bind main as a native function breakpoint during configuration.
// VS Code shares these across sessions, so only ever remove our own object.
function breakOnMain({ debug, FunctionBreakpoint }) {
    const existing = debug.breakpoints.some(
        (b) => b.functionName === 'main' && b.enabled && !b.condition && !b.hitCondition && !b.logMessage,
    );
    if (existing) return;
    const entry = new FunctionBreakpoint('main');
    debug.addBreakpoints([entry]);
    let active = true;
    function dispose() {
        if (!active) return;
        active = false;
        debug.removeBreakpoints([entry]);
    }
    return {
        onFrame(frame) {
            // An earlier breakpoint in startup code must not consume this one.
            if (/^main(?:\s*\(|$)/.test(frame.name)) dispose();
        },
        dispose,
    };
}

// Match the generator's restored comments and source label. Never place a
// breakpoint using the original line number as the generated C line number.
function sites(module, original, generated) {
    const lines = original.split(/\r?\n/);
    const code = generated.split(/\r?\n/);
    const sites = [];
    const names = (s) => [...new Set([...s.matchAll(/\b(\w+)::/g)].map((m) => m[1]))];
    const dispatch = new Map();
    for (const match of original.matchAll(/(\w+)\s*\[[^\]\n]*\]\s*=\s*\{([^{};]*)\}/g)) {
        const group = names(match[2]);
        if (group.length === 1) dispatch.set(match[1], group[0]);
    }
    for (const [index, line] of code.entries()) {
        const call = /^\s*ZTA_(\w+?)_\d+(?:_\d+)?\(\);\s*\/\/\s*([\w.-]+\.m):(\d+)\s*$/.exec(line);
        if (!call || call[2] !== module) continue;
        const first = +call[3],
            body = [];
        for (let i = first - 1; i >= 0 && i < lines.length; i++) {
            const s = lines[i].trimStart();
            if (!s.startsWith('>')) break;
            body.push(s.slice(1).trimEnd());
            if (s.split('//')[0].trimEnd().endsWith(';')) break;
        }
        if (!body.length || body.some((s, i) => code[index - body.length + i]?.trimStart() !== '// ' + s))
            continue;
        const instruction = body.map((s) => s.split('//')[0].trim()).join(' ');
        let objects = names(instruction);
        const indirect = /\bEXE\w*\s*\(\s*(\w+)\[/.exec(instruction);
        if (!objects.length && indirect && dispatch.has(indirect[1])) objects = [dispatch.get(indirect[1])];
        const action = call[1].replaceAll('_', ' ').toLowerCase();
        const detail = /\b\w+::(\w+)/.exec(instruction)?.[1] || '';
        sites.push({
            module,
            objects: objects.length ? objects : ['Module'],
            line: first,
            cLine: index + 1,
            label: action[0].toUpperCase() + action.slice(1) + (detail ? ' · ' + detail : ''),
            instruction,
        });
    }
    return sites;
}

async function discover(root, selection, onlyModule) {
    const apps = path.join(root, 'SW', 'apps'),
        result = [];
    const one = selection.mode === 'standalone-kernel' && selection.kernel !== 'all' ? selection.kernel : null;
    for (const kernel of (await fs.readdir(apps)).sort()) {
        if (one && kernel !== one && kernel !== 'main') continue;
        const dir = path.join(apps, kernel, 'kernels');
        const files = await fs.readdir(dir).catch(() => []);
        for (const mod of files.filter((f) => /^[\w.-]+\.m$/.test(f) && files.includes(f + '.c')).sort()) {
            if (onlyModule && mod !== onlyModule) continue;
            const file = path.join(dir, mod);
            const [m, c] = await Promise.all(
                [file, file + '.c'].map((f) => fs.readFile(f, 'utf8').catch(() => '')),
            );
            for (const s of sites(mod, m, c)) result.push({ ...s, kernel, file, fileC: file + '.c' });
        }
    }
    return result;
}
function createBreakpoints(vscode, emit) {
    const { debug, Uri, Location, Position, SourceBreakpoint, Range } = vscode;
    let entries = [],
        signature,
        revision = 0;
    function at(site) {
        return debug.breakpoints.filter(
            (b) => b.location?.uri.fsPath === site.fileC && b.location.range.start.line === site.cLine - 1,
        );
    }
    function publish() {
        const rows = entries.map((s, i) => {
            const b = at(s);
            return {
                id: revision + '-' + i,
                kernel: s.kernel,
                module: s.module,
                objects: s.objects,
                line: s.line,
                label: s.label,
                hint: s.instruction + '\n' + path.basename(s.fileC) + ':' + s.cLine,
                enabled: b.some((x) => x.enabled),
                disabled: b.length > 0 && !b.some((x) => x.enabled),
            };
        });
        emit({ type: 'breakpoints', rows });
    }
    const sub = debug.onDidChangeBreakpoints(publish);
    async function sync(root, choice, version, force = false) {
        if (!root || !choice) return;
        const next = [root, choice.mode, choice.kernel, choice.target, version].join('|');
        if (!force && signature === next) return;
        signature = next;
        const token = ++revision;
        entries = [];
        const result = await discover(root, choice);
        if (token === revision) {
            entries = result;
            publish();
        }
    }
    function openGenerated(site) {
        const line = site.cLine - 1;
        return vscode.window.showTextDocument(Uri.file(site.fileC), {
            selection: new Range(line, 0, line, 0),
        });
    }
    async function openLabel(root, choice, key) {
        // Resolve only from generator labels verified against the .m comments.
        // Activity is available even when the breakpoints view has never opened.
        const match = /^([\w.-]+\.m):(\d+)$/.exec(key);
        if (!match) return;
        const candidates = (await discover(root, choice, match[1])).filter((s) => s.line === +match[2]);
        if (candidates.length !== 1)
            throw Error('No unique generated call for ' + key + '. Rebuild this target and restart debugging.');
        return openGenerated(candidates[0]);
    }
    async function action(id, open) {
        const [v, n] = String(id).split('-');
        const s = entries[n];
        if (+v !== revision || !s || !Number.isInteger(+n)) return;
        if (open) return openGenerated(s);
        const existing = at(s);
        if (existing.length) {
            if (existing.some((b) => !b.enabled || b.condition || b.hitCondition || b.logMessage)) {
                vscode.window.showInformationMessage(
                    'Manage this disabled or conditional breakpoint in Run and Debug → Breakpoints.',
                );
                return;
            }
            debug.removeBreakpoints(existing);
        } else {
            debug.addBreakpoints([
                new SourceBreakpoint(new Location(Uri.file(s.fileC), new Position(s.cLine - 1, 0))),
            ]);
        }
        publish();
    }
    return { sync, action, openLabel, dispose: () => sub.dispose() };
}
module.exports = { sites, discover, createBreakpoints, breakOnMain, normalizeBreakpointStop };

// Keep the project properties fixed. The standard Run and Debug area owns
// breakpoint management and VS Code persists the actual SourceBreakpoints.
function createTree(vscode, breaks, safe, refresh) {
    const changes = new vscode.EventEmitter();
    let roots = [];
    const provider = {
        onDidChangeTreeData: changes.event,
        getChildren: (node) => (node ? node.children || [] : roots),
        getTreeItem(node) {
            const row = node.row;
            const item = new vscode.TreeItem(
                node.label,
                row ? vscode.TreeItemCollapsibleState.None : vscode.TreeItemCollapsibleState.Collapsed,
            );
            item.id = node.id;
            if (row) {
                item.tooltip = row.hint;
                item.contextValue = 'ztaSite';
                item.iconPath = new vscode.ThemeIcon(
                    row.enabled ? 'debug-breakpoint' : 'debug-breakpoint-unverified',
                    new vscode.ThemeColor(
                        row.enabled ? 'debugIcon.breakpointForeground' : 'descriptionForeground',
                    ),
                );
                item.command = {
                    title: 'Toggle kernel breakpoint',
                    command: 'ztachip.toggleSite',
                    arguments: [node],
                };
            }
            return item;
        },
    };
    const view = vscode.window.createTreeView('ztachip.kernelBreakpoints', { treeDataProvider: provider });
    const subs = [
        view,
        changes,
        view.onDidChangeVisibility((e) => {
            if (e.visible) refresh(true);
        }),
    ];
    for (const [id, open] of [
        ['toggleSite', false],
        ['openSite', true],
    ]) {
        subs.push(
            vscode.commands.registerCommand(
                'ztachip.' + id,
                safe((node) => node?.row && breaks.action(node.row.id, open)),
            ),
        );
    }
    function update(rows) {
        roots = [];
        function group(parent, id, label) {
            let g = parent.find((n) => n.id === id);
            if (!g) parent.push((g = { id, label, children: [] }));
            return g.children;
        }
        for (const row of rows) {
            const kernel = group(roots, row.kernel, row.kernel);
            for (const name of row.objects) {
                const key = [row.kernel, row.module, name].join('/');
                const branch = group(kernel, key, name + ' · ' + row.module);
                branch.push({ row, id: key + '/' + row.id, label: row.line + '  ' + row.label });
            }
        }
        changes.fire();
    }
    return {
        get visible() {
            return view.visible;
        },
        update,
        dispose() {
            for (const sub of subs) sub.dispose();
        },
    };
}
module.exports.createTree = createTree;
