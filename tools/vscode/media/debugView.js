// SPDX-License-Identifier: Apache-2.0
'use strict';
const api = acquireVsCodeApi();
const $ = (id) => document.getElementById(id);
const post = (type, extra = {}) => api.postMessage({ type, ...extra });
const text = (id, s) => {
    $(id).textContent = s || '';
};
const show = (id, yes) => {
    $(id).hidden = !yes;
};
const click = (id, fn) => {
    $(id).onclick = fn;
};
function node(name, s, cls) {
    const item = document.createElement(name);
    if (s != null) item.textContent = String(s);
    if (cls) item.className = cls;
    return item;
}
function button(label, handler, cls) {
    const b = node('button', label, cls);
    b.type = 'button';
    b.onclick = handler;
    return b;
}

const draw = $('activity') && createLog($, node, button, (key) => post('source', { key }));
const sheet = $('inspector') && createSheet($, node, post);
let state = {},
    snapshot,
    lastEpoch = -1;
function locationLabel() {
    const m = state;
    const pc = m.selection?.target === 'pc-sim';
    const frame = m.frame || snapshot?.frame;
    const where = frame?.source ? frame.source + ':' + frame.line : '';
    const message = pc
        ? 'PC Sim · Use VS Code Variables and Watch'
        : m.issue ||
          (m.waiting
              ? 'Waiting for ZTA idle…'
              : snapshot
                ? (m.paused ? 'Break · ' : 'Last stop · ') + (where || 'Snapshot')
                : m.phase === 'running'
                  ? 'Running · Pause to inspect'
                  : 'Waiting for GDB…');
    text('location', message);
    $('location').title = message;
    show('retry', !!m.issue && !pc);
    const panel = $('activity') || $('inspector');
    panel.inert = pc;
    panel.setAttribute('aria-disabled', String(pc));
}
function display(trace) {
    if (!draw) return;
    draw(trace);
}
function clearSnapshot(note = 'Pause GDB to inspect accelerator activity.') {
    snapshot = undefined;
    display({ note });
    locationLabel();
}
click('retry', () => post('retry'));
window.addEventListener('message', ({ data: m }) => {
    switch (m.type) {
        case 'state':
            state = m;
            locationLabel();
            return;
        case 'visible':
            sheet?.show(m.value);
            return;
        case 'reset':
            lastEpoch = -1;
            clearSnapshot();
            break;
        case 'previous':
            if (!snapshot) {
                snapshot = m;
                display(m.trace);
                locationLabel();
            }
            return;
        case 'stop':
            if (lastEpoch !== m.epoch) {
                lastEpoch = m.epoch;
                snapshot = m;
                display(m.trace);
                locationLabel();
            }
            break;
        case 'inactive':
            if (m.pendingStop)
                clearSnapshot(m.pendingStop.issue ? 'Could not confirm ZTA idle.' : 'Waiting for ZTA idle…');
            break;
    }
    sheet?.handle(m);
});
clearSnapshot();
post('ready');
