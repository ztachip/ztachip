// The guides, section links and commands also work without JavaScript.
(() => {
    const menu = document.querySelector('aside details');
    const narrow = matchMedia('(max-width:900px)');
    const links = [...menu.querySelectorAll('a')];
    const sections = links.map(a => document.getElementById(a.hash.slice(1)));
    let active;
    function highlight() {
        const y = parseFloat(getComputedStyle(document.documentElement).scrollPaddingTop) + 32;
        let index = 0;
        sections.forEach((section, i) => {
            if (section.getBoundingClientRect().top <= y) index = i;
        });
        if (innerHeight + scrollY >= document.documentElement.scrollHeight - 2)
            index = links.length - 1;
        if (active === links[index]) return;
        active?.removeAttribute('aria-current');
        active = links[index];
        active.setAttribute('aria-current', 'location');
        if (!narrow.matches) {
            const aside = menu.parentElement;
            const box = aside.getBoundingClientRect(), link = active.getBoundingClientRect();
            if (!index) aside.scrollTop = 0;
            else if (link.bottom > box.bottom) aside.scrollTop += link.bottom - box.bottom + 18;
            else if (link.top < box.top) aside.scrollTop += link.top - box.top - 18;
        }
    }
    function layout() {
        menu.open = !narrow.matches;
        highlight();
    }
    layout();
    narrow.addEventListener('change', layout);
    window.addEventListener('scroll', highlight, {passive: true});
    window.addEventListener('load', highlight);
    window.addEventListener('resize', highlight);
    document.addEventListener('click', event => {
        if (narrow.matches && !event.target.closest('aside summary')) menu.open = false;
    });
    document.addEventListener('keydown', event => {
        if (event.key === 'Escape' && narrow.matches && menu.open) {
            menu.open = false;
            menu.querySelector('summary').focus();
        }
    });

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
        viewer.setAttribute('aria-label', 'Enlarged illustration');
        document.body.append(viewer);
        viewer.onclick = () => viewer.close();
        document.querySelectorAll('.photo img').forEach(img => {
            const zoom = document.createElement('button');
            zoom.className = 'zoom';
            zoom.title = 'Enlarge image';
            zoom.setAttribute('aria-label', 'Enlarge image. ' + img.alt);
            img.before(zoom);
            zoom.append(img);
            zoom.onclick = () => {
                const large = img.cloneNode();
                large.removeAttribute('width');
                viewer.replaceChildren(close, large);
                viewer.showModal();
            };
        });
    }
    let folded;
    window.addEventListener('beforeprint', () => {
        folded = document.querySelectorAll('main details:not([open])');
        folded.forEach(section => { section.open = true; });
    });
    window.addEventListener('afterprint', () => folded?.forEach(section => { section.open = false; }));
})();
