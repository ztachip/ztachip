// SPDX-License-Identifier: Apache-2.0
'use strict';
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { createInterface } = require('node:readline');

// MI total-size includes the reserved heap, BSS and debug info. GDB only
// writes allocated sections with contents. Read just the RV32 section table.
function loadBytes(file) {
    const fd = fs.openSync(file, 'r');
    try {
        const header = Buffer.alloc(52);
        if (
            fs.readSync(fd, header, 0, 52, 0) !== 52 ||
            header.readUInt32BE() !== 0x7f454c46 ||
            header[4] !== 1 ||
            header[5] !== 1 ||
            header.readUInt16LE(46) !== 40
        )
            return 0;
        const offset = header.readUInt32LE(32);
        const table = Buffer.alloc(40 * header.readUInt16LE(48));
        if (fs.readSync(fd, table, 0, table.length, offset) !== table.length) return 0;
        let bytes = 0;
        for (let i = 0; i < table.length; i += 40) {
            const type = table.readUInt32LE(i + 4);
            const flags = table.readUInt32LE(i + 8);
            if (flags & 2 && type !== 8) bytes += table.readUInt32LE(i + 20);
        }
        return bytes;
    } finally {
        fs.closeSync(fd);
    }
}

function progress(total, update, warn, timeout = 60000) {
    let percent,
        timer,
        sent = -1,
        disposed = false;
    // Treat a silent connection separately from an incomplete transfer or
    // a wait for the first debugger event. Never stop a long, healthy load.
    function watch() {
        clearTimeout(timer);
        if (disposed) return;
        timer = setTimeout(() => {
            const detail =
                percent === undefined
                    ? 'GDB has not reported the start of the FPGA transfer.'
                    : percent === 100
                      ? 'FPGA transfer complete. Still waiting for the program to start or stop in GDB.'
                      : 'GDB has reported no new FPGA load bytes at ' + percent + '%.';
            warn(detail + ' Check the OpenOCD terminal.');
        }, timeout);
    }
    watch();
    function report(value) {
        if (value === percent) return;
        percent = value;
        update(value);
    }
    function line(s) {
        if (disposed || percent === 100) return;
        if (/^\d*\^done,.*\bload-size="/.test(s)) {
            report(100);
            watch();
            return;
        }
        if (!/^\d*\+download,/.test(s)) return;
        const bytes = Number(/\btotal-sent="(\d+)"/.exec(s)?.[1] || 0);
        if (!Number.isSafeInteger(bytes) || bytes <= sent) return;
        sent = bytes;
        watch();
        report(Math.min(99, Math.floor((100 * bytes) / total)));
    }
    return {
        line,
        dispose() {
            disposed = true;
            clearTimeout(timer);
        },
    };
}

// cppdbg owns GDB's MI stream. Ask GDB to mirror only -target-download
// into a private file. No second GDB connection or target polling.
function mirror(onLine) {
    const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'ztachip-'));
    const file = path.join(directory, 'load.mi');
    let offset = 0,
        pending = '',
        reading = false,
        disposed = false;
    const timer = setInterval(async () => {
        if (reading) return;
        reading = true;
        let fd;
        try {
            fd = await fs.promises.open(file, 'r');
            const { buffer, bytesRead } = await fd.read({
                position: offset,
                length: 16384,
                buffer: Buffer.alloc(16384),
            });
            if (disposed || !bytesRead) return;
            offset += bytesRead;
            const lines = (pending + buffer.toString('utf8', 0, bytesRead)).split('\n');
            pending = lines.pop();
            for (const line of lines) onLine(line);
        } catch {
            // The file appears only when GDB starts logging.
        } finally {
            await fd?.close().catch(() => {});
            reading = false;
        }
    }, 250);
    return {
        file,
        dispose() {
            disposed = true;
            clearInterval(timer);
            fs.rm(directory, { recursive: true, force: true }, () => {});
        },
    };
}

// Ctrl+F5 owns its GDB process. Wait for each matching MI response so a
// failed connect, reset or download can never fall through to resume.
function runBoard(proc, commands, onLine, log) {
    return new Promise((resolve, reject) => {
        let index = 0,
            failure;
        function next() {
            if (index === commands.length) proc.stdin.end('-gdb-exit\n');
            else proc.stdin.write(String(index + 1) + commands[index] + '\n');
        }
        proc.once('error', reject);
        proc.stdin.on('error', (e) => {
            failure = e;
        });
        proc.stderr.setEncoding('utf8').on('data', (s) => log.append(s));
        createInterface({ input: proc.stdout }).on('line', (line) => {
            onLine(line);
            const result = /^(\d+)\^(\w+)/.exec(line);
            if (!result || Number(result[1]) !== index + 1 || failure) return;
            if (!['done', 'connected'].includes(result[2])) {
                log.appendLine(line);
                failure = Error('FPGA load failed. ' + (/msg="(.*)"/.exec(line)?.[1] || 'Check OpenOCD.'));
                proc.stdin.end('-gdb-exit\n');
                return;
            }
            index++;
            next();
        });
        proc.once('close', (code) => {
            if (failure) reject(failure);
            else if (code === 0 && index === commands.length) resolve();
            else reject(Error('FPGA load interrupted. Check OpenOCD and the Extension Host log.'));
        });
        next();
    });
}

module.exports = { loadBytes, progress, mirror, runBoard };
