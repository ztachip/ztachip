// SPDX-License-Identifier: Apache-2.0
'use strict';
const api = acquireVsCodeApi(),
    host = document.getElementById('console'),
    paste = document.getElementById('paste');
const style = getComputedStyle(document.body);
const terminal = new Terminal({
    fontFamily: style.getPropertyValue('--mono').trim(),
    fontSize: 13,
    scrollback: 3000,
    cursorBlink: true,
    disableStdin: true,
    theme: { background: style.backgroundColor, foreground: style.color },
});
const fit = new FitAddon.FitAddon();
terminal.loadAddon(fit);
terminal.open(host);
new ResizeObserver(() => {
    if (host.clientWidth && host.clientHeight) fit.fit();
}).observe(host);
const rx = document.getElementById('rx');
let version = -1, quiet, python = false;
function stopBlink() {
    clearTimeout(quiet);
    rx.classList.remove('receiving');
}
terminal.onData((data) => {
    if (!terminal.options.disableStdin) api.postMessage({ type: 'input', version, data });
});
terminal.attachCustomKeyEventHandler((e) => {
    // Keep MicroPython paste mode shortcuts inside the focused terminal.
    if (python && !terminal.options.disableStdin && e.ctrlKey && !e.altKey && !e.metaKey && !e.shiftKey) {
        const key = e.key.toLowerCase();
        if (key === 'e' || key === 'd') {
            e.preventDefault();
            e.stopPropagation();
            if (e.type === 'keydown' && !e.repeat)
                api.postMessage({ type: 'input', version, data: key === 'e' ? '\x05' : '\x04' });
            return false;
        }
    }
    return !(e.ctrlKey && (e.key === 'v' || (e.key === 'c' && terminal.hasSelection())));
});
paste.disabled = true;
paste.onclick = () => {
    api.postMessage({ type: 'paste', version });
    terminal.focus();
};
host.onclick = () => terminal.focus();
window.addEventListener('message', ({ data: m }) => {
    if (m.type === 'connection') {
        if (!m.connected || version !== m.version) stopBlink();
        version = m.version;
        python = !!m.python;
        const labels = { 'pc-sim': 'PC Sim', verilator: 'HW simulator', fpga: m.port || 'FPGA' };
        document.getElementById('connection').textContent = m.connected
            ? labels[m.target] + (m.paused ? ' · Paused' : ' · Connected')
            : m.target === 'fpga' && !m.port
              ? 'Select a serial port in Project before launch'
              : 'Disconnected';
        terminal.options.disableStdin = !m.connected || m.paused;
        paste.disabled = !m.python || m.paused;
    }
    if (m.type === 'serial' && version === m.version) {
        if (m.reset) {
            terminal.reset();
            terminal.clear();
        }
        if (m.data) {
            terminal.write(m.data);
            rx.classList.add('receiving');
            clearTimeout(quiet);
            quiet = setTimeout(stopBlink, 1600);
        }
    }
});
api.postMessage({ type: 'ready' });
