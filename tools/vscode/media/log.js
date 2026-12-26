// SPDX-License-Identifier: Apache-2.0
'use strict';
function createLog($, el, button, openSource) {
    const graph = $('graph'),
        plot = $('plot'),
        detail = $('detail'),
        tip = $('tooltip');
    const left = 324,
        margin = 12,
        header = 22;
    graph.style.setProperty('--left', left + 'px');
    let trace = {},
        model = timeline({}),
        zoom = 1,
        px = 1,
        selected = -1,
        part = 0,
        buttons = [];
    const unitName = (s) => s.replace('SRAM', 'Scratch');
    function usageRow(name, time, bandwidth, style) {
        const row = el('div', null, style);
        row.append(el('span', name), el('span', time, 'metric'), el('span', bandwidth, 'metric'));
        return row;
    }
    function usageSummary(lane, end) {
        const u = lane.usage;
        if (!u) return [trace.usage ? 'Busy time unavailable for this capture.' : 'Update tools/gdb/zta.py and restart debugging to see usage.'];
        const lines = [];
        if (u.bus) {
            if (!u.activeTime)
                lines.push('Update tools/gdb/zta.py and restart debugging to see active time.');
            else if (u.activeTime.high != null)
                lines.push('Time ' + lane.time + (u.bus.unknownCycles ? ' · upper estimate.' : ' · ' + u.bus.activeCycles + ' active cycles.'));
            if (u.bus.activeCycles != null && u.bus.high != null)
                lines.push('Bandwidth ' + lane.bandwidth + ' · weighted by transfer width on the ' + u.bus.bits + '-bit DP bus.');
            if (u.activeTime) lines.push('Both exclude pending time and include stalls after first data.');
            if (u.bus.unknownCycles)
                lines.push('Timing or width unknown for ' + u.bus.unknownCycles + ' busy cycles.');
        } else if (lane.unit.includes(' ')) {
            lines.push('Busy time only. Update tools/gdb/zta.py and restart debugging for bus usage.');
        }
        lines.push(u.cycles + ' of ' + end + ' cycles busy (' + u.percent.toFixed(1) + '%) over the full capture.');
        lines.push(lane.unit.startsWith('DDR')
            ? 'Both HARTs share this DDR busy signal.'
            : 'Both HARTs combined. Overlapping cycles count once.');
        return lines;
    }
    const hasSource = (item) => /^[\w.-]+\.m:\d+$/.test(item.src);
    const micro = () => $('scale').value === 'us' && trace.microseconds;
    const pos = (t) => margin + t * px + 'px';
    function time(value) {
        const cycles = value.toLocaleString('en-US') + ' cycles';
        const us = trace.microseconds?.[value];
        return us == null ? cycles : cycles + ' · ' + us.toFixed(3) + ' µs';
    }
    function widths(bar) {
        return bar.busBits ? bar.busBits + '-bit bus · ' + bar.dataBits + '-bit data' : '';
    }
    function describe(item, bar) {
        const lines = ['HART ' + item.vm + ' · ' + unitName(bar.unit)];
        if (item.transfer) lines.push(item.route);
        if (bar.busBits) lines.push(widths(bar));
        if (item.src) lines.push(item.src);
        lines.push(
            item.at == null
                ? 'Start before capture'
                : (item.transfer ? 'Issued at ' : 'Start ') + time(item.at),
        );
        if (bar.pending) {
            const { cycles, start, estimated } = bar.pending;
            lines.push((estimated ? 'Est. pending ' : 'Pending ') + time(cycles));
            lines.push((estimated ? 'Est. first read data at ' : 'First DP write accepted at ') + time(start));
            if (estimated) lines.push('First write − ' + trace.readLeadCycles + ' clocks. Stalls or fill can affect this.');
            else lines.push('Includes startup and queue time at the DP interface.');
        } else if (item.transfer && trace.firstWrites) {
            lines.push('First data unknown. No pending estimate.');
        }
        if (bar.bound === 'end') {
            const what = !item.transfer ? 'End' : bar.unit.endsWith('read') ? 'Last DP read returned' : 'Last DP write accepted';
            lines.push(what + ' at ' + time(bar.until));
            if (bar.unit.startsWith('DDR')) lines.push('DP interface timing. DDR bus timing can differ.');
        } else if (!bar.bound) lines.push('Issue only');
        else if (bar.bound === 'next data') lines.push('Shown to next data on this port at cycle ' + bar.until);
        else lines.push('Shown to ' + unitName(bar.bound) + ' at cycle ' + bar.until);
        const duration = bar.duration ?? item.duration;
        if (duration != null) lines.push('Duration ' + time(duration) + (item.transfer ? ' from issue' : ''));
        if (bar.bound && bar.bound !== 'end') lines.push('Individual completion unknown');
        return lines;
    }
    function hideTip() {
        tip.hidden = true;
    }
    function hover(target, lines) {
        target.setAttribute('aria-label', lines.join('. '));
        target.onpointerenter = target.onpointermove = (e) => {
            tip.textContent = lines.join('\n');
            tip.hidden = false;
            tip.style.left = Math.max(4, Math.min(innerWidth - tip.offsetWidth - 5, e.clientX + 12)) + 'px';
            tip.style.top =
                (e.clientY + tip.offsetHeight + 18 > innerHeight
                    ? Math.max(4, e.clientY - tip.offsetHeight - 8)
                    : e.clientY + 12) + 'px';
        };
        target.onpointerleave = hideTip;
    }
    graph.onscroll = hideTip;
    window.addEventListener('blur', hideTip);

    function choose(index, endpoint = 0, scroll = false) {
        hideTip();
        selected = index;
        part = endpoint;
        const item = model.items[index];
        const hit = buttons[index]?.[endpoint];
        plot.classList.toggle('picked', !!item);
        for (const [i, group] of buttons.entries()) {
            for (const b of group) {
                b.setAttribute('aria-pressed', String(b === hit));
                b.classList.toggle('related', i === index && b !== hit);
            }
        }
        for (const line of plot.querySelectorAll('.guide')) line.remove();
        if (!model.items.length) {
            detail.replaceChildren(el('span', 'No individual transactions captured. Hover over a group to see busy time.', 'muted'));
            return;
        }
        if (!item) {
            detail.replaceChildren(
                el(
                    'span',
                    (trace.firstWrites ? '◆ Issue   ·   Dashed = waiting for data. Solid = approximate activity.   ·   ' : '◆ Issue   ·   ') +
                        'Click to link a pair. Double-click for .m.c.',
                    'muted',
                ),
            );
            return;
        }
        const bar = item.bars[part];
        for (const t of [item.at, bar.pending?.start, bar.bound === 'end' ? bar.until : null]) {
            if (t == null) continue;
            const guide = el('div', '', 'guide');
            guide.style.left = pos(t);
            plot.querySelector('.ruler').append(guide);
        }
        if (scroll) hit.scrollIntoView({ block: 'nearest', inline: 'nearest' });
        const prev = button('‹', () => choose(index - 1, 0, true));
        const next = button('›', () => choose(index + 1, 0, true));
        prev.title = 'Previous transaction';
        next.title = 'Next transaction';
        prev.disabled = index === 0;
        next.disabled = index === model.items.length - 1;
        const ref = hasSource(item)
            ? button(item.src, () => openSource(item.src), 'link')
            : el('span', item.src || 'No source tag', 'muted');
        const description = item.transfer ? item.route : unitName(bar.unit);
        const start =
            item.at == null ? 'Start before capture' : (item.transfer ? 'Issue ' : 'Start ') + time(item.at);
        const duration = bar.duration ?? item.duration;
        const length =
            duration != null
                ? 'Duration ' + time(duration)
                : bar.bound === 'end'
                  ? 'End ' + bar.until
                  : 'Completion unknown';
        detail.replaceChildren(
            prev,
            next,
            el('strong', 'HART ' + item.vm),
            ref,
            el('span', description),
            ...(bar.pending ? [el('span', (bar.pending.estimated ? 'Est. pending ' : 'Pending ') + time(bar.pending.cycles), 'pendingText')] : []),
            ...(bar.busBits ? [el('span', unitName(bar.unit) + ' · ' + widths(bar))] : []),
            el('span', start, 'muted'),
            ...(bar.duration != null ? [el('span', 'End ' + time(bar.until), 'muted')] : []),
            el('span', length, 'duration'),
        );
        detail.scrollLeft = 0;
    }

    function draw() {
        $('zoom').value = Math.round(zoom * 100) + '%';
        $('minus').disabled = $('fit').disabled = zoom <= 1;
        $('plus').disabled = zoom >= 64;
        $('scale').disabled = !trace.microseconds;
        graph.hidden = !model.items.length && !model.lanes.some((l) => l.usage);
        detail.hidden = graph.hidden;
        $('emptyTrace').hidden = !graph.hidden;
        $('emptyTrace').textContent = trace.note || 'No transactions captured at this stop.';
        if (graph.hidden || !graph.clientWidth) return;
        hideTip();
        const { lanes, end } = model;
        const minHeights = lanes.map((l) => Math.max(15, 6 * l.slots + 2));
        const minimum = minHeights.reduce((a, b) => a + b, 0);
        const extra = Math.max(0, (graph.clientHeight - header - minimum) / lanes.length);
        const heights = minHeights.map((h) => h + extra);
        const height = heights.reduce((a, b) => a + b, 0);
        const width = Math.max(80, graph.clientWidth - left - margin * 2) * zoom;
        px = width / Math.max(1, end);
        plot.style.setProperty('--height', height + 'px');
        plot.style.gridTemplateRows = [header, ...heights].map((h) => h + 'px').join(' ');
        plot.style.width = left + width + margin * 2 + 'px';
        const axis = usageRow(micro() ? 'Timeline (µs)' : 'Timeline (clocks)', 'Time', 'Bandwidth', 'axis');
        const ruler = el('div', '', 'ruler');
        hover(axis, [
            'Time is the active share of the full capture.',
            'Bandwidth weights each active interval by its fraction of the DP bus width.',
            'Both exclude pending time. Zooming keeps the same percentages.',
            'Ctrl + wheel to zoom.',
        ]);
        plot.replaceChildren(axis, ruler);
        const tracks = new Map();
        let band = false;
        for (const [i, lane] of lanes.entries()) {
            const row = i + 2;
            const first = lanes[i - 1]?.group !== lane.group;
            if (first && i) band = !band;
            const help = [
                lane.hint,
                !lane.unit.includes(' ')
                    ? 'Duration requires an individual start and end. Double-click a tagged bar to open the .m.c call.'
                    : trace.firstWrites
                      ? '◆ Issue. Light dashes show waiting for data. Solid shows estimated activity, including stalls.'
                      : trace.ends
                        ? '◆ marks issue. The bar ends at the last DP read response or accepted write. Click to highlight its pair.'
                        : '◆ marks issue. Legacy busy edges are upper bounds. Click to highlight the paired read or write.',
            ];
            if (lane.unit.includes(' ') && trace.firstWrites) {
                help.push('Reads are estimated from the first accepted DP write. Click to highlight the paired transaction.');
            }
            if (first) {
                const group = usageRow(lane.group, lane.time, lane.bandwidth, band ? 'group alternate' : 'group');
                group.style.gridRow = row + ' / span 2';
                hover(group, [lane.group, ...usageSummary(lane, end), ...help]);
                plot.append(group);
            }
            const style = 'hart' + lane.vm + (first ? ' boundary' : '') + (band ? ' alternate' : '');
            const label = el('div', lane.label, 'lane ' + style);
            const track = el('div', null, 'track ' + style);
            label.style.gridRow = track.style.gridRow = String(row);
            hover(label, [lane.group + ' · ' + lane.label, ...help]);
            track.style.setProperty('--slots', lane.slots);
            tracks.set(lane.id, track);
            plot.append(label, track);
        }
        const extent = micro() ? trace.microseconds[end] : end;
        const step = (Math.max(extent, Number.EPSILON) * 78) / width;
        const power = Math.pow(10, Math.floor(Math.log10(step)));
        let tick = [1, 2, 5, 10].find((n) => n * power >= step) * power;
        if (!micro()) tick = Math.max(1, tick);
        for (let i = 0; i * tick <= extent; i++) {
            const x = extent ? (i * tick * width) / extent : 0;
            if (i && width - x < 12) break;
            const mark = el('div', '', 'tick');
            mark.style.left = margin + x + 'px';
            mark.append(el('span', String(+(i * tick).toFixed(6))));
            ruler.append(mark);
        }
        buttons = model.items.map((it, index) =>
            it.bars.map((bar, k) => {
                const b = button('', () => choose(index, k), 'bar');
                b.setAttribute('aria-pressed', 'false');
                b.style.left = pos(it.at ?? 0);
                b.style.setProperty('--slot', bar.slot);
                b.style.width = Math.max(3, bar.span * px) + 'px';
                if (it.transfer || (it.at != null && bar.bound !== 'end')) b.classList.add('issued');
                if (!bar.bound) b.classList.add('issueOnly');
                if (it.at == null) b.classList.add('openStart');
                if (bar.bound === 'trace edge') b.classList.add('openEnd');
                if (bar.pending?.cycles > 0) {
                    const pending = el('span', '', 'pending');
                    pending.setAttribute('aria-hidden', 'true');
                    pending.style.width = 100 * bar.pending.fraction + '%';
                    b.append(pending);
                }
                const lines = describe(it, bar);
                if (hasSource(it)) lines.push('Double-click to open the .m.c call');
                hover(b, lines);
                b.ondblclick = () => {
                    hideTip();
                    if (hasSource(it)) openSource(it.src);
                };
                tracks.get(bar.lane).append(b);
                return b;
            }),
        );
        choose(selected, part);
    }
    function zoomTo(z) {
        const view = graph.clientWidth - left;
        const anchor = model.items[selected]?.at;
        const screen = anchor == null ? -1 : margin + anchor * px - graph.scrollLeft;
        const x = screen >= 0 && screen <= view ? screen : view / 2;
        const t = (graph.scrollLeft + x - margin) / px;
        zoom = Math.min(64, Math.max(1, z));
        draw();
        graph.scrollLeft = zoom === 1 ? 0 : margin + t * px - x;
    }
    $('plus').onclick = () => zoomTo(zoom * 2);
    $('minus').onclick = () => zoomTo(zoom / 2);
    $('fit').onclick = () => zoomTo(1);
    $('scale').onchange = draw;
    plot.onclick = (e) => {
        if (!e.target.closest('button')) choose(-1);
    };
    graph.addEventListener(
        'wheel',
        (e) => {
            if (!e.ctrlKey) return;
            e.preventDefault();
            zoomTo(zoom * (e.deltaY < 0 ? 2 : 0.5));
        },
        { passive: false },
    );
    graph.addEventListener('keydown', (e) => {
        if (e.key === 'Escape') return choose(-1);
        if (e.key === 'Enter' && selected >= 0 && hasSource(model.items[selected])) {
            e.preventDefault();
            return openSource(model.items[selected].src);
        }
        if (!['ArrowLeft', 'ArrowRight'].includes(e.key)) return;
        e.preventDefault();
        choose(
            Math.max(0, Math.min(model.items.length - 1, selected + (e.key === 'ArrowRight' ? 1 : -1))),
            0,
            true,
        );
        buttons[selected]?.[0].focus({ preventScroll: true });
    });
    new ResizeObserver(draw).observe(graph);
    return (t) => {
        hideTip();
        trace = t;
        model = timeline(t);
        $('phaseKey').hidden = !t.firstWrites;
        selected = -1;
        part = 0;
        const status = [t.wrapped && 'Wrapped', (t.ends || t.firstWrites) && t.note].filter(Boolean);
        $('history').textContent = status.join(' · ');
        $('history').title = [t.wrapped && 'The oldest records were overwritten.', t.note].filter(Boolean).join(' ');
        draw();
        graph.scrollTop = graph.scrollLeft = 0;
    };
}
