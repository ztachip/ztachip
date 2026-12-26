// SPDX-License-Identifier: Apache-2.0
'use strict';

// Keep the bridge read-only. Never forward arbitrary console input.
const path =
    /^&?[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*(?:(?:\.|->)[A-Za-z_]\w*|\[(?:[0-9]{1,10}|0[xX][a-fA-F0-9]{1,8})\])*$/;
function selector(s) {
    return typeof s === 'string' && s.length <= 128 && path.test(s);
}
function command(m) {
    if (m.parent !== undefined) {
        if (
            selector(m.parent) &&
            !m.parent.startsWith('&') &&
            Number.isSafeInteger(m.first) &&
            m.first >= 0 &&
            m.first <= 0xffffffff
        )
            return 'members ' + m.parent + ' ' + m.first;
    } else if (Array.isArray(m.watches) && m.watches.length <= 16 && m.watches.every(selector)) {
        return ['host', ...m.watches].join(' ');
    }
    throw Error('Use up to 16 names or fields, such as data.z or req->output.');
}
module.exports = { command, selector };
