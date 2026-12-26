// SPDX-License-Identifier: Apache-2.0
'use strict';
// The SDK supplies paired bars, overlap slots and all clock values.
// Keep this file independent of the trace record format and timing rules.
function usageText(bounds) {
    return bounds?.high == null ? '—' : bounds.high.toFixed(1) + '%';
}

function timeline(trace) {
    const items = trace.items || [];
    const end = trace.cycles ?? 0;
    const slots = new Map();
    for (const item of items)
        for (const bar of item.bars)
            slots.set(bar.lane, Math.max(slots.get(bar.lane) || 0, bar.slot + 1));
    const lanes = [];
    for (const [unit, group, hint] of [
        [
            'PCORE',
            'PCORE execution',
            'Each bar represents one PCORE launch, even when another launch is still running.',
        ],
        ['PCORE read', 'PCORE read', 'Read from PCORE memory.'],
        ['PCORE write', 'PCORE write', 'Write to PCORE memory.'],
        ['DDR read', 'DDR read', 'Read from external DDR memory.'],
        ['DDR write', 'DDR write', 'Write to external DDR memory.'],
        ['FPU', 'FPU execution', 'Floating-point execution captured by the trace.'],
        ['SRAM read', 'Scratch read', 'Read from scratch memory (SRAM).'],
        ['SRAM write', 'Scratch write', 'Write to scratch memory (SRAM).'],
    ]) {
        const usage = trace.usage?.[unit];
        const transfer = unit.includes(' ');
        const time = transfer ? usageText(usage?.activeTime) : usage ? usage.percent.toFixed(1) + '%' : '—';
        const bandwidth = usage?.bus?.activeCycles != null ? usageText(usage.bus) : '—';
        for (const vm of [0, 1]) {
            const id = vm + ' ' + unit;
            lanes.push({ id, group, time, bandwidth, usage, slots: slots.get(id) || 1, unit, label: 'HART ' + vm, vm, hint });
        }
    }
    return { end, items, lanes };
}
if (typeof module !== 'undefined') module.exports = { timeline };
