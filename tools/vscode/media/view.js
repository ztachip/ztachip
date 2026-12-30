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
const targetNames = { 'pc-sim': 'PC Sim', fpga: 'FPGA', verilator: 'HW simulator' };
function options(id, values, selected, labels = {}) {
    const el = $(id);
    el.replaceChildren(...values.map((value) => new Option(labels[value] || value, value)));
    el.value = selected;
}
const programs = {
    'micro-python': 'MicroPython',
    'bare-metal': 'Bare metal',
    'standalone-kernel': 'Kernel test',
};
for (const field of ['mode', 'targetChoice', 'kernelChoice']) {
    $(field).onchange = () => post('choose', { field: field.replace('Choice', ''), value: $(field).value });
}
function runState(phase, percent) {
    const state = $('runState');
    const states = {
        starting: 'Starting…', connecting: 'Connecting…', loading: 'Loading…', running: 'Running',
        breakpoint: 'Breakpoint hit', paused: 'Paused', stopped: 'Stopped',
        stop: 'Stopping…', restart: 'Restarting…',
    };
    const label = phase === 'loading' && Number.isInteger(percent)
        ? 'Loading (' + percent + '%)' : states[phase] || 'Stopped';
    if (state.dataset.phase !== phase) state.dataset.phase = phase;
    if (state.textContent !== label) text('runState', label);
}
const panes = { project: 'properties', jtag: 'jtagPane', model: 'modelPane' };
let activeTab = 'project';
function selectTab(id) {
    activeTab = id;
    for (const [tab, pane] of Object.entries(panes)) {
        show(pane, tab === id);
        $(tab + 'Tab').setAttribute('aria-selected', String(tab === id));
        $(tab + 'Tab').tabIndex = tab === id ? 0 : -1;
    }
    if (id === 'jtag') post('jtag', { field: 'refresh' });
    if (id === 'model') requestModels();
}
for (const tab of Object.keys(panes)) click(tab + 'Tab', () => selectTab(tab));
$('boardTabs').onkeydown = (event) => {
    if (!['ArrowRight', 'ArrowLeft', 'Home', 'End'].includes(event.key)) return;
    const tabs = Object.keys(panes).filter((tab) => !$(tab + 'Tab').hidden);
    const offset = event.key === 'ArrowLeft' ? -1 : 1;
    const next = event.key === 'Home' ? tabs[0] : event.key === 'End' ? tabs.at(-1)
        : tabs[(tabs.indexOf(activeTab) + offset + tabs.length) % tabs.length];
    event.preventDefault();
    selectTab(next);
    $(next + 'Tab').focus();
};
selectTab('project');

const directory = $('tftpDir'), tftp = $('tftp'), modelList = $('modelList');
let modelRequest = 0, modelsReady = false;
function enableGenerate() {
    show('tftpFields', tftp.checked);
    directory.disabled = $('browseTftp').disabled = tftp.disabled || !tftp.checked;
    modelList.disabled = tftp.disabled || !modelsReady;
    $('generate').disabled = modelList.disabled || (tftp.checked && !directory.value.trim());
}
function requestModels() {
    modelsReady = false;
    text('modelStatus', 'Reading model folders…');
    enableGenerate();
    post('listModels', { request: ++modelRequest });
}
function showModels(reply) {
    if (reply.request !== modelRequest) return;
    text('modelStatus', reply.error);
    if (reply.error) {
        modelList.replaceChildren();
        return;
    }
    const ids = ['all', ...reply.names];
    const selected = ids.includes(modelList.value) ? modelList.value : 'all';
    options('modelList', ids, selected, { all: 'All models' });
    // A size of one would switch the native list box to a drop-down.
    modelList.size = Math.max(2, ids.length);
    modelsReady = true;
    enableGenerate();
}
directory.oninput = tftp.onchange = enableGenerate;
directory.onchange = () => post('modelFolder', { value: directory.value });
click('browseTftp', () => post('browseTftp'));
click('generate', () => post('generate', {
    model: modelList.value, value: tftp.checked ? directory.value : undefined,
}));
for (const field of ['refresh', 'browse', 'executable', 'bundled', 'defaults', 'test', 'log']) {
    click(field === 'refresh' ? 'rescan' : field, () => post('jtag', { field }));
}
for (const field of ['profile', 'speed', 'endpoint', 'adapter', 'uart']) {
    $(field).onchange = () => post('jtag', { field, value: $(field).value });
}
$('portNumber').onchange = () => post('jtag', { field: 'port', value: $('portNumber').value });
$('resetAction').onchange = () => post('jtag', { field: 'reset', value: $('resetAction').value });
for (const id of ['endpoint', 'portNumber']) {
    $(id).onkeydown = (e) => { if (e.key === 'Enter') $(id).blur(); };
}

function updateBoard(b, locked) {
    show('jtagTab', !!b);
    if (!b) {
        if (activeTab === 'jtag') selectTab('project');
        return;
    }
    for (const el of $('jtagPane').querySelectorAll('button, input, select')) el.disabled = locked;
    for (const key of ['digilent', 'custom', 'external']) show(key + 'Options', b.profile === key);
    show('autoServer', b.profile !== 'external');
    show('resetOptions', b.profile !== 'digilent');
    show('log', b.profile !== 'external');
    $('log').disabled = false;
    text('binaryName', b.binary || 'Bundled OpenOCD');
    show('bundled', !!b.binary);
    text('autoServer', 'Automatic OpenOCD · localhost:' + (b.profile === 'custom' ? b.port : '3333'));
    text('testReport', b.boardTest || 'Checks GDB and reads the PC. May reset or halt the board. No firmware download.');
    $('testReport').classList.toggle('failed', b.boardTest?.startsWith('Connection failed'));
    if (document.activeElement !== $('portNumber')) $('portNumber').value = b.port;
    $('resetAction').value = b.reset;
    $('profile').value = b.profile;
    $('speed').value = b.speed;
    if (document.activeElement !== $('endpoint')) $('endpoint').value = b.endpoint;
    text('fileName', b.file || 'No file selected');
    const boards = b.devices.filter((p) => p.digilent);
    const serials = boards.map((p) => p.serial).filter(Boolean);
    const files = b.devices.map((p) => p.file);
    const names = Object.fromEntries(b.devices.map((p) => [p.file, p.file + (p.serial ? ' · ' + p.serial : '')]));
    options('adapter', [...new Set(['', ...serials, b.adapter])], b.adapter, { '': 'Auto' });
    options('uart', [...new Set(['auto', ...files, b.uart, ''])], b.uart, { ...names, auto: 'Auto', '': 'Off' });
    const matches = boards.filter((p) => !b.adapter || p.serial === b.adapter);
    let hint = '115200 baud · 8N1';
    if (b.uart === 'auto') {
        if (b.profile !== 'digilent') hint = 'Choose a port to enable serial on this board.';
        else if (matches.length === 1) hint = matches[0].file + ' · 115200 baud · 8N1';
        else if (matches.length > 1) hint = 'Choose an adapter or select one at launch.';
        else hint = 'No matching UART. Auto checks again at launch.';
    } else if (!b.uart) hint = 'Serial console disabled.';
    else if (!files.includes(b.uart)) hint = 'Port unavailable. Connect the board or choose Auto.';
    text('uartHint', hint);
}
function update(m) {
    const locked = m.busy || m.building || !!m.panelAction || !m.selection;
    show('boardTabs', !!m.selection);
    show('propertiesTitle', !m.selection);
    if (!m.selection) selectTab('project');
    // Status updates must leave a path being typed intact.
    if (document.activeElement !== directory) directory.value = m.tftpDir || '';
    tftp.disabled = locked;
    text('generate', m.panelAction === 'model' ? 'Generating…' : 'Generate');
    enableGenerate();
    updateBoard(m.selection?.target === 'fpga' ? m.jtag : undefined, locked);
    const ending = m.panelAction === 'stop' || m.panelAction === 'restart';
    const phase = ending ? m.panelAction
        : m.phase === 'building' ? 'starting'
        : m.phase || (m.panelAction ? 'starting' : 'stopped');
    runState(phase, m.loadPercent);
    $('debug').disabled = $('run').disabled = locked;
    $('stop').disabled = $('restart').disabled = !m.attached || !!m.panelAction || m.building;
    const canControl = m.debug && m.attached && !m.panelAction && !m.building;
    $('continue').disabled = !canControl || !m.paused;
    $('break').disabled = !canControl || m.paused || m.phase !== 'running';
    const freeRun = m.attached && !m.debug;
    $('stop').querySelector('span').textContent = freeRun ? 'Stop Running' : 'Stop Debugging';
    $('restart').querySelector('span').textContent = freeRun ? 'Restart Program' : 'Restart Debugging';
    const { mode, target, kernel } = m.selection || {};
    const test = mode === 'standalone-kernel';
    show('kernelField', test);
    $('kernelChoice').disabled = locked || !test;
    $('mode').disabled = $('targetChoice').disabled = locked;
    $('build').disabled = $('rebuild').disabled = locked;
    text('problem', m.error || (!m.selection ? 'Reading project…' : ''));
    show('problem', !!m.error || !m.selection);
    show('folder', !!m.error && !m.selection);
    if (m.selection) {
        options('mode', Object.keys(m.targets), mode, programs);
        options('targetChoice', m.targets[mode], target, targetNames);
        if (test) options('kernelChoice', m.kernels, kernel);
    }
}
for (const id of ['folder', 'build', 'rebuild', 'debug', 'run', 'continue', 'break', 'stop', 'restart']) click(id, () => post(id));
window.addEventListener('message', ({ data }) => {
    if (data.type === 'state') update(data);
    if (data.type === 'modelList') showModels(data);
    if (data.type === 'progress' && $('runState').dataset.phase === 'loading') runState('loading', data.percent);
});
update({});
post('ready');
