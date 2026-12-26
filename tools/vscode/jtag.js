// SPDX-License-Identifier: Apache-2.0
'use strict';
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { address } = require('./project');

const local = (endpoint) => /^(localhost|127\.0\.0\.1):3333$/.test(endpoint);
const rates = ['30000', '15000', '10000', '5000', '1000'];
function read(dir, name) {
    try {
        return fs.readFileSync(path.join(dir, name), 'utf8').trim();
    } catch {
        return ''; // Hot unplug or a non-USB device.
    }
}

// ttyUSB numbering depends on other adapters. Match the FT2232 interface
// number instead. Channel A is OpenOCD, channel B is the board UART.
function devices(dev = '/dev', tty = '/sys/class/tty') {
    const result = [];
    for (const name of fs.readdirSync(dev).filter((n) => /^tty(?:USB|ACM)\d+$/.test(n)).sort()) {
        const file = path.join(dev, name);
        let dir;
        try {
            dir = fs.realpathSync(path.join(tty, name, 'device'));
        } catch {
            result.push({ file });
            continue;
        }
        let channel = '';
        while (dir !== path.dirname(dir) && !channel) {
            channel = read(dir, 'bInterfaceNumber');
            dir = path.dirname(dir);
        }
        const digilent = read(dir, 'idVendor') === '0403' && read(dir, 'idProduct') === '6010' &&
            read(dir, 'product') === 'Digilent USB Device';
        if (digilent && channel !== '01') continue;
        result.push({ file, digilent, serial: read(dir, 'serial') });
    }
    return result;
}

function settings(saved, config) {
    const endpoint = config.get('openOCD', 'localhost:3333');
    return {
        profile: config.get('autoOpenOCD', true) && local(endpoint) ? 'digilent' : 'external',
        endpoint, speed: '30000', adapter: '', file: '', binary: '', port: '3333', reset: 'reset halt', ...saved,
    };
}

function change(prefs, field, value, ports) {
    if (typeof value !== 'string') throw Error('Invalid JTAG preference.');
    switch (field) {
        case 'profile':
            if (!['digilent', 'external', 'custom'].includes(value)) throw Error('Choose a JTAG profile.');
            break;
        case 'endpoint':
            value = address(value.trim());
            break;
        case 'port':
            value = value.trim();
            if (!/^\d{1,5}$/.test(value) || +value < 1 || +value > 65535) throw Error('Use a port from 1 to 65535.');
            value = String(+value);
            break;
        case 'reset':
            if (!['reset halt', 'halt', 'none'].includes(value)) throw Error('Unsupported reset mode.');
            break;
        case 'speed':
            if (!rates.includes(value)) throw Error('Choose a supported JTAG clock.');
            break;
        case 'adapter':
            if (value && !ports.some((p) => p.digilent && p.serial === value)) throw Error('Refresh devices.');
            break;
        default:
            throw Error('Unknown JTAG setting.');
    }
    return { ...prefs, [field]: value };
}

function connection(prefs) {
    const env = {};
    if (prefs.profile === 'external') return { endpoint: address(prefs.endpoint), auto: false, env };
    if (prefs.profile === 'custom') {
        if (!prefs.file || !fs.statSync(prefs.file, { throwIfNoEntry: false })?.isFile())
            throw Error('Select a board configuration file in the ZTA JTAG tab.');
        env.ZTA_OPENOCD_CONFIG = prefs.file;
        if (prefs.binary) {
            fs.accessSync(prefs.binary, fs.constants.X_OK);
            env.ZTA_OPENOCD_BIN = prefs.binary;
        }
        return { endpoint: address('127.0.0.1:' + prefs.port), auto: true, env };
    } else {
        env.ZTA_JTAG_KHZ = prefs.speed;
        if (prefs.adapter) env.ZTA_JTAG_SERIAL = prefs.adapter;
    }
    return { endpoint: 'localhost:3333', auto: true, env };
}

function candidates(ports, prefs) {
    if (prefs.profile !== 'digilent') return [];
    return ports.filter((p) => p.digilent && (!prefs.adapter || prefs.adapter === p.serial));
}

function logPath(prefs) {
    const port = prefs.profile === 'custom' ? prefs.port : '3333';
    return path.join(process.env.XDG_CACHE_HOME || path.join(os.homedir(), '.cache'), 'ztachip', 'openocd-' + port + '.log');
}

module.exports = { devices, settings, change, connection, candidates, logPath };
