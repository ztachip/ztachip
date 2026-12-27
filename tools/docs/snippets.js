// Label a snippet with the environment that accepts its contents.
(() => {
    const labels = { tcl: 'Vivado Tcl Console', gdb: 'GDB', python: 'MicroPython', json: 'JSON output' };
    if (document.querySelector('.agent-links')) labels.bash = 'Bash';
    document.querySelectorAll('pre[data-lang]').forEach(pre => {
        const snippet = document.createElement('div');
        const bar = document.createElement('div');
        const copy = document.createElement('button');
        snippet.className = 'snippet';
        bar.textContent = labels[pre.dataset.lang] || 'Ubuntu Terminal';
        copy.textContent = 'Copy';
        copy.setAttribute('aria-live', 'polite');
        let reset;
        copy.onclick = async () => {
            const code = pre.querySelector('code');
            try {
                await navigator.clipboard.writeText(code.textContent);
                copy.textContent = 'Copied';
            } catch {
                const range = document.createRange();
                range.selectNodeContents(code);
                getSelection().removeAllRanges();
                getSelection().addRange(range);
                copy.textContent = 'Press Ctrl+C';
            }
            clearTimeout(reset);
            reset = setTimeout(() => { copy.textContent = 'Copy'; }, 2400);
        };
        pre.before(snippet);
        bar.append(copy);
        snippet.append(bar, pre);
    });
})();
