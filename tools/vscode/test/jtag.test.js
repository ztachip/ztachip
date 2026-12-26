// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs');
const os = require('node:os');
const jtag = require('../jtag');
const project = require('../project');

function saved(prefs = {}, config = {}) {
    return jtag.settings(prefs, { get: (field, fallback) => config[field] ?? fallback });
}
test('Digilent starts locally by default and respects an existing manual or remote setup', () => {
    const defaults = saved();
    assert.deepEqual(jtag.connection(defaults), {
        endpoint: 'localhost:3333', auto: true, env: { ZTA_JTAG_KHZ: '30000' },
    });
    const ext = saved({}, { openOCD: 'fpga.local:3337' });
    assert.deepEqual(jtag.connection(ext), { endpoint: 'fpga.local:3337', auto: false, env: {} });
    assert.equal(saved({}, { autoOpenOCD: false }).profile, 'external');
    assert.throws(() => jtag.change(defaults, 'endpoint', 'bad host:3333'));
    for (const value of ['0', '65536', '3333; exit', '-1'])
        assert.throws(() => jtag.change(defaults, 'port', value));
    assert.throws(() => jtag.change(defaults, 'speed', '30001'));
    assert.throws(() => jtag.change(defaults, 'reset', 'resume'));
});
test('Only Digilent channel B is automatic, matched by board serial rather than tty number', (t) => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'zta-uart-'));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    const dev = path.join(dir, 'dev'), sys = path.join(dir, 'tty');
    fs.mkdirSync(dev);
    for (const [name, serial, channel, product] of [
        ['ttyUSB3', 'first', '00'], ['ttyUSB4', 'first', '01'],
        ['ttyUSB7', 'second', '01'], ['ttyACM0', 'other', '01', 'Different USB adapter'],
    ]) {
        fs.writeFileSync(path.join(dev, name), '');
        const usb = path.join(sys, name);
        fs.mkdirSync(path.join(usb, 'device'), { recursive: true });
        fs.writeFileSync(path.join(usb, 'device', 'bInterfaceNumber'), channel);
        for (const [key, value] of Object.entries({
            idVendor: '0403', idProduct: '6010', product: product || 'Digilent USB Device', serial,
        })) fs.writeFileSync(path.join(usb, key), value + '\n');
    }
    const ports = jtag.devices(dev, sys);
    assert.equal(ports.length, 3);
    assert.deepEqual(jtag.candidates(ports, saved()).map((x) => x.serial), ['first', 'second']);
    const prefs = jtag.change(saved(), 'adapter', 'second', ports);
    assert.equal(jtag.candidates(ports, prefs)[0].file, path.join(dev, 'ttyUSB7'));
    assert.equal(jtag.connection(prefs).env.ZTA_JTAG_SERIAL, 'second');
    assert.deepEqual(jtag.candidates(ports, saved({ profile: 'custom' })), []);
    assert.throws(() => jtag.change(prefs, 'adapter', 'other', ports));
});
test('Custom configuration and executable are passed separately, with an independent port', () => {
    const prefs = saved({ profile: 'custom', port: '3349', binary: process.execPath });
    assert.throws(() => jtag.connection(prefs), /configuration/);
    const file = path.resolve(__dirname, '../../openocd/soc_init.cfg');
    assert.deepEqual(jtag.connection({ ...prefs, file }), {
        auto: true, endpoint: '127.0.0.1:3349',
        env: { ZTA_OPENOCD_CONFIG: file, ZTA_OPENOCD_BIN: process.execPath },
    });
});
test('Launch and debug apply the same board reset policy before firmware download', () => {
    for (const reset of ['reset halt', 'halt', 'none']) {
        const endpoint = '127.0.0.1:3349';
        const config = project.debugConfig({ target: 'fpga' }, '/sdk', 'app', 'gdb', endpoint, '', '', reset);
        assert.equal(config.miDebuggerServerAddress, endpoint);
        for (const commands of [config.postRemoteConnectCommands.map((c) => c.text), project.boardRun(endpoint, reset)]) {
            const download = commands.indexOf('-target-download');
            assert.ok(download > 0);
            const monitor = commands.slice(0, download).filter((x) => x.includes('monitor '));
            assert.deepEqual(monitor, reset === 'none' ? [] : ['-interpreter-exec console "monitor ' + reset + '"']);
        }
    }
});
