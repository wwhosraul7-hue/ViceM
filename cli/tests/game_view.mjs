// node --test cli/tests/game_view.mjs
import { strict as assert } from 'node:assert';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

const source = readFileSync(new URL('../src/game_view.js', import.meta.url), 'utf8');

function fixture() {
    let timer, delay, now = 0;
    const sent = [], released = [], uploads = [];
    const host = Object.assign(new EventTarget(), {
        postMessage: value => sent.push(value),
        releaseBuffer: bytes => released.push(bytes),
    });
    const window = Object.assign(new EventTarget(), { chrome: { webview: host } });
    runInNewContext(source, {
        window, console, crypto, performance: { now: () => now },
        setTimeout(fn, ms) { timer = fn; delay = ms; return 1; },
        clearTimeout() { timer = null; },
    });
    const gl = {
        isContextLost: () => false, createTexture: () => ({}), deleteTexture(t) { t.deleted = true; },
        TEXTURE_BINDING_2D: 0, UNPACK_ALIGNMENT: 1, UNPACK_FLIP_Y_WEBGL: 2, UNPACK_PREMULTIPLY_ALPHA_WEBGL: 3,
        PIXEL_UNPACK_BUFFER: 4, PIXEL_UNPACK_BUFFER_BINDING: 5, UNPACK_ROW_LENGTH: 6, UNPACK_SKIP_PIXELS: 7, UNPACK_SKIP_ROWS: 8,
        state: ['callerTexture', 8, 1, 1, null, 'callerBuffer', 99, 2, 1],
        getParameter(k) { return this.state[k]; }, pixelStorei(k, v) { this.state[k] = v; },
        bindBuffer(_, v) { this.state[5] = v; }, bindTexture(_, v) { this.state[0] = v; }, texParameteri() {},
        texImage2D(...args) { uploads.push(['allocate', this.state.slice(), args.at(-1).length]); },
        texSubImage2D(...args) { uploads.push(['update', this.state.slice(), args.at(-1).length]); },
    };
    return {
        window, host, gl, sent, released, uploads,
        delay() { return delay; },
        tick(ms = delay) { now += ms; timer?.(); },
        token() { return sent.at(-1).split(':')[2]; },
        frame(token, width = 2, height = 1, bytes = new ArrayBuffer(8)) {
            host.dispatchEvent(Object.assign(new Event('sharedbufferreceived'), {
                additionalData: { vimpView: token, width, height }, getBuffer: () => bytes,
            }));
        },
        reply(error) {
            host.dispatchEvent(Object.assign(new Event('message'), { data: { vimpView: this.token(), error } }));
        },
    };
}

function canvasFixture() {
    const f = fixture();
    const draws = [];
    const canvas = {
        getContext(name, options) {
            assert.equal(name, 'webgl2');
            assert.equal(options.alpha, false);
            return f.gl;
        },
    };
    Object.assign(f.gl, {
        createProgram: () => ({}), createShader: () => ({}), getProgramParameter: () => true,
        shaderSource() {}, compileShader() {}, attachShader() {}, deleteShader() {}, linkProgram() {},
        useProgram() {}, deleteProgram() {}, viewport(x, y, w, h) { this.size = [w, h]; },
        getUniformLocation: (_, name) => name,
        uniform1f(name, value) { this[name] = value; },
        drawArrays(_, first, count) {
            assert.deepEqual(this.size, [canvas.width, canvas.height]);
            draws.push([first, count, ...this.size, this.inverseZoom]);
        },
    });
    return { ...f, canvas, draws };
}

test('a dedicated canvas zooms before drawing and follows the game aspect ratio across resizes', () => {
    const f = canvasFixture();
    const { canvas, draws } = f;
    const view = f.window.Vimp.createGameView(canvas);
    assert.throws(() => view.setZoom(NaN), /finite/);
    for (const [w, h, factor] of [[2, 1], [2, 1, 2], [1, 2]]) {
        if (factor) assert.equal(view.setZoom(factor), 2);
        f.tick();
        f.frame(f.token(), w, h);
    }
    assert.deepEqual(draws, [[0, 3, 2, 1, 1], [0, 3, 2, 1, 0.5], [0, 3, 1, 2, 0.5]]);
    assert.equal(view.setZoom(20), 5);
    assert.equal(view.setZoom(0), 1);
    view.destroy();
    assert.ok(view.texture.deleted);
    assert.throws(() => view.setZoom(2), /ended/);
});

test('canvas streams stay opt-in and stop only the original video tracks on close or failure', () => {
    const f = canvasFixture();
    const { canvas } = f;
    const rates = [];
    canvas.captureStream = rate => {
        rates.push(rate);
        const video = { readyState: 'live', stop() { this.readyState = 'ended'; } };
        return { getVideoTracks: () => [video] };
    };
    const view = f.window.Vimp.createGameView(canvas, { fps: 23.8 });
    f.tick();
    assert.match(f.sent[0], /^vimp:view:[a-f0-9]{32}:24$/);
    assert.deepEqual(rates, []);
    assert.throws(() => view.captureStream(Infinity), /finite/);
    const streams = [view.captureStream(), view.captureStream(12), view.captureStream(60), view.captureStream(0)];
    assert.deepEqual(rates, [24, 12, 24, 1]);
    const tracks = streams.map(s => s.getVideoTracks()[0]);
    assert.ok(tracks.every(t => t.readyState === 'live'));
    const unrelated = { stop() { assert.fail('resource-owned tracks must survive'); } };
    streams[0].getVideoTracks = () => [];
    streams[0].getTracks = () => [unrelated];
    view.destroy();
    assert.ok(tracks.every(t => t.readyState === 'ended'));
    assert.throws(() => view.captureStream(), /ended/);

    let message;
    const next = f.window.Vimp.createGameView(canvas, { fps: -10, onError: e => { message = e.message; } });
    const [video] = next.captureStream().getVideoTracks();
    f.tick();
    assert.match(f.sent.at(-1), /:1$/);
    f.reply('no renderer');
    assert.equal(message, 'no renderer');
    assert.equal(video.readyState, 'ended');
});

test('a missing capture implementation leaves the local preview usable', () => {
    const f = canvasFixture();
    const view = f.window.Vimp.createGameView(f.canvas, { fps: 80 });
    assert.throws(() => view.captureStream(), /unavailable/);
    f.canvas.captureStream = () => ({ getVideoTracks: () => [] });
    assert.throws(() => view.captureStream(), /no video track/);
    f.tick();
    assert.match(f.sent[0], /:30$/);
    f.frame(f.token());
    assert.equal(f.draws.length, 1);
    view.destroy();
});

test('one pull at a time, resize only when needed, restore unpack state and release before notifying', () => {
    const f = fixture();
    const initial = f.gl.state.slice();
    const frames = [];
    const view = f.window.Vimp.createGameTexture(f.gl, {
        onFrame: v => frames.push([v.width, v.height, f.released.length]),
    });
    assert.equal(view.captureStream, undefined);
    assert.equal(view.setZoom, undefined);
    assert.throws(() => f.window.Vimp.createGameTexture(f.gl), /already/);
    f.tick();
    assert.equal(f.delay(), 5000); // Pending pulls only need the timeout.
    f.tick(100);
    assert.equal(f.sent.length, 1);
    assert.match(f.sent[0], /^vimp:view:[a-f0-9]{32}:30$/);
    f.reply();
    f.tick();
    assert.equal(f.sent.length, 2);
    f.frame(f.token());
    f.tick();
    f.frame(f.token());
    f.tick();
    f.frame(f.token(), 1, 1);
    assert.deepEqual(frames, [[2, 1, 1], [2, 1, 2], [1, 1, 3]]);
    assert.deepEqual(f.uploads.map(([kind, , size]) => [kind, size]), [['allocate', 8], ['update', 8], ['allocate', 4]]);
    assert.deepEqual(f.uploads[0][1], [view.texture, 4, 0, 0, null, null, 0, 0, 0]);
    assert.deepEqual(f.gl.state, initial);
    f.window.dispatchEvent(new Event('pagehide'));
    assert.ok(view.texture.deleted);
    f.tick();
    assert.equal(f.sent.length, 4);
});

test('late buffers are released, timeout and invalid or failed captures stop the view', () => {
    const f = fixture();
    let reason;
    const start = () => {
        const view = f.window.Vimp.createGameTexture(f.gl, { onError: error => { reason = error.message; } });
        f.tick();
        return view;
    };
    const first = start();
    const old = f.token();
    first.destroy();
    const second = start();
    first.destroy();
    assert.notEqual(f.token(), old);
    f.frame(old);
    assert.equal(f.uploads.length, 0);
    f.frame(f.token(), 3);
    assert.equal(f.released.length, 2);
    assert.match(reason, /dimensions/);
    assert.ok(second.texture.deleted);
    const third = start();
    f.tick(5000);
    assert.match(reason, /5 seconds/);
    assert.ok(third.texture.deleted);
    const fourth = start();
    f.reply('no renderer');
    assert.equal(reason, 'no renderer');
    assert.ok(fourth.texture.deleted);
});

test('capture startup and slow replies do not cause catch-up requests', () => {
    const f = fixture();
    const view = f.window.Vimp.createGameTexture(f.gl, { fps: 25 });
    f.tick();
    f.reply();
    f.tick(85);
    f.frame(f.token());
    assert.equal(f.delay(), 40);
    f.tick(150);
    f.frame(f.token());
    assert.equal(f.delay(), 40);
    f.tick(43);
    f.frame(f.token());
    assert.equal(f.delay(), 37);
    view.destroy();
});

test('a throwing frame callback releases the buffer and stops capture exactly once', () => {
    const f = canvasFixture();
    let stops = 0;
    const failures = [];
    f.canvas.captureStream = () => ({ getVideoTracks: () => [{ stop() { stops++; } }] });
    const view = f.window.Vimp.createGameView(f.canvas, {
        onFrame() {
            assert.equal(f.released.length, 1);
            throw new Error('render failed');
        },
        onError: e => failures.push(e.message),
    });
    view.captureStream();
    f.tick();
    f.frame(f.token());
    f.tick(6000);
    assert.deepEqual(failures, ['render failed']);
    assert.equal(stops, 1);
    assert.ok(view.texture.deleted);
    assert.equal(f.sent.length, 1);
});
