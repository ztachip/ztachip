// SPDX-License-Identifier: Apache-2.0
'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs/promises');
const os = require('node:os');
const exec = require('node:util').promisify(require('node:child_process').execFile);
const { generate, listModels, tftpFolder } = require('../models');

test('Model tab lists All first, makes TFTP optional and locks during generation', async () => {
    const media = path.join(__dirname, '../media');
    const html = await fs.readFile(path.join(media, 'view.html'), 'utf8');
    assert.match(html, /<select id="modelList" size="[2-9]" disabled>/);
    assert.equal(html.match(/type="checkbox"/g).length, 1);
    const controls = {};
    for (const [, id] of html.matchAll(/ id="([\w-]+)"/g)) controls[id] = {
        dataset: {}, classList: { toggle() {} }, querySelector: () => ({}), querySelectorAll: () => [],
        replaceChildren(...children) { this.children = children; }, setAttribute() {}, focus() {},
    };
    let receive;
    const sent = [];
    require('node:vm').runInNewContext(await fs.readFile(path.join(media, 'view.js'), 'utf8'), {
        acquireVsCodeApi: () => ({ postMessage(m) { sent.push(m); } }),
        document: { getElementById: (id) => controls[id] },
        window: { addEventListener: (_, handler) => { receive = handler; } },
        Option: class { constructor(caption, value) { Object.assign(this, { caption, value }); } },
    });
    const data = { type: 'state', selection: { mode: 'bare-metal', target: 'pc-sim' },
        targets: require('../project').modes, kernels: [] };
    receive({ data });
    assert(controls.jtagTab.hidden);
    controls.boardTabs.onkeydown({ key: 'ArrowRight', preventDefault() {} });
    assert(!controls.modelPane.hidden && controls.properties.hidden);
    assert.equal(sent.at(-1).type, 'listModels');
    assert(controls.generate.disabled);
    const reply = { type: 'modelList', request: sent.at(-1).request, names: ['mobilenetv3', 'smolVLM2', 'yolov10'] };
    receive({ data: reply });
    const rows = controls.modelList.children;
    assert.deepEqual(rows.map((row) => row.caption), ['All models', 'mobilenetv3', 'smolVLM2', 'yolov10']);
    assert.equal(controls.modelList.size, 4);
    assert.equal(controls.modelList.value, 'all');
    assert(controls.tftpFields.hidden && !controls.generate.disabled);
    controls.generate.onclick();
    assert.equal(sent.at(-1).model, 'all');
    assert.equal(sent.at(-1).value, undefined);
    controls.modelList.value = rows[1].value;
    controls.tftp.checked = true;
    controls.tftp.onchange();
    assert(!controls.tftpFields.hidden && controls.generate.disabled);
    controls.tftpDir.value = '/shared path';
    controls.tftpDir.oninput();
    controls.tftpDir.onchange();
    assert.equal(sent.at(-1).type, 'modelFolder');
    assert(!controls.generate.disabled);
    controls.generate.onclick();
    assert.equal(sent.at(-1).type, 'generate');
    assert.equal(sent.at(-1).value, '/shared path');
    assert.equal(sent.at(-1).model, 'mobilenetv3');
    receive({ data: { ...data, panelAction: 'model', tftpDir: '/shared path' } });
    assert(controls.generate.disabled && controls.tftpDir.disabled);
    assert(controls.modelList.disabled && controls.tftp.disabled);
    receive({ data: { ...data, selection: { ...data.selection, target: 'fpga' },
        jtag: { devices: [], profile: 'digilent' }, tftpDir: '/shared path' } });
    assert(!controls.jtagTab.hidden && !controls.modelPane.hidden);
    assert.equal(controls.tftpDir.value, '/shared path');
    assert(!controls.generate.disabled);
    controls.tftp.checked = false;
    controls.tftp.onchange();
    controls.generate.onclick();
    assert.equal(sent.at(-1).value, undefined); // Ignore a remembered folder when unchecked.
    controls.projectTab.onclick();
    assert(controls.modelPane.hidden && !controls.properties.hidden);
    controls.modelTab.onclick();
    receive({ data: reply }); // A late response to the previous request cannot unlock Generate.
    assert(controls.generate.disabled);
    receive({ data: { ...reply, request: sent.at(-1).request } });
    assert.equal(controls.modelList.value, 'mobilenetv3');
    controls.jtagTab.onclick();
    assert(!controls.jtagPane.hidden);
    receive({ data });
    assert(controls.jtagPane.hidden && !controls.properties.hidden);
});

test('Generate uses current model folders, builds before copying and skips PC files', async (t) => {
    const root = await fs.mkdtemp(path.join(os.tmpdir(), 'zta-model-'));
    t.after(() => fs.rm(root, { recursive: true, force: true }));
    const cwd = path.join(root, 'SW/models');
    const dest = path.join(root, 'Shared folder $data');
    await fs.mkdir(path.join(cwd, 'tools'), { recursive: true });
    for (const file of ['Makefile', 'tools/deploy.py'])
        await fs.copyFile(path.resolve(__dirname, '../../../SW/models', file), path.join(cwd, file));
    async function model(name) {
        const folder = path.join(cwd, name);
        await fs.mkdir(folder, { recursive: true });
        await fs.writeFile(path.join(folder, 'Makefile'), 'build:\n' +
            '\t@test "$(TARGET)" = both\n\t@mkdir -p generated\n' +
            '\t@echo $(MODEL) > generated/' + name.toUpperCase() + '.ZUF\n' +
            '\t@echo PC > generated/' + name.toUpperCase() + '_PC.ZUF\n');
    }
    await model('first');
    let stdout, stderr;
    const v = {
        // No notification API is available. Progress and results belong in Terminal.
        tasks: {
            onDidEndTaskProcess(fn) { this.end = fn; return { dispose() {} }; },
            async executeTask(task) {
                const { cmd, args, options } = task.process;
                assert.equal(cmd, 'bash');
                assert.equal(task.presentationOptions.reveal, v.TaskRevealKind.Always);
                assert.equal(task.presentationOptions.panel, v.TaskPanelKind.Dedicated);
                assert(task.presentationOptions.focus && task.presentationOptions.close === false);
                assert.equal(options.cwd, cwd);
                const execution = {};
                let exitCode = 0;
                try {
                    ({ stdout, stderr } = await exec(cmd, args, {
                        ...options, env: { ...process.env, TFTP_DIR: dest, ...options.env },
                    }));
                } catch (e) {
                    ({ stdout, stderr } = e);
                    exitCode = e.code;
                }
                this.end({ execution, exitCode });
                return execution;
            },
        },
        Task: class {
            constructor(definition, folder, name, source, process) { Object.assign(this, { definition, process }); }
        },
        ProcessExecution: class {
            constructor(cmd, args, options) { Object.assign(this, { cmd, args, options }); }
        },
        TaskRevealKind: { Always: 1 }, TaskPanelKind: { Dedicated: 2 },
    };
    const folder = { uri: { fsPath: root } };
    const run = (id, dir) => generate(v, folder, id, dir);
    assert.deepEqual(await listModels(folder), ['first']);
    await assert.rejects(run('first\ninvalid'), /Select a model/);
    assert.equal(await run('all'), true);
    assert.match(stdout, /Generating models for PC Sim and FPGA/);
    assert.match(stdout.trimEnd(), /MODEL GENERATION COMPLETED SUCCESSFULLY$/);
    assert.doesNotMatch(stdout, /TFTP|copied/i);
    await fs.access(path.join(cwd, 'first/generated/FIRST_PC.ZUF'));
    await assert.rejects(fs.access(dest));
    await model('secondCNN');
    assert.deepEqual(await listModels(folder), ['first', 'secondCNN']);
    await run('secondCNN', dest);
    assert.deepEqual(await fs.readdir(dest), ['SECONDCNN.ZUF']);
    assert(stdout.includes(dest));
    assert.match(stdout, /Generating models[\s\S]*Copying FPGA[\s\S]*SECONDCNN\.ZUF -> /);
    assert.match(stdout.trimEnd(), /MODEL GENERATION COMPLETED SUCCESSFULLY$/);
    await run('all', dest);
    assert.deepEqual((await fs.readdir(dest)).sort(), ['FIRST.ZUF', 'SECONDCNN.ZUF']);
    const file = path.join(dest, 'FIRST.ZUF');
    await fs.writeFile(file, 'keep');
    assert.equal(await run('first', file), false);
    assert.match(stdout, /Copying FPGA/);
    assert.match(stderr, /MODEL GENERATION FAILED \(exit [1-9]/);
    assert.doesNotMatch(stdout, /COMPLETED SUCCESSFULLY/);
    await fs.writeFile(path.join(cwd, 'secondCNN/Makefile'), 'build:\n\t@false\n');
    assert.equal(await run('all', dest), false);
    assert.doesNotMatch(stdout, /Copying FPGA|COMPLETED SUCCESSFULLY/);
    assert.match(stderr, /MODEL GENERATION FAILED \(exit [1-9]/);
    assert.equal(await fs.readFile(file, 'utf8'), 'keep');
});

test('TFTP folder validation handles home paths and rejects ambiguous destinations', () => {
    assert.equal(tftpFolder('~/models'), path.join(os.homedir(), 'models'));
    for (const bad of ['', '  ', '../models', '/bad\npath', null]) assert.throws(() => tftpFolder(bad));
});

test('MobileNetV3 is discoverable and stays on TFTP even with stale staging files', async (t) => {
    const checkout = path.resolve(__dirname, '../../..');
    const names = await listModels({ uri: { fsPath: checkout } });
    assert(names.includes('mobilenetv3') && names.includes('yolov10'));

    // Keep developer exports and real server folders untouched. Use the real
    // deployment scripts with two tiny payloads and no converter downloads.
    const root = await fs.mkdtemp(path.join(os.tmpdir(), 'zta-tftp-'));
    t.after(() => fs.rm(root, { recursive: true, force: true }));
    const sw = path.join(root, 'SW');
    const cwd = path.join(sw, 'models');
    for (const file of ['models/Makefile', 'models/tools/deploy.py', 'fs/embed.py',
                        'models/mobilenetv3/TFTP_ONLY']) {
        const to = path.join(sw, file);
        await fs.mkdir(path.dirname(to), { recursive: true });
        await fs.copyFile(path.join(checkout, 'SW', file), to);
    }
    for (const id of ['mobilenetv3', 'yolov10']) {
        const folder = path.join(cwd, id);
        await fs.mkdir(path.join(folder, 'generated'), { recursive: true });
        await fs.writeFile(path.join(folder, 'Makefile'), 'build:\n\t@true\n');
        await fs.writeFile(path.join(folder, 'generated', id.toUpperCase()+'.ZUF'), id);
    }
    const served = path.join(root, 'Server root');
    const staged = path.join(sw, 'fs', 'models');
    const env = { ...process.env, TFTP_DIR: served };
    delete env.OUT_DIR;
    const run = (...args) => exec('make', args, { cwd, env });
    await run('tftp', 'MODEL=mobilenetv3');
    assert.deepEqual(await fs.readdir(served), ['MOBILENETV3.ZUF']);
    assert.equal(await fs.readFile(path.join(served, 'MOBILENETV3.ZUF'), 'utf8'), 'mobilenetv3');
    await assert.rejects(run('embed', 'MODEL=mobilenetv3'), /served over TFTP/);
    await run('embed', 'MODEL=all');
    assert.deepEqual(await fs.readdir(staged), ['YOLOV10.ZUF']);
    const stale = path.join(staged, 'MOBILENETV3.ZUF');
    await fs.writeFile(stale, 'old');
    await exec('python3', ['fs/embed.py', 'table.h', '--models', 'yes'], { cwd: sw });
    const table = await fs.readFile(path.join(sw, 'table.h'), 'utf8');
    assert.match(table, /YOLOV10\.ZUF/);
    assert.doesNotMatch(table, /MOBILENETV3/);
    assert.equal(await fs.readFile(stale, 'utf8'), 'old');
});
