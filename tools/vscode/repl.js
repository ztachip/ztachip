// SPDX-License-Identifier: Apache-2.0
'use strict';

// Only the explicit Paste and Run command reads the clipboard. Request
// friendly REPL paste mode and require its acknowledgement before sending
// any program text. An ordinary terminal paste never adds Ctrl+D.
function createRepl(write, timeout = 5000) {
    let tail = '',
        waiting,
        pasting = false;
    function cancel(reason = 'Paste cancelled.') {
        waiting?.finish(Error(reason));
    }
    function output(data) {
        tail = (tail + data).slice(-512);
        if (waiting && tail.endsWith(waiting.echo)) waiting.finish();
    }
    function send(data, echo) {
        tail = '';
        return new Promise((resolve, reject) => {
            const timer = setTimeout(
                () =>
                    cancel(
                        'MicroPython did not acknowledge the paste. Check the terminal and use Ctrl+C to cancel.',
                    ),
                timeout,
            );
            waiting = {
                echo,
                finish(error) {
                    clearTimeout(timer);
                    waiting = undefined;
                    if (error) reject(error);
                    else resolve();
                },
            };
            try {
                write(data);
            } catch (e) {
                cancel(e.message);
            }
        });
    }
    function manual(data) {
        if (pasting) {
            if (data.includes('\x03')) {
                cancel();
                write('\x03');
            }
            return;
        }
        tail = '';
        write(data);
    }
    async function paste(source) {
        if (pasting) throw Error('A MicroPython paste is already in progress.');
        if (!source.trim()) throw Error('Copy Python code first.');
        if (/[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/.test(source))
            throw Error('The clipboard contains terminal control characters.');
        if (!tail.endsWith('>>> '))
            throw Error('Wait for an empty >>> prompt. Use Ctrl+C to cancel a previous input.');
        pasting = true;
        try {
            await send('\x05', '\n=== ');
            // Pace long lines and account for the extra UART bytes emitted
            // for each carriage return. Never execute a partial upload.
            const code = source.replace(/\r\n?|\n/g, '\r');
            const chunks = code.match(/[\s\S]{1,48}/gu);
            for (const part of chunks) await send(part, part.replaceAll('\r', '\r\n=== '));
            tail = '';
            write('\x04');
        } finally {
            pasting = false;
        }
    }
    return { manual, output, paste, cancel };
}
module.exports = { createRepl };
