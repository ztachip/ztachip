// SPDX-License-Identifier: Apache-2.0
'use strict';
function createSheet($, el, send) {
    const grid = $('grid');
    const groups = [
        ['private', 'Private'],
        ['shared', 'Shared'],
        ['int', 'Integer'],
        ['ptr', 'Pointer'],
        ['xreg', 'X reg'],
    ];
    const group = (f) => (f.kind === 'uint' ? 'int' : f.kind);
    const savedMemory = new Map(),
        cache = new Map(),
        pending = new Map();
    const memory = {
        ddr: { address: '', fmt: 'x32', count: '32' },
        scratch: { address: '0', fmt: 'x32', count: '32' },
    };
    let epoch = -1,
        active = false,
        space = 'pcore',
        catalog,
        dump,
        revision = 0,
        sequence = 0,
        manual,
        visible = false;
    let firstVisible = -1,
        rows = [],
        body,
        table,
        columns,
        queued = new Map(),
        reading = false;
    const post = (type, m) => send(type, { ...m, epoch });
    const empty = (msg) => grid.replaceChildren(el('div', msg, 'empty'));
    function options(select, labels, value) {
        select.replaceChildren(...labels.map(([v, text]) => new Option(text, v)));
        select.value = String(value);
        if (select.selectedIndex < 0) select.selectedIndex = 0;
    }
    function numbers(select, n, value) {
        options(select, [...Array.from({ length: n }, (_, i) => [i, i]), ['all', 'All']], value ?? 0);
    }
    const object = () => catalog?.objects.find((o) => o.id === $('object').value);
    function read(type, m) {
        if (!active) return Promise.reject(Error('Target running.'));
        const id = ++sequence;
        return new Promise((resolve, reject) => {
            pending.set(id, { resolve, reject });
            post(type, { ...m, id });
        });
    }

    function clearRows() {
        revision++;
        rows = [];
        firstVisible = -1;
        queued.clear();
        body = undefined;
        grid.replaceChildren();
    }
    function invalidate() {
        revision++;
        active = false;
        queued.clear();
        for (const p of pending.values()) p.reject(Error('Stop changed.'));
        pending.clear();
    }
    function cell(row, s, label, detail) {
        const td = el('td', s, 'value');
        td.title = label + ' · ' + detail;
        td.onclick = () => {
            grid.querySelector('.chosen')?.classList.remove('chosen');
            td.classList.add('chosen');
        };
        row.append(td);
    }
    function formatted(val, f) {
        const bits = f.kind === 'xreg' ? 32 : ['uint', 'int', 'ptr'].includes(f.kind) ? 13 : 16;
        const x = '0x' + hex(val, bits === 32 ? 8 : 4);
        const signed = val >= 2 ** (bits - 1) ? val - 2 ** bits : val;
        const pointer =
            f.kind === 'ptr'
                ? (val & 4096 ? 'shared' : 'private') + ' element ' + (val & 4095) * f.lanes
                : '';
        const text = pointer ? x : f.kind === 'uint' ? val : signed;
        return {
            text,
            detail: pointer ? x + ' · ' + pointer : x + ' · ' + signed + ' signed · ' + val + ' unsigned',
            pointer,
        };
    }
    function indices(f, start) {
        const dims = f.dims.slice();
        if (f.lanes > 1) dims.push(f.lanes);
        let suffix = '';
        for (let i = dims.length - 1; i >= 0; i--) {
            suffix = '[' + (start % dims[i]) + ']' + suffix;
            start = Math.floor(start / dims[i]);
        }
        return suffix;
    }
    const range = (v, n) => (v === 'all' ? Array.from({ length: n }, (_, i) => i) : [+v]);

    function chooseKind() {
        const o = object(),
            kinds = new Set((o?.fields || []).map(group));
        options(
            $('kind'),
            groups.filter(([key]) => kinds.has(key)),
            $('kind').value,
        );
        const threads = Math.max(
            1,
            ...(o?.fields || []).filter((f) => f.kind === 'private').map((f) => f.threads),
        );
        numbers($('thread'), threads, $('thread').value || 0);
        $('object').title = o ? o.module.replace(/\.m$/, '.p') + ' · ' + o.object : 'Linked .p objects';
        $('thread').parentElement.hidden = $('kind').value !== 'private';
    }
    function setCatalog(d) {
        catalog = d;
        const objects = $('object');
        objects.disabled = !d.objects.length;
        const groups = new Map();
        objects.replaceChildren();
        for (const o of d.objects) {
            const name = (o.app ? o.app + ' / ' : '') + o.module.replace(/\.m$/, '.p');
            if (!groups.has(name)) {
                const module = el('optgroup');
                module.label = name;
                groups.set(name, module);
                objects.append(module);
            }
            groups.get(name).append(new Option(o.object, o.id));
        }
        if (manual && !d.objects.some((o) => o.id === manual)) manual = undefined;
        const chosen = manual || d.selected || d.objects.find((o) => o.app === d.kernel)?.id;
        if (chosen) objects.value = chosen;
        numbers($('core'), d.cores || 1, $('core').value || 0);
        chooseKind();
        if (space === 'pcore') renderGrid();
    }
    function resetScroll() {
        grid.scrollTop = grid.scrollLeft = 0;
    }
    function renderGrid() {
        clearRows();
        resetScroll();
        const o = object();
        if (!o)
            return empty(
                catalog?.error ||
                    (catalog
                        ? 'No linked .p objects.'
                        : active
                          ? 'Reading symbols…'
                          : 'Pause the FPGA or HW simulator to inspect values.'),
            );
        const kind = $('kind').value,
            core = $('core').value,
            thread = $('thread').value;
        const fields = o.fields.filter((f) => group(f) === kind);
        const showThread = kind !== 'shared' && (kind !== 'private' || thread === 'all');
        columns = 1;
        // The row model is cheap. Only the visible slice gets DOM cells or GDB requests.
        for (const c of range(core, catalog.cores || 1)) {
            const n = Math.max(1, ...fields.map((f) => f.threads));
            for (const t of kind === 'shared' ? [0] : range(kind === 'private' ? thread : 'all', n)) {
                for (const f of fields) {
                    if (t >= f.threads) continue;
                    const count = ['int', 'ptr'].includes(kind) ? 1 : f.dims.reduce((a, b) => a * b, f.lanes);
                    const width = Math.min(8, count);
                    columns = Math.max(columns, width);
                    const prefix = (core === 'all' ? 'C' + c + ' ' : '') + (showThread ? 'T' + t + ' ' : '');
                    for (let first = 0; first < count; first += 8) {
                        const len = Math.min(count - first, 8);
                        const suffix = count > 8 ? indices(f, first) : '';
                        const label =
                            prefix + f.name + (f.lanes === 8 ? suffix.replace(/\[0\]$/, '') : suffix);
                        const args = {
                            key: f.key,
                            vm: +$('hart').value,
                            core: c,
                            thread: t,
                            first,
                            count: len,
                        };
                        rows.push({ label, args, f, key: JSON.stringify(args) });
                    }
                }
            }
        }
        if (!rows.length) return empty('No variables at this selection.');
        table = el('table');
        const head = el('tr', null, 'columnHead');
        head.append(el('th', 'Variable'));
        for (let i = 0; i < columns; i++) head.append(el('th', columns === 1 ? 'Value' : i));
        const top = el('thead');
        top.append(head);
        body = el('tbody');
        table.append(top, body);
        grid.append(table);
        renderSlice();
    }
    function paint(tr, row, value) {
        while (tr.children.length > 1) tr.lastChild.remove();
        if (!Array.isArray(value)) {
            const td = el('td', value?.error || (!active ? 'Not captured' : '…'));
            td.colSpan = columns;
            tr.append(td);
            return;
        }
        value.forEach((v, j) => {
            const q = formatted(v, row.f);
            cell(tr, q.text, row.f.name + indices(row.f, row.args.first + j), q.detail);
        });
        if (value.length < columns) {
            const td = el('td');
            td.colSpan = columns - value.length;
            tr.append(td);
        }
    }
    async function pump() {
        if (reading || !visible || !active) return;
        reading = true;
        try {
            while (visible && active && queued.size) {
                const [key, { row }] = queued.entries().next().value;
                const at = epoch;
                let value;
                try {
                    value = await read('grid', row.args);
                } catch (e) {
                    value = { error: e.message };
                }
                if (!active || at !== epoch) continue;
                cache.set(key, value);
                const now = queued.get(key);
                if (now) paint(now.tr, row, value);
                queued.delete(key);
                if (value.error && /busy|timed out|another PCORE|no fresh|halt/i.test(value.error)) {
                    queued.clear();
                    break;
                }
            }
        } finally {
            reading = false;
        }
    }
    function renderSlice() {
        if (!visible || !body || space !== 'pcore') return;
        const first = Math.max(0, Math.floor(grid.scrollTop / 24) - 2);
        const end = Math.min(first + Math.ceil(grid.clientHeight / 24) + 5, rows.length);
        const signature = first + '-' + end;
        if (signature === firstVisible) {
            pump();
            return;
        }
        firstVisible = signature;
        const fragment = document.createDocumentFragment();
        function gap(n) {
            if (!n) return;
            const tr = el('tr'),
                td = el('td', null, 'blank');
            td.colSpan = columns;
            td.style.height = n * 24 + 'px';
            tr.append(td);
            fragment.append(tr);
        }
        queued.clear();
        gap(first);
        for (const row of rows.slice(first, end)) {
            const tr = el('tr', null, 'values'),
                label = el('th', row.label);
            label.title = row.f.key;
            tr.append(label);
            paint(tr, row, cache.get(row.key));
            if (active && !cache.has(row.key)) queued.set(row.key, { row, tr });
            fragment.append(tr);
        }
        gap(rows.length - end);
        body.replaceChildren(fragment);
        pump();
    }
    grid.addEventListener('scroll', renderSlice);
    new ResizeObserver(renderSlice).observe(grid);
    const hex = (n, width) => n.toString(16).padStart(width, '0');
    const valueWidth = () => Number($('fmt').value.match(/\d+/)[0]) / 8;
    function requestedBytes() {
        const count = $('count');
        const bytes = count.validity.valid ? count.valueAsNumber * valueWidth() : 0;
        $('byteCount').textContent = bytes ? bytes + (bytes === 1 ? ' byte' : ' bytes') : '1–4096';
        return bytes;
    }
    function displayMemory() {
        const bytes = requestedBytes();
        if (!dump) return;
        if (!bytes) return empty('Enter a count from 1 to 4096.');
        if (dump.expression !== $('addr').value.trim() || dump.data.length < bytes)
            return empty('Press Enter or Read to fetch the new range.');
        grid.replaceChildren();

        const fmt = $('fmt').value;
        const width = valueWidth();
        const data = new Uint8Array(dump.data.slice(0, bytes)),
            v = new DataView(data.buffer);
        const columns = Math.min(16 / width, 8);
        const stride = columns * width;
        const table = el('table', null, 'dump');
        const head = el('tr', null, 'columnHead');
        // The probe uses physical addresses. Show Scratch in the byte offsets the user entered.
        const base = dump.address - (space === 'scratch' ? dump.low : 0);
        head.append(el('th', space === 'scratch' ? 'Offset' : 'Address'));
        for (let i = 0; i < columns; i++) head.append(el('th', '+' + hex(i * width, 2)));
        table.append(head);
        for (let start = 0; start < data.length; start += stride) {
            const tr = el('tr', null, 'values'),
                addr = base + start;
            tr.append(el('th', '0x' + hex(addr, 8)));
            for (let j = start; j < start + stride && j < data.length; j += width) {
                const name = '0x' + hex(base + j, 8);
                if (j + width > data.length) {
                    tr.append(el('td', '—'));
                    break;
                }
                const n = v['getUint' + width * 8](j, true);
                const x = hex(n, width * 2);
                let value;
                if (fmt.startsWith('x')) value = x;
                else if (fmt.startsWith('i')) value = v['getInt' + width * 8](j, true);
                else if (fmt.startsWith('u')) value = n;
                else {
                    const temp = new DataView(new ArrayBuffer(4));
                    temp.setUint32(0, n << 16, true);
                    const exp = (n >> 10) & 31,
                        frac = n & 1023;
                    const fp =
                        fmt === 'fp32'
                            ? v.getFloat32(j, true)
                            : fmt === 'bf16'
                              ? temp.getFloat32(0, true)
                              : (n & 32768 ? -1 : 1) *
                                (exp === 31
                                    ? frac
                                        ? NaN
                                        : Infinity
                                    : exp
                                      ? (1 + frac / 1024) * 2 ** (exp - 15)
                                      : frac * 2 ** -24);
                    value = Number(fp.toPrecision(8));
                }
                cell(tr, value, name, '0x' + x + ' · ' + value);
            }
            table.append(tr);
        }
        grid.append(table);
    }
    async function fetchMemory(requested = false) {
        clearRows();
        resetScroll();
        dump = undefined;
        const address = $('addr').value.trim();
        const bytes = requestedBytes();
        if (!bytes) return empty('Enter a count from 1 to 4096.');
        if (!active || !visible || (space === 'ddr' && !requested)) {
            const old = savedMemory.get(space);
            if (old && old.expression === address) {
                dump = old;
                displayMemory();
            } else if (!active) empty('Pause GDB to read this address.');
            else if (space === 'ddr') empty('Enter a DDR address or variable and press Enter or Read.');
            else empty('Reading memory…');
            return;
        }
        if (!address) return empty('Enter a byte address or variable name.');
        const rev = revision;
        empty('Reading memory…');
        try {
            // Resolve the symbol once. Continue in bounded, consecutive pages
            // so a resume or a change of address can interrupt a long read.
            let base;
            const data = [];
            while (data.length < bytes) {
                const count = Math.min(256, bytes - data.length);
                const next = data.length ? '0x' + (base.address + data.length).toString(16) : address;
                const page = await read('memory', { space, address: next, count });
                if (rev !== revision || !active || !visible) return;
                base ??= page;
                if (base.address + bytes > base.high)
                    throw Error('Only ' + (base.high - base.address) + ' bytes remain at this address.');
                if (page.address !== base.address + data.length || page.data.length !== count)
                    throw Error('Incomplete memory read. Check the address and count.');
                data.push(...page.data);
                if (data.length < bytes) empty('Reading ' + data.length + ' of ' + bytes + ' bytes…');
            }
            dump = { ...base, data, expression: address };
            savedMemory.set(space, dump);
            displayMemory();
        } catch (e) {
            if (rev === revision) empty(e.message);
        }
    }
    function switchSpace(next) {
        if (space !== 'pcore')
            memory[space] = { address: $('addr').value, fmt: $('fmt').value, count: $('count').value };
        space = next;
        for (const b of document.querySelectorAll('[data-space]'))
            b.setAttribute('aria-pressed', b.dataset.space === space);
        $('regTools').hidden = space !== 'pcore';
        $('memTools').hidden = space === 'pcore';
        if (space === 'pcore') renderGrid();
        else {
            $('addr').value = memory[space].address;
            $('fmt').value = memory[space].fmt;
            $('count').value = memory[space].count;
            $('addr').placeholder = space === 'ddr' ? 'Host variable, &name, data.z or byte address' : 'Byte offset or field';
            $('addr').title =
                space === 'scratch'
                    ? 'Byte offset, ws->scale[0] or projection_ws@0->y2[0][0]'
                    : 'Host pointer or integer address, req->output, data.z[3], &variable or byte address';
            fetchMemory();
        }
    }
    for (const b of document.querySelectorAll('[data-space]')) b.onclick = () => switchSpace(b.dataset.space);
    $('object').onchange = () => {
        manual = $('object').value;
        chooseKind();
        renderGrid();
    };
    $('kind').onchange = () => {
        chooseKind();
        renderGrid();
    };
    for (const id of ['hart', 'core', 'thread']) $(id).onchange = renderGrid;
    function editRange() {
        revision++;
        if (!dump && active) empty('Press Enter or Read to fetch the new range.');
        // Reinterpret data already in this stop's buffer without extra GDB reads.
        displayMemory();
    }
    $('addr').oninput = $('count').oninput = $('fmt').onchange = editRange;
    $('memTools').onsubmit = (e) => {
        e.preventDefault();
        fetchMemory(true);
    };
    function handle(m) {
        if (m.type === 'ddr') {
            if (space !== 'ddr') switchSpace('ddr');
            $('addr').value = m.address;
            savedMemory.delete('ddr');
            fetchMemory(false);
            $('addr').focus();
            return;
        }
        if (m.type === 'reset') {
            invalidate();
            savedMemory.clear();
            cache.clear();
            catalog = undefined;
            dump = undefined;
            $('object').replaceChildren();
            $('object').disabled = true;
            manual = undefined;
            $('kind').replaceChildren();
            $('core').replaceChildren();
            chooseKind();
            clearRows();
            empty('Waiting for a debug stop.');
            return;
        }
        if (m.epoch < epoch) return;
        if (m.type === 'stop' || m.type === 'inactive') {
            if (epoch === m.epoch) return;
            invalidate();
            epoch = m.epoch;
            active = m.type === 'stop';
            $('read').disabled = !active;
            if (m.pendingStop) {
                // A new CPU stop may belong to another standalone test.
                // Never label the previous values with the new source frame.
                catalog = undefined;
                dump = undefined;
                $('object').replaceChildren();
                $('object').disabled = true;
                cache.clear();
                savedMemory.clear();
                clearRows();
                empty(m.pendingStop.issue ? 'Could not confirm ZTA idle.' : 'Waiting for ZTA idle…');
            } else if (active) {
                $('object').disabled = true;
                cache.clear();
                savedMemory.clear();
                catalog = undefined;
                dump = undefined;
                if (space === 'pcore') renderGrid();
                else fetchMemory();
            } else {
                firstVisible = -1;
                renderSlice();
            }
        } else if (m.epoch === epoch && active) {
            if (m.type === 'catalog' && catalog === undefined) setCatalog(m.data);
            if (m.type === 'result') {
                const p = pending.get(m.id);
                pending.delete(m.id);
                if (p) m.error ? p.reject(Error(m.error)) : p.resolve(m.value);
            }
        }
    }
    chooseKind();
    renderGrid();
    $('read').disabled = true;
    return {
        handle,
        show(v) {
            visible = v;
            if (!v) {
                if (space !== 'pcore') revision++;
                return;
            }
            if (space === 'pcore') renderSlice();
            else if (active && !dump) fetchMemory();
        },
    };
}
