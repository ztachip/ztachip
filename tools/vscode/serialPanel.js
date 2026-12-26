// SPDX-License-Identifier: Apache-2.0
'use strict';

function createSerialPanel(v, configure, current, paste) {
    // VS Code creates the webview only on its first visit. A non-visible
    // tree in the same container can own the tab badge from the first byte.
    const unread = v.window.createTreeView('ztachip.serialUnread', {
        treeDataProvider: { getChildren: () => [], getTreeItem: (item) => item },
    });
    let view,
        ready = false,
        notified = false,
        state = {},
        version = 0,
        buffer = '',
        offset = 0,
        delivered = 0;
    function notify(on) {
        if (on === notified) return;
        notified = on;
        // Native tabs only accept numeric badges. Keep one unread mark
        // until viewed. Never resize the tab on a timer or count bytes.
        unread.badge = on ? { value: 1, tooltip: 'New serial output' } : undefined;
    }
    function publish(reset = false) {
        if (!ready || !view?.visible) return;
        const start = offset - buffer.length;
        const replay = reset || delivered < start;
        view.webview.postMessage({ ...state, type: 'connection', version });
        if (replay || delivered !== offset) {
            view.webview.postMessage({
                type: 'serial',
                data: replay ? buffer : buffer.slice(delivered - start),
                reset: replay,
                version,
            });
            delivered = offset;
        }
        notify(false);
    }
    const provider = v.window.registerWebviewViewProvider(
        'ztachip.serial',
        {
            resolveWebviewView(panel) {
                view = panel;
                ready = false;
                panel.onDidDispose(() => {
                    if (panel === view) {
                        view = undefined;
                        ready = false;
                    }
                });
                panel.onDidChangeVisibility(() => {
                    if (view === panel && panel.visible) publish();
                });
                configure(panel, 'serial.html', async (m) => {
                    if (view !== panel) return;
                    if (m.type === 'ready') {
                        ready = true;
                        publish(true);
                        return;
                    }
                    if (!panel.visible || m.version !== version) return;
                    const j = current();
                    if (m.type === 'paste') return paste();
                    if (
                        m.type === 'input' &&
                        typeof m.data === 'string' &&
                        m.data.length <= 65536 &&
                        !j?.paused
                    )
                        j?.serial?.input(m.data);
                });
            },
        },
        { webviewOptions: { retainContextWhenHidden: true } },
    );
    return {
        clear() {
            version++;
            offset = 0;
            delivered = -1;
            buffer = '';
            notify(false);
            publish(true);
        },
        write(data) {
            if (!data) return;
            offset += data.length;
            buffer = (buffer + data).slice(-65536);
            if (!ready || !view?.visible) {
                notify(true);
                return;
            }
            view.webview.postMessage({ type: 'serial', version, data });
            delivered = offset;
        },
        update(job, choice, port) {
            if (!job?.serial) notify(false);
            state = {
                connected: !!job?.serial,
                paused: !!job?.paused,
                python: !!job?.serial?.paste,
                target: choice?.target,
                port,
                debug: !!job?.debug,
            };
            publish();
        },
        dispose() {
            notify(false);
            provider.dispose();
            unread.dispose();
        },
    };
}
module.exports = { createSerialPanel };
