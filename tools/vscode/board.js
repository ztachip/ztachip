// SPDX-License-Identifier: Apache-2.0
'use strict';
const { spawn, execFile } = require('node:child_process');
const execute = require('node:util').promisify(execFile);

// The same helper serves CLI and VS Code. It keeps its own server alive until
// the control pipe closes, including when the editor exits unexpectedly.
function acquire(cwd, endpoint, log, onExit, env = {}) {
    // Keep terminal-only overrides from silently changing a saved board profile.
    const childEnv = { ...process.env };
    for (const key of ['ZTA_AUTO_OPENOCD', 'ZTA_OPENOCD_BIN', 'ZTA_OPENOCD_CONFIG',
        'ZTA_JTAG_SERIAL', 'ZTA_JTAG_KHZ', 'SPINAL_SIM']) delete childEnv[key];
    const proc = spawn('python3', ['-u', 'tools/openocd/launch.py', endpoint], {
        cwd, env: { ...childEnv, ...env },
    });
    let closed = false, started = false, reason = '', status = '';
    const ready = new Promise((resolve, reject) => {
        proc.once('error', reject);
        proc.stdin.on('error', () => {}); // The helper may already have exited.
        proc.stderr.setEncoding('utf8').on('data', (s) => {
            log.append(s);
            reason = (reason + s).slice(-1800);
        });
        proc.stdout.setEncoding('utf8').on('data', (s) => {
            status += s;
            if (!closed && status.includes('READY\n')) {
                started = true;
                resolve();
            }
        });
        proc.once('close', () => {
            const message = reason.trim() || 'OpenOCD connection closed.';
            if (!started) reject(Error(message));
            else if (!closed) onExit(message);
        });
    });
    return {
        ready,
        dispose() {
            if (closed) return;
            closed = true;
            proc.stdin.end();
            if (!started && proc.exitCode === null) proc.kill();
        },
    };
}
// Run a bounded GDB handshake without loading the ELF or issuing a reset.
// The board script itself can reset/halt hardware during initialization.
async function probe(cwd, gdb, endpoint) {
    const { stdout } = await execute(gdb, [
        '-nx', '-q', '-batch', '-ex', 'set remotetimeout 5', '-ex', 'set architecture riscv:rv32',
        '-ex', 'target remote ' + endpoint, '-ex', 'info registers pc', '-ex', 'disconnect',
    ], { cwd, timeout: 12000, killSignal: 'SIGKILL' });
    const pc = /^pc\s+(0x[0-9a-f]+)/mi.exec(stdout);
    if (!pc) throw Error('No RISC-V program counter received from ' + endpoint);
    return pc[1];
}
module.exports = { acquire, probe };
