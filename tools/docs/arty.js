// Retain the standard toolbar, contents links, section arrows and footer.
// The few optional steps use a second copy of the normal forward button.
(() => {
    const bar = document.querySelector('.pagerbar');
    if (!bar) return;
    const back = document.getElementById('pgprev');
    const next = document.getElementById('pgnext');
    const count = document.getElementById('pgcount');
    const alternate = next.cloneNode(true);
    alternate.id = 'pgalt';
    alternate.querySelector('.lbl').removeAttribute('id');
    bar.append(alternate);
    history.scrollRestoration = 'manual';
    back.onclick = () => {
        if (history.state?.guide) return history.back();
        // From a bookmark, step back without creating a new forward visit.
        const prior = document.querySelector('.sec.on').previousElementSibling;
        const heading = prior?.querySelector('h2, h3, h4');
        if (heading) location.replace('#' + heading.id);
    };

    const side = document.querySelector('.side');
    for (const list of side.querySelectorAll('ul ul')) {
        const item = list.previousElementSibling;
        const link = item?.querySelector('a');
        if (!link) continue;
        item.append(list);
        const toggle = document.createElement('button');
        toggle.className = 'fold';
        list.id = 'items-' + link.hash.slice(1);
        toggle.setAttribute('aria-controls', list.id);
        const expand = open => {
            list.hidden = !open;
            toggle.setAttribute('aria-expanded', String(open));
            toggle.setAttribute('aria-label', (open ? 'Collapse ' : 'Expand ') + link.textContent);
        };
        toggle.onclick = () => expand(list.hidden);
        item.prepend(toggle);
        expand(false);
    }
    // Short button labels for small screens. The full titles stay in Contents.
    const destinations = {
        '4-open-the-ztachip-panel': 'Open ZTACHIP',
        '5-tutorials': 'Tutorials',
        '51-bare-metal-camera-demo': 'Bare metal camera',
        '52-micropython-camera-demo': 'MicroPython camera',
        '53-bare-metal-visual-chatbot': 'Visual chatbot',
        '532-start-the-tftp-server': 'TFTP setup',
        '533-use-the-chatbot': 'Run the chatbot',
        '54-visual-chatbot-integrated-with-micropython': 'MicroPython chat',
        '55-simulate-ztachip-on-pc': 'PC Sim',
        '56-debug-kernel-functions-with-the-hw-simulator': 'HW simulator',
        '561-build-and-set-a-breakpoint': 'Set a breakpoint',
        '562-read-zta-activity': 'ZTA Activity',
        '563-inspect-pcore-scratch-and-ddr': 'Inspect memory',
        '564-verify-all-results': 'Verify results',
        '6-from-idea-to-product': 'From idea to product'
    };
    function refresh() {
        const current = document.querySelector('.sec.on');
        const target = document.getElementById(location.hash.slice(1));
        const methods = current.querySelectorAll('.method');
        if (methods.length) {
            const selected = target?.closest('.method') || methods[0];
            for (const method of methods) method.hidden = method !== selected;
            if (selected.contains(target)) window.scrollTo(0, 0);
        }
        const options = current.querySelectorAll('.alternatives a');
        back.querySelector('.lbl').textContent = 'Back';
        if (history.state?.guide) back.classList.remove('off');
        back.disabled = back.classList.contains('off');
        const heading = current.nextElementSibling?.querySelector('h2, h3, h4');
        next.hidden = !heading;
        if (heading) {
            const destination = destinations[heading.id] || heading.textContent;
            next.querySelector('.lbl').textContent = options[0]?.textContent || 'Next · ' + destination;
        }
        alternate.hidden = options.length < 2;
        if (!alternate.hidden) {
            alternate.querySelector('.lbl').textContent = options[1].textContent;
            alternate.onclick = () => options[1].click();
        }
        side.querySelector('[aria-current]')?.removeAttribute('aria-current');
        const active = side.querySelector('a.here');
        if (!active) return;
        active.setAttribute('aria-current', 'page');
        for (let item = active.parentElement.parentElement; item && item !== side; item = item.parentElement) {
            const fold = item.querySelector(':scope > .fold[aria-expanded="false"]');
            if (fold) fold.click();
        }
        const y = active.getBoundingClientRect().top;
        if (side.clientHeight && (y < 55 || y > side.clientHeight - 30)) {
            side.scrollTop += y - side.clientHeight / 2;
        }
    }
    // A contents link may select a different method on this very page.
    document.addEventListener('click', event => {
        if (event.target.closest('a[href^="#"]')) refresh();
    });
    // The shared pager updates this count on direct links, arrows and Back.
    new MutationObserver(refresh).observe(count, {childList:true});
    refresh();
})();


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
})();
