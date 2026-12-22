// Run the actual first-party ROOT and SHIM in isolated JS contexts, with only the browser/IPC edges stubbed.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { webcrypto } from 'node:crypto';
import test from 'node:test';
import vm from 'node:vm';

const source = readFileSync(new URL('../cli/src/nui.rs', import.meta.url), 'utf8');
const embedded = name => source.match(new RegExp(`const ${name}: &str = r#"([\\s\\S]+?)"#;`))[1];
const rootSource = embedded('ROOT').split('<script>')[1].split('</script>')[0];
const shimSource = embedded('SHIM');
const ROOT = 'http://nui.localhost';
const url = 'https://shop/buy';
const flush = () => new Promise(resolve => setImmediate(resolve));

function fixture() {
    const timers = new Map(), calls = [], frames = new Map(), browser = [];
    let clock = 0, nextTimer = 1;
    const timer = {
        setTimeout(fn, delay) {
            const id = nextTimer++;
            timers.set(id, { fn, at: clock + delay });
            return id;
        },
        clearTimeout(id) { timers.delete(id); },
    };
    function tick(ms) {
        const end = clock + ms;
        for (;;) {
            const next = [...timers].filter(([, t]) => t.at <= end).sort((a, b) => a[1].at - b[1].at)[0];
            if (!next) break;
            timers.delete(next[0]);
            clock = next[1].at;
            next[1].fn();
        }
        clock = end;
    }
    const root = { URL, location: new URL(ROOT), ...timer };
    function trigger(ctx, name, data) {
        ctx.listeners.get(name)?.forEach(fn => fn(data));
    }
    function events(ctx) {
        ctx.listeners = new Map();
        ctx.addEventListener = (name, fn) => {
            if (!ctx.listeners.has(name)) ctx.listeners.set(name, []);
            ctx.listeners.get(name).push(fn);
        };
    }
    const message = (ctx, from, origin, data) => trigger(ctx, 'message', {
        source: from, origin, data, stopImmediatePropagation() {},
    });
    events(root);
    root.document = {
        createElement() {
            const frame = { style: {}, classList: { toggle() {} }, setAttribute() {}, remove() {}, focus() {} };
            frame.contentWindow = {
                postMessage(payload, to) {
                    if (to === frame.origin) queueMicrotask(() => {
                        if (frame.child) message(frame.child, frame.child.parent, ROOT, payload);
                    });
                },
            };
            return frame;
        },
        body: {
            appendChild(frame) {
                frame.origin = new URL(frame.src).origin;
                frames.set(frame.origin, frame);
            },
        },
    };
    root.ipc = { postMessage(json) {
        const item = JSON.parse(json);
        if (item.t === 'call') {
            if (root.failIpc) throw new Error('IPC closed');
            calls.push(item);
        }
    } };
    root.window = root;
    vm.runInNewContext(rootSource, root);
    const outstanding = () => vm.runInNewContext('calls.size', root);

    // A script can navigate within an iframe and get a fresh document with the same WindowProxy.
    function makeDocument(name, reuseFrame = false) {
        const origin = `https://cfx-nui-${name}`;
        if (!reuseFrame) root.__vimpPage(name, `${origin}/index.html`, origin);
        const frame = frames.get(origin);
        class Xhr extends EventTarget {
            constructor() {
                super();
                this.timeout = 0;
                this.responseType = '';
                this.nativeState = 0;
            }
            get readyState() { return this.nativeState; }
            get status() { return 0; }
            open(method, url) {
                browser.push(['open', method, url]);
                this.nativeState = 1;
                this.dispatchEvent(new Event('readystatechange'));
            }
            send(body) { browser.push(['send', body]); }
            abort() { this.nativeState = 0; browser.push(['abort']); }
            setRequestHeader(...args) { browser.push(['header', ...args]); }
        }
        class Element { setAttribute() {} }
        const child = {
            URL, Request, Response, Blob, AbortController, DOMException, Event, ProgressEvent: Event, TextDecoder, TextEncoder, Element,
            crypto: webcrypto, console: {}, XMLHttpRequest: Xhr,
            document: { readyState: 'complete' }, location: new URL(`${origin}/index.html`), ...timer,
            fetch(...args) { browser.push(['fetch', ...args]); return Promise.resolve(new Response('network')); },
        };
        events(child);
        child.window = child;
        child.parent = {
            postMessage(payload, to) {
                if (to === ROOT) queueMicrotask(() => message(root, frame.contentWindow, origin, payload));
            },
        };
        frame.child = child;
        vm.runInNewContext(shimSource.replace('__RES__', JSON.stringify(name)), child);
        tick(0);
        return child;
    }
    function sendCancel(fromName, id, gen, origin, source) {
        const frame = frames.get(`https://cfx-nui-${fromName}`);
        message(root, source || frame.contentWindow, origin || frame.origin, { __vimpCancel: 1, id, gen });
    }
    return { root, timers, calls, browser, frames, makeDocument, outstanding, sendCancel, tick, trigger };
}

function observe(xhr) {
    const record = [];
    for (const event of ['readystatechange', 'load', 'error', 'abort', 'timeout', 'loadend']) {
        xhr.addEventListener(event, () => record.push([event, xhr.readyState, xhr.status]));
    }
    return record;
}

test('fetch preserves JSON, callback addressing, response headers and empty replies', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const p = page.fetch(new Request(url, { method: 'POST', body: '{"selected":4}' }));
    await flush();
    assert.deepEqual(f.calls, [{ t: 'call', id: 1, res: 'shop', name: 'buy', body: '{"selected":4}' }]);
    f.root.__vimpReply(1, '{"ok":true}');
    const answer = await p;
    assert.equal(answer.status, 200);
    assert.equal(answer.headers.get('content-type'), 'application/json; charset=UTF-8');
    assert.deepEqual(await answer.json(), { ok: true });
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);

    const empty = page.fetch('https://cfx-nui-other/nested%2Fname', { method: 'POST', body: 'input' });
    await flush();
    assert.deepEqual(f.calls[1], { t: 'call', id: 2, res: 'other', name: 'nested/name', body: 'input' });
    f.root.__vimpReply(2, '');
    assert.deepEqual(await (await empty).json(), {});
});

test('aborted fetch is never posted, including while reading a body', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const controller = new AbortController();
    const failed = new Error('caller canceled');
    controller.abort(failed);
    await assert.rejects(page.fetch(url, { signal: controller.signal }), reason => reason === failed);

    const active = new AbortController();
    let finishBody;
    const request = { url, method: 'POST', signal: active.signal, clone: () => ({
        text: () => new Promise(ok => { finishBody = ok; }),
    }) };
    const pending = assert.rejects(page.fetch(request), { name: 'AbortError' });
    await flush();
    active.abort();
    await pending;
    assert.equal(typeof finishBody, 'function');
    finishBody('{"didNotSend":true}');
    await flush();
    assert.equal(f.calls.length, 0);
    assert.equal(f.timers.size, 0);
});

test('in-flight abort, timeout and IPC errors settle and remove root slots', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const controller = new AbortController();
    const a = assert.rejects(page.fetch(url, { signal: controller.signal }), { name: 'AbortError' });
    await flush();
    assert.equal(f.outstanding(), 1);
    controller.abort();
    await a;
    await flush();
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);
    f.root.__vimpReply(1, '{"late":true}');

    const timeout = assert.rejects(page.fetch(url), { name: 'TimeoutError' });
    await flush();
    f.tick(29999);
    assert.equal(f.outstanding(), 1);
    f.tick(1);
    await timeout;
    await flush();
    assert.equal(f.outstanding(), 0);

    f.root.failIpc = true;
    await assert.rejects(page.fetch(url), { name: 'TypeError' });
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);
});

test('XHR reload/abort/timeout emit the right events without applying late replies', async () => {
    const f = fixture(), page = f.makeDocument('shop'), xhr = new page.XMLHttpRequest();
    const events = observe(xhr);
    xhr.open('POST', url);
    xhr.timeout = 90;
    xhr.send('{}');
    assert.throws(() => xhr.send('again'), { name: 'InvalidStateError' });
    await flush();
    f.tick(89);
    assert.deepEqual(events, [['readystatechange', 1, 0]]);
    f.tick(1);
    await flush();
    assert.deepEqual(events, [['readystatechange', 1, 0], ['readystatechange', 4, 0], ['timeout', 4, 0], ['loadend', 4, 0]]);
    assert.equal(xhr.responseText, '');
    assert.equal(xhr.getResponseHeader('content-type'), null);
    assert.equal(f.outstanding(), 0);

    events.length = 0;
    xhr.open('POST', url);
    xhr.send('second');
    await flush();
    xhr.abort();
    await flush();
    assert.deepEqual(events, [['readystatechange', 1, 0], ['readystatechange', 4, 0], ['abort', 4, 0], ['loadend', 4, 0]]);
    assert.equal(xhr.readyState, 0);
    assert.equal(f.outstanding(), 0);

    events.length = 0;
    xhr.open('POST', url);
    xhr.send('retire');
    await flush();
    xhr.open('POST', url);
    xhr.responseType = 'json';
    xhr.send('replace');
    await flush();
    f.root.__vimpReply(1, '{"expired":true}');
    f.root.__vimpReply(2, '{"aborted":true}');
    f.root.__vimpReply(3, '{"old":true}');
    f.root.__vimpReply(4, '{"current":true}');
    await flush();
    assert.deepEqual(events, [['readystatechange', 1, 0], ['readystatechange', 1, 0], ['readystatechange', 4, 200], ['load', 4, 200], ['loadend', 4, 200]]);
    assert.equal(JSON.stringify(xhr.response), '{"current":true}');
    assert.equal(xhr.responseURL, url);
    assert.equal(xhr.getResponseHeader('content-type'), 'application/json; charset=UTF-8');

    xhr.open('GET', 'https://example.test/network');
    xhr.setRequestHeader('x-test', 'kept');
    xhr.send('plain');
    xhr.abort();
    assert.deepEqual(f.browser.slice(-4), [
        ['open', 'GET', 'https://example.test/network'], ['header', 'x-test', 'kept'], ['send', 'plain'], ['abort'],
    ]);
    assert.equal(Object.hasOwn(xhr, 'response'), false);
    assert.equal(Object.hasOwn(xhr, 'getResponseHeader'), false);
});

test('XHR response types and network fallback are unchanged', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    assert.equal(await (await page.fetch('https://example.test/file')).text(), 'network');
    assert.equal(await (await page.fetch('nui://shop/asset.css')).text(), 'network');
    assert.equal(f.browser.at(-1)[1], 'https://cfx-nui-shop/asset.css');
    for (const type of ['text', 'json', 'arraybuffer', 'blob']) {
        const xhr = new page.XMLHttpRequest();
        xhr.open('POST', url);
        xhr.responseType = type;
        xhr.send('{}');
        await flush();
        f.root.__vimpReply(f.calls.at(-1).id, '{"value":123}');
        await flush();
        let body = xhr.response;
        if (type === 'arraybuffer') body = new TextDecoder().decode(body);
        if (type === 'blob') body = await body.text();
        if (type === 'json') body = JSON.stringify(body);
        assert.equal(body, '{"value":123}');
        if (type === 'text') assert.equal(xhr.responseText, body);
    }
});

test('same-window navigation and iframe replacement cannot receive older replies', async () => {
    const f = fixture(), page = f.makeDocument('shop');
    const old = page.fetch(url);
    await flush();
    // Prove the generation check independently of pagehide traversal/ordering.
    const other = f.makeDocument('shop', true);
    let value;
    const second = other.fetch(url).then(r => r.json()).then(r => { value = r; });
    await flush();
    assert.equal(f.outstanding(), 2);
    f.root.__vimpReply(1, '{"old":true}');
    await flush();
    assert.equal(value, undefined);
    f.root.__vimpReply(2, '{"new":true}');
    await second;
    assert.deepEqual(value, { new: true });

    const pending = assert.rejects(other.fetch(url), { name: 'AbortError' });
    await flush();
    assert.equal(f.outstanding(), 1);
    f.trigger(other, 'pagehide');
    await pending;
    await flush();
    assert.equal(f.outstanding(), 0);
    const willDrop = assert.rejects(other.fetch(url), { name: 'TimeoutError' });
    await flush();
    f.root.__vimpDrop('shop');
    assert.equal(f.outstanding(), 0);
    const third = f.makeDocument('shop');
    const newRequest = third.fetch(url);
    await flush();
    f.root.__vimpReply(4, '{"dropped":true}');
    assert.equal(f.outstanding(), 1);
    f.root.__vimpReply(5, '{"replacement":true}');
    assert.deepEqual(await (await newRequest).json(), { replacement: true });
    f.tick(30000);
    await willDrop;
    await assert.rejects(old, { name: 'TimeoutError' });
});

test('root enforces frame and origin ownership on cancellation and expires unresponsive frames', async () => {
    const f = fixture();
    const shop = f.makeDocument('shop');
    f.makeDocument('other');
    const gen = vm.runInNewContext('Array.from(window.crypto.getRandomValues(new Uint32Array(4)), n => n.toString(16).padStart(8, "0")).join("")', shop);
    const { contentWindow } = f.frames.get('https://cfx-nui-shop');
    f.trigger(f.root, 'message', { source: contentWindow, origin: 'https://cfx-nui-shop',
        data: { __vimpCall: 1, id: 1, gen, name: 'direct' } });
    assert.equal(f.outstanding(), 1);
    f.sendCancel('other', 1, gen);
    f.sendCancel('shop', 1, gen, 'https://elsewhere.test');
    f.sendCancel('shop', 1, gen, undefined, {});
    assert.equal(f.outstanding(), 1);
    f.sendCancel('shop', 1, gen);
    assert.equal(f.outstanding(), 0);

    f.trigger(f.root, 'message', { source: contentWindow, origin: 'https://cfx-nui-shop',
        data: { __vimpCall: 1, id: 2, gen, name: 'unresponsive' } });
    f.tick(30000);
    await flush();
    assert.equal(f.outstanding(), 0);
    assert.equal(f.timers.size, 0);
});
