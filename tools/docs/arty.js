// The site's shared toolbar and pager handle all navigation.
(() => {
    document.querySelectorAll('pre[data-lang]').forEach(pre => {
        const snippet = document.createElement('div');
        const bar = document.createElement('div');
        const copy = document.createElement('button');
        snippet.className = 'snippet';
        bar.textContent = pre.dataset.lang === 'tcl' ? 'Vivado Tcl Console' : 'Ubuntu Terminal';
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

    // Keep diagrams readable at their native resolution without loading other assets.
    if (typeof HTMLDialogElement !== 'undefined') {
        const viewer = document.createElement('dialog');
        const close = document.createElement('button');
        close.textContent = 'Close';
        const imageArea = document.createElement('div');
        viewer.append(close, imageArea);
        viewer.setAttribute('aria-label', 'Enlarged illustration');
        document.body.append(viewer);
        viewer.onclick = () => viewer.close();
        document.querySelectorAll('.photo img, .action img[data-focus]').forEach(img => {
            const zoom = document.createElement('button');
            zoom.className = 'zoom';
            zoom.title = 'Enlarge image';
            zoom.setAttribute('aria-label', 'Enlarge image. ' + img.alt);
            img.before(zoom);
            zoom.append(img);
            zoom.onclick = () => {
                const large = img.cloneNode();
                large.removeAttribute('width');
                // Leave room for both the icon and its label in a narrow dialog.
                if (img.closest('.action')) {
                    large.style.maxWidth = 'max(100%, ' + Math.round(img.naturalWidth * 0.68) + 'px)';
                }
                // On small screens, open the image at the highlighted control.
                // data-focus gives its horizontal and vertical position in percent.
                const [x, y] = (img.dataset.focus || '0 0').split(' ').map(Number);
                large.onload = () => {
                    imageArea.scrollTo(large.width * x / 100 - imageArea.clientWidth / 2,
                                       large.height * y / 100 - imageArea.clientHeight / 2);
                };
                imageArea.replaceChildren(large);
                viewer.showModal();
            };
        });
    }
    let folded;
    window.addEventListener('beforeprint', () => {
        folded = document.querySelectorAll('.main details:not([open])');
        folded.forEach(section => { section.open = true; });
    });
    window.addEventListener('afterprint', () => folded?.forEach(section => { section.open = false; }));
})();
