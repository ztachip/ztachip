// SPDX-License-Identifier: Apache-2.0
'use strict';
const path = require('node:path');
const os = require('node:os');
const exec = require('node:util').promisify(require('node:child_process').execFile);
const { beforeLaunch } = require('./native');

function tftpFolder(value) {
    const input = typeof value === 'string' ? value.trim() : '';
    const folder = input.startsWith('~/') ? path.join(os.homedir(), input.slice(2)) : input;
    if (!path.isAbsolute(folder) || /[\x00\r\n]/.test(folder))
        throw Error('Enter the full path to your TFTP folder or choose it with Browse.');
    return folder;
}

const modelId = /^[A-Za-z0-9_-]{1,63}$/;
const modelRoot = (folder) => path.join(folder.uri.fsPath, 'SW', 'models');

async function listModels(folder) {
    // Ask Make each time the Model tab opens, including after a new model is added.
    const { stdout } = await exec('make', ['--no-print-directory', '-s', 'list-models'], {
        cwd: modelRoot(folder), timeout: 15000,
    });
    const names = stdout.trim().split(/\r?\n/);
    if (!names.every((name) => modelId.test(name) && name !== 'all'))
        throw Error('Check the model folders and Makefiles in SW/models.');
    return names;
}

async function generate(v, workspaceFolder, id, value) {
    const directory = value === undefined ? '' : tftpFolder(value);
    // The webview supplies only a literal ID. Make checks that it still exists.
    if (typeof id !== 'string' || !modelId.test(id)) throw Error('Select a model in ZTA Control.');
    // An unchecked box must skip deployment even if the user's environment
    // already defines TFTP_DIR. Never interpolate a shared path into a shell.
    const args = [path.join(__dirname, 'model.sh'), id];
    if (directory) args.push('--tftp');
    const task = new v.Task(
        { type: 'ztachip', action: 'model' }, workspaceFolder, 'Generate models', 'ZTACHIP',
        new v.ProcessExecution('bash', args, { cwd: modelRoot(workspaceFolder), env: { TFTP_DIR: directory } }),
        [],
    );
    task.presentationOptions = {
        reveal: v.TaskRevealKind.Always, focus: true, panel: v.TaskPanelKind.Dedicated,
        clear: true, close: false, echo: false, showReuseMessage: false,
    };
    // The task terminal owns progress, cancellation and the final result.
    // Keep the form locked until the process exits, even on fast failures.
    return beforeLaunch(v.tasks, task);
}

module.exports = { generate, listModels, tftpFolder };
