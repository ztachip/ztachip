// SPDX-License-Identifier: Apache-2.0
'use strict';
const fs = require('node:fs');
const path = require('node:path');
const { inspect } = require('./project');
const host = require('./host');

// Build the list from linked symbols. Source text is only a hint about which
// object to preselect. The most recent accelerator operation can precede the PC.
async function catalog(root, frame, choice, trace, info) {
    const objects = new Map();
    for (const [key, kind, base, threads, lanes, dims] of info.items) {
        const [id, name] = key.split('::');
        const [module, object] = id.split('!');
        if (!objects.has(id)) objects.set(id, { id, module, object, fields: [] });
        objects.get(id).fields.push({ key, name, kind, base, threads, lanes, dims });
    }
    // The standalone runner can link support code and other apps. Scope by
    // the test folder, not by filename (simple owns vector_add, llm owns
    // both llm and vlm). In applications the frame only ranks suggestions.
    const standalone = choice.mode === 'standalone-kernel';
    const fixed = standalone && choice.kernel !== 'all' ? choice.kernel : undefined;
    const frameApp = /(?:^|[/\\])apps[/\\](\w+)[/\\]/.exec(frame.path || '')?.[1];
    const hint = fixed || (standalone && info.test) || frameApp;
    const modules = new Map();
    const apps = path.join(root, 'SW', 'apps');
    const dirs = await fs.promises.readdir(apps, { withFileTypes: true }).catch(() => []);
    const owners = await Promise.all(
        dirs
            .filter((d) => d.isDirectory() && (!fixed || d.name === fixed))
            .map(async (d) => {
                const dir = path.join(apps, d.name, 'kernels');
                const files = await fs.promises.readdir(dir).catch(() => []);
                return { app: d.name, dir, files };
            }),
    );
    for (const { app, dir, files } of owners) {
        for (const file of files) {
            if (!/\.[mp]$/.test(file)) continue;
            const module = file.replace(/\.p$/, '.m');
            if (!modules.has(module) || app === hint)
                modules.set(module, { app, file: path.join(dir, module) });
        }
    }
    const pc = frame.source?.replace(/\.m\.c$/, '.m');
    const app = hint || modules.get(pc)?.app;
    if (standalone && (!app || app === 'main')) {
        return {
            objects: [],
            cores: info.cores,
            error: 'No active kernel test. Continue to a breakpoint inside a test.',
        };
    }
    const list = [...objects.values()].filter((o) => {
        o.app = modules.get(o.module)?.app;
        return !standalone || o.app === app;
    });
    if (standalone && !list.length) {
        return {
            objects: [],
            cores: info.cores,
            kernel: app,
            error: 'No linked .p objects found for ' + app + '. Check the selected build.',
        };
    }
    const names = new Set(list.map((o) => o.module));
    const recent = (trace?.rows || [])
        .map((r) => r[3])
        .filter((s) => /\.m:\d+$/.test(s))
        .reverse();
    const frameModule = names.has(pc) ? pc : undefined;
    const traceModule = recent
        .map((s) => s.split(':')[0])
        .find((m) => names.has(m) && (!app || modules.get(m)?.app === app));
    const mod = frameModule || traceModule;
    const candidates = list.filter((o) => (mod ? o.module === mod : app ? o.app === app : true));
    let selected, reason;
    if (mod && modules.has(mod)) {
        const src = await fs.promises.readFile(modules.get(mod).file, 'utf8').catch(() => '');
        const lines = src.split(/\r?\n/);
        for (const key of [info.site, ...recent]) {
            if (!key?.startsWith(mod + ':')) continue;
            const idx = Number(key.split(':')[1]) - 1;
            let body = '';
            for (let i = idx; i < lines.length && /^\s*>/.test(lines[i]); i++) {
                body += lines[i].split('//')[0];
                if (body.includes(';')) break;
            }
            const refs = new Set([...body.matchAll(/\b(\w+)::/g)].map((m) => m[1]));
            const matches = candidates.filter((o) => refs.has(o.object));
            if (matches.length === 1) {
                selected = matches[0].id;
                reason = (key === info.site ? 'Source ' : 'Recent activity ') + key;
                break;
            }
        }
    }
    if (!selected && candidates.length === 1) {
        selected = candidates[0].id;
        reason = mod || app || 'Only linked object';
    }
    const kernel = modules.get(mod)?.app || app || mod || '';
    return { objects: list, kernel, selected, reason, cores: info.cores, site: info.site };
}

function requestCommand(m, data) {
    const integer = (n, lo, hi) => Number.isInteger(n) && n >= lo && n <= hi;
    if (
        m.type === 'memory' &&
        ['ddr', 'scratch'].includes(m.space) &&
        typeof m.address === 'string' &&
        (m.space === 'ddr'
            ? host.selector(m.address) || /^(?:0[xX][\da-fA-F]{1,8}|\d{1,10})$/.test(m.address)
            : /^[&\w.@\[\]>-]{1,128}$/.test(m.address)) &&
        integer(m.count, 1, 256)
    )
        return 'memory ' + m.space + ' ' + m.address + ' ' + m.count;
    if (m.type === 'grid' && typeof m.key === 'string' && /^[\w.-]+\.m!\w+::\w+$/.test(m.key)) {
        const f = data?.objects.find((o) => o.id === m.key.split('::')[0])?.fields.find((f) => f.key === m.key);
        if (
            f &&
            integer(m.vm, 0, 1) &&
            integer(m.core, 0, Math.min(31, (data?.cores || 32) - 1)) &&
            integer(m.thread, 0, f.threads - 1) &&
            integer(m.first, 0, 2047) &&
            integer(m.count, 1, f.kind === 'xreg' ? 8 : 64)
        )
            return ['grid', m.vm, m.core, m.thread, m.key, m.first, m.count].join(' ');
    }
    throw Error('Check the address or register selection.');
}

// Both debug panels use the same snapshot. Invalidate reads
// on every change of frame, including changes while the panel is hidden.
function createInspector(send) {
    let current,
        epoch = 0,
        state = 'Inactive',
        pendingStop;
    function publish() {
        if (!current) return send({ type: 'inactive', state, epoch, pendingStop });
        send({
            type: 'stop',
            epoch,
            frame: current.frame,
            trace: current.trace,
            phase: current.phase,
            target: current.job.choice.target,
        });
        load();
    }
    async function load() {
        const c = current;
        if (!c || c.pending) return;
        if (!c.data) {
            c.pending = true;
            try {
                const info = await inspect(c.job.session, c.frame.id, 'objects');
                if (current !== c) return;
                c.data = await catalog(c.job.root, c.frame, c.job.choice, c.trace, info);
            } catch (err) {
                c.data = { objects: [], error: err.message };
            } finally {
                c.pending = false;
            }
        }
        if (current === c) send({ type: 'catalog', epoch, data: c.data });
    }
    async function receive(m) {
        if (m.epoch !== epoch) return;
        const c = current;
        if (!c) return;
        if (m.type === 'catalog') {
            load();
            return;
        }
        if (!Number.isSafeInteger(m.id)) return;
        const reply = { type: 'result', id: m.id, epoch };
        try {
            const cmd = requestCommand(m, c.data);
            reply.value = await inspect(c.job.session, c.frame.id, cmd);
        } catch (e) {
            reply.error = e.message;
        }
        if (c === current) send(reply);
    }
    function sync(job, phase) {
        const remote = job?.debug && job.remote && !job.cancel;
        const stopped = remote && job.paused && ['paused', 'breakpoint'].includes(phase);
        const active = stopped && job.frame?.id !== undefined && job.trace;
        if (active && current?.job === job && current.seq === job.seq) return;
        const next = stopped
            ? phase === 'breakpoint'
                ? 'Breakpoint hit'
                : 'Paused'
            : !remote
              ? 'Inactive'
              : { running: 'Running', pausing: 'Pausing…', continuing: 'Continuing…', loading: 'Loading…' }[
                    phase
                ] || 'Connecting…';
        if (
            !active &&
            !current &&
            next === state &&
            (!stopped || (pendingStop?.seq === job.seq && pendingStop.issue === job.issue))
        )
            return;
        pendingStop = stopped && !active ? { seq: job.seq, issue: job.issue } : undefined;
        current = undefined;
        state = next;
        epoch++;
        if (active) current = { job, seq: job.seq, frame: job.frame, trace: job.trace, phase };
        publish();
    }
    return {
        sync,
        publish,
        receive,
        dispose() {
            current = undefined;
            epoch++;
        },
    };
}
module.exports = { createInspector, catalog, requestCommand };
