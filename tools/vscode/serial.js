// SPDX-License-Identifier: Apache-2.0
'use strict';
const { pcReplEnv } = require('./project');
const { createRepl } = require('./repl');
const { spawn } = require('node:child_process');
const path = require('node:path');

// UART input and output stay connected when another tab is active.
function open(cwd, target, file, debug, ended, log, microPython = false, output = () => {}) {
    const pc = target === 'pc-sim';
    // For F5 the debug adapter owns sim_pc. Only start its serial bridge here.
    const direct = pc && !debug;
    const args = [];
    if (!direct) {
        args.push('-u', path.join(__dirname, 'console_io.py'));
        if (pc) args.push('pc');
        else args.push(target === 'fpga' ? 'board' : debug ? 'debug' : 'run', file);
    }
    const child = spawn(direct ? file : 'python3', args, {
        cwd,
        stdio: ['pipe', 'pipe', 'pipe', 'pipe', 'pipe'],
        env: { ...process.env, ...pcReplEnv(target, microPython), PYTHONDONTWRITEBYTECODE: '1' },
    });
    let pending = '',
        stopped = false,
        error = '',
        settled = false,
        lastCR = false;
    let banner = target === 'verilator' && !debug;
    let firstLine = '';
    let flushTimer;
    function flush() {
        clearTimeout(flushTimer);
        flushTimer = undefined;
        if (!pending) return;
        const data = pending;
        pending = '';
        output(data);
    }
    function write(data) {
        if (stopped || !child.stdin.writable) throw Error('The serial terminal is closed.');
        child.stdin.write(data);
    }
    const repl = microPython ? createRepl(write) : undefined;
    function print(text) {
        repl?.output(text);
        if (banner) {
            firstLine += text;
            if (!firstLine.includes('\n') && firstLine.length < 1024) return;
            banner = false;
            text = firstLine.replace(/^DDR3 [^\n]*\n/, '');
        }
        // Preserve CRLF on UART. Host stdout often supplies only LF.
        const carry = lastCR && text.startsWith('\n');
        lastCR = text.endsWith('\r');
        const data = (carry ? '\n' : '') + text.slice(carry ? 1 : 0).replace(/\r?\n/g, '\r\n');
        pending += data;
        // A simulated UART can deliver single characters. Batch terminal
        // writes to avoid per-byte editor work.
        if (pending.length >= 8192) flush();
        else if (!flushTimer) flushTimer = setTimeout(flush, 30);
    }
    // Control traffic never shares a byte stream with the UART.
    let control;
    function setPaused(paused) {
        if (stopped || debug || target !== 'verilator' || control)
            throw new Error('Simulation controls are unavailable.');
        return new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
                control = undefined;
                reject(new Error('Simulator did not acknowledge the request.'));
            }, 5000);
            control = {
                complete(value) {
                    clearTimeout(timer);
                    control = undefined;
                    resolve(value === 'paused');
                },
                fail(err) {
                    clearTimeout(timer);
                    control = undefined;
                    reject(err);
                },
            };
            child.stdio[4].write(paused ? 'P' : 'C');
        });
    }
    child.stdio[4].on('error', (err) => control?.fail(err));
    function stop() {
        if (stopped) return;
        stopped = true;
        repl?.cancel('Serial terminal closed.');
        child.stdin.end();
        child.kill();
    }
    function input(data) {
        if (stopped || !child.stdin.writable) return;
        const chars = data.replace(/\r\n?|\n/g, '\r').replace(/\x7f/g, '\b');
        if (repl) repl.manual(chars);
        else write(chars);
    }
    const ready = new Promise((resolve, reject) => {
        const timer = setTimeout(() => {
            reject(new Error('Timed out starting the console.'));
            stop();
        }, 20000);
        function started(value) {
            settled = true;
            clearTimeout(timer);
            resolve(value);
        }
        child.stdin.on('error', (e) => {
            if (e.code !== 'EPIPE') log.appendLine(e.message);
        });
        child.stdout.setEncoding('utf8').on('data', print);
        child.stderr.setEncoding('utf8').on('data', (s) => {
            log.append(s);
            error = (error + s).slice(-600);
        });
        if (direct) child.once('spawn', () => started('serial'));
        else {
            let line = '';
            child.stdio[3].setEncoding('utf8').on('data', (s) => {
                line += s;
                while (line.includes('\n')) {
                    const end = line.indexOf('\n');
                    const message = line.slice(0, end);
                    line = line.slice(end + 1);
                    if (!settled) started(message);
                    else if (message === 'paused' || message === 'running') control?.complete(message);
                }
            });
        }
        child.once('error', (e) => {
            error = e.message;
        });
        child.once('close', (code) => {
            clearTimeout(timer);
            control?.fail(new Error('Simulator exited.'));
            repl?.cancel('Serial terminal closed.');
            const failure = !stopped && code !== 0;
            const message = error.trim() || 'Program ended with code ' + code + '.';
            if (settled && failure) print('\r\n' + message + '\r\n');
            flush();
            if (!settled) reject(new Error(message));
            else ended(failure ? message : undefined);
            stopped = true;
        });
    });
    return { ready, stop, setPaused, input, paste: repl?.paste };
}
module.exports = { open };
