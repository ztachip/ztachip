// SPDX-License-Identifier: Apache-2.0
'use strict';
const api = acquireVsCodeApi();
const $ = (id) => document.getElementById(id);
const selector =
    /^&?[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*(?:(?:\.|->)[A-Za-z_]\w*|\[(?:[0-9]{1,10}|0[xX][a-fA-F0-9]{1,8})\])*$/;
const watches = (api.getState()?.watches || [])
    .filter((s) => s.length <= 128 && selector.test(s))
    .slice(0, 16);
const closed = new Set(['generated']);
const children = new Map();
let stopId,
    visible = false,
    snapshot,
    sequence = 0,
    pending;
function make(tag, text, cls) {
    const e = document.createElement(tag);
    if (text !== undefined) e.textContent = text;
    if (cls) e.className = cls;
    return e;
}
function button(text, title, click, cls) {
    const e = make('button', text, cls);
    e.type = 'button';
    e.title = title;
    e.onclick = click;
    return e;
}
function note(text = '', error = false) {
    $('note').hidden = !text;
    $('note').textContent = text;
    $('note').className = error ? 'error' : '';
}
function request(parent, first = 0) {
    if (!visible || !stopId || pending) return;
    pending = { type: 'host', stopId, id: ++sequence, watches, parent, first };
    $('refresh').disabled = true;
    note('Reading variables…');
    api.postMessage(pending);
}
function refresh() {
    pending = snapshot = undefined;
    children.clear();
    $('rows').replaceChildren();
    $('refresh').disabled = !stopId;
    note();
    request();
}
function save() {
    api.setState({ watches });
    refresh();
}
function variable(row, level, watch = false) {
    const tr = make('tr'),
        name = make('td');
    name.style.paddingLeft = 10 + level * 16 + 'px';
    name.title = row.expr;
    if (watch)
        name.append(
            button(
                '×',
                'Remove ' + row.expr,
                () => {
                    watches.splice(watches.indexOf(row.expr), 1);
                    save();
                },
                'remove',
            ),
        );
    const subtree = children.get(row.expr);
    const open = subtree && !subtree.closed;
    if (row.expand) {
        const toggle = button((open ? '▾ ' : '▸ ') + row.expr, row.expr, () => {
            if (!subtree) return request(row.expr);
            subtree.closed = !subtree.closed;
            draw();
        });
        toggle.setAttribute('aria-expanded', String(!!open));
        name.append(toggle);
    } else name.append(make('span', row.expr));
    const val = ($('hex').getAttribute('aria-pressed') === 'true' && row.hex) || row.value;
    const value = make('td', row.error || val, row.error ? 'error' : '');
    const type = make('td', row.type);
    value.title = value.textContent;
    type.title = type.textContent;
    const memory = make('td');
    if (row.ddr)
        memory.append(
            button(
                'DDR ↗',
                'Use ' + row.ddr + ' in ZTA Watch',
                () => {
                    api.postMessage({ type: 'ddr', stopId, expr: row.ddr });
                },
                'link',
            ),
        );
    tr.append(name, value, type, make('td', row.address || '—'), memory);
    $('rows').append(tr);
    if (!open) return;
    for (const child of subtree.items) variable(child, level + 1);
    if (subtree.items.length < subtree.total) {
        const more = make('tr'),
            cell = make('td');
        cell.colSpan = 5;
        cell.style.paddingLeft = 26 + level * 16 + 'px';
        cell.append(
            button(
                'Show more  (' + subtree.items.length + ' of ' + subtree.total + ')',
                'Read the next group',
                () => request(row.expr, subtree.items.length),
                'link',
            ),
        );
        more.append(cell);
        $('rows').append(more);
    }
}
function draw() {
    if (!snapshot) return;
    $('rows').replaceChildren();
    const groups = { ...snapshot, locals: [], generated: [] };
    for (const local of snapshot.locals) {
        const generated = /^zta_(start|end|step|count)\d+$/.test(local.expr);
        (generated ? groups.generated : groups.locals).push(local);
    }
    for (const [key, label] of [
        ['watches', 'Watches'],
        ['arguments', 'Arguments'],
        ['locals', 'Locals'],
        ['generated', 'Generated loop variables'],
    ]) {
        const list = groups[key];
        if (!list.length) continue;
        const tr = make('tr'),
            cell = make('td', undefined, 'group');
        cell.colSpan = 5;
        const toggle = button(
            (closed.has(key) ? '▸ ' : '▾ ') + label + '  (' + list.length + ')',
            label,
            () => {
                if (!closed.delete(key)) closed.add(key);
                draw();
            },
        );
        toggle.setAttribute('aria-expanded', String(!closed.has(key)));
        cell.append(toggle);
        tr.append(cell);
        $('rows').append(tr);
        if (!closed.has(key)) for (const row of list) variable(row, 0, key === 'watches');
    }
    note(
        snapshot.note ||
            (!$('rows').childElementCount
                ? 'No locals in this frame. Use Watch to read a global or field.'
                : ''),
    );
}
$('controls').onsubmit = (event) => {
    event.preventDefault();
    const expr = $('expr').value.trim();
    if (!expr || watches.includes(expr)) return;
    if (watches.length >= 16) return note('Remove a watch before adding another.', true);
    if (!selector.test(expr)) return note('Enter a name, a field or an array element.', true);
    watches.push(expr);
    closed.delete('watches');
    $('expr').value = '';
    save();
};
$('hex').onclick = () => {
    $('hex').setAttribute('aria-pressed', String($('hex').getAttribute('aria-pressed') !== 'true'));
    draw();
};
$('refresh').onclick = refresh;
window.addEventListener('message', ({ data: m }) => {
    if (m.type === 'visible') {
        visible = m.value;
        if (!visible) {
            pending = undefined;
            note();
        } else if (!snapshot) request();
        else $('refresh').disabled = false;
    } else if (m.type === 'state' || m.type === 'reset') {
        const frame = m.frame;
        const label = m.stopId
            ? [frame.name, frame.source && frame.source + ':' + frame.line].filter(Boolean).join('  ·  ')
            : m.waiting
              ? 'Waiting for ZTA idle…'
              : m.paused
                ? m.issue || 'Waiting for a frame…'
                : 'Pause debugging to inspect variables';
        $('frame').textContent = $('frame').title = label;
        if (stopId !== m.stopId || m.type === 'reset') {
            stopId = m.stopId;
            refresh();
        }
    } else if (m.type === 'host' && pending && stopId === m.stopId && pending.id === m.id) {
        const parent = pending.parent;
        pending = undefined;
        $('refresh').disabled = false;
        if (m.error) return note(m.error, true);
        if (parent) {
            const items = children.get(parent)?.items || [];
            children.set(parent, { items: items.concat(m.data.items), total: m.data.total });
        } else snapshot = m.data;
        draw();
    }
});
api.postMessage({ type: 'ready' });
