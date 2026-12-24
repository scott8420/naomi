// The preview's half that runs in the page: puts in the new text without
// disturbing the rest, and keeps the two sides at the same place.
//
// It runs in a world of its own ("naomi"), where the page's scripts, if they
// are allowed at all, can neither see it nor call it. PreviewPane.cpp puts
// `const GEN = n;` in front: a page on its way out must not be taken for the
// one that replaces it.
//
// A place is three numbers: the line at the top, how far into the last screenful
// (0 to 1), and how far down in all (0 to 1). Markdown goes by the first two,
// a page of HTML, whose lines mean nothing, by the third.
(() => {
    const tell = (...words) => webkit.messageHandlers.naomi.postMessage([GEN, ...words].join(' '));
    const root = () => document.scrollingElement || document.documentElement;
    const room = () => Math.max(0, root().scrollHeight - window.innerHeight);
    const mix = (a, b, t) => a + (b - a) * t;

    let marks = [];      // {el, line}, the lines growing
    let total = 1;       // lines in the text
    let ours = -1;       // where we last scrolled to: not news
    let place = null;    // the last place the text asked for, until the reader scrolls here

    const top = el => el.getBoundingClientRect().top + root().scrollTop;

    // The last mark that `before` holds for, by halves; -1 if none.
    const last = before => {
        let low = -1, high = marks.length;
        while (high - low > 1) {
            const mid = (low + high) >> 1;
            if (before(marks[mid])) low = mid; else high = mid;
        }
        return low;
    };
    const edge = (i, what) => {
        if (i < 0) return what === 'line' ? 1 : 0;
        if (i >= marks.length) return what === 'line' ? total + 1 : root().scrollHeight;
        return what === 'line' ? marks[i].line : i === 0 ? 0 : top(marks[i].el);   // the first has the margin above it
    };
    const between = (i, value, from, to) => {
        const a = edge(i, from), b = edge(i + 1, from);
        const t = b > a ? Math.min(1, Math.max(0, (value - a) / (b - a))) : 0;
        return mix(edge(i, to), edge(i + 1, to), t);
    };

    const target = p => {
        if (!marks.length || p.part === 0) return p.part * room();
        const y = between(last(m => m.line <= p.line), p.line, 'line', 'y');
        return mix(Math.min(y, room()), room(), p.tail);
    };
    const follow = () => {
        if (!place) return;
        const y = Math.round(target(place));
        ours = Math.min(y, room());
        if (Math.abs(root().scrollTop - y) >= 1) root().scrollTo({top: y, behavior: 'instant'});
    };

    addEventListener('scroll', event => {
        if (event.target !== document) return;       // a wide table's own
        const y = root().scrollTop;
        if (Math.abs(y - ours) < 2) return;
        ours = -1;
        place = null;                                // the reader leads now
        const max = room();
        const line = marks.length && y > 0 ? between(last(m => top(m.el) <= y), y, 'y', 'line') : 1;
        const start = Math.max(0, max - window.innerHeight);
        const tail = max > start ? Math.min(1, Math.max(0, (y - start) / (max - start))) : 0;
        tell('scroll', marks.length ? line : 0, tail, max > 0 ? y / max : 0);
    }, {passive: true});
    // Pictures arrive late, and the window changes width.
    new ResizeObserver(follow).observe(document.documentElement);

    globalThis.naomi = {
        // Only the pieces that differ are replaced: pictures don't blink, and a
        // selection further down survives.
        update(html, lines, count) {
            const page = document.querySelector('main');
            const t = document.createElement('template');
            t.innerHTML = html;
            const was = [...page.childNodes], now = [...t.content.childNodes];
            let a = 0, b = 0;
            const most = Math.min(was.length, now.length);
            while (a < most && was[a].isEqualNode(now[a])) ++a;
            while (b < most - a && was[was.length - 1 - b].isEqualNode(now[now.length - 1 - b])) ++b;
            const next = b ? was[was.length - b] : null;
            for (const el of was.slice(a, was.length - b)) el.remove();
            for (const el of now.slice(a, now.length - b)) page.insertBefore(el, next);

            total = count;
            marks = [];
            const all = page.querySelectorAll('[data-naomi-line]');
            if (all.length === lines.length) {     // if not, HTML in the text swallowed some: go by the third number
                let line = 0;
                all.forEach((el, i) => { if (lines[i] > line) marks.push({el, line: line = lines[i]}); });
            }
            follow();
            tell('done');
        },
        scroll(line, tail, part) {
            place = {line, tail, part};
            follow();
        },
        paint(css) { const el = document.getElementById('palette'); if (el) el.textContent = css; },
        go(id) {
            const el = document.getElementById(id) || document.getElementById(id.toLowerCase()) || document.getElementsByName(id)[0];
            place = null;
            if (el) el.scrollIntoView({behavior: 'instant'});
        },
        // An SVG alone in the window: as large as the pane, on a checked ground.
        fit(light, dark) {
            const svg = document.documentElement;
            if (svg.localName !== 'svg') return;
            if (getComputedStyle(svg).backgroundColor === 'rgba(0, 0, 0, 0)')
                svg.style.background = `repeating-conic-gradient(${light} 0 25%, ${dark} 0 50%) 0 0 / 20px 20px`;
            const size = name => { const v = svg[name] && svg[name].baseVal; return v && v.unitType !== 2 ? v.value : 0; };
            const w = size('width'), h = size('height');
            if (!svg.hasAttribute('viewBox') && w > 0 && h > 0) svg.setAttribute('viewBox', `0 0 ${w} ${h}`);
            if (svg.hasAttribute('viewBox')) { svg.setAttribute('width', '100%'); svg.setAttribute('height', '100%'); }
        },
    };
    tell('ready');
})();
