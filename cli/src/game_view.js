// Injected into resource pages by nui.rs. Only one outstanding pull per page. Never
// keep the native buffer across a callback, even when a late frame races destroy().
;(function () {
    'use strict';
    const host = window.chrome?.webview;
    let active;

    function receive(meta, event) {
        if (!meta?.vimpView) return;
        const view = active?.token === meta.vimpView ? active : null;
        try {
            const buffer = event?.getBuffer();
            try {
                if (!view) return;
                view.pending = false;
                if (meta.error) throw new Error(meta.error);
                if (!event) return view.retry(); // No new picture yet.
                view.upload(meta.width, meta.height, buffer);
            } finally {
                if (buffer) host.releaseBuffer(buffer);
            }
            view.notify();
        } catch (error) {
            if (view && active === view) view.fail(error);
        }
    }

    if (host?.releaseBuffer) {
        host.addEventListener('sharedbufferreceived', e => receive(e.additionalData, e));
        host.addEventListener('message', e => receive(e.data));
    }
    window.addEventListener('pagehide', () => active?.destroy());

    // Full-screen triangle. The first row in the texture is the top of the game.
    function canvasProgram(gl) {
        const program = gl.createProgram();
        if (!program) throw new Error('Cannot create a game view program');
        function attach(type, source) {
            const shader = gl.createShader(type);
            if (!shader) throw new Error('Cannot create a game view shader');
            gl.shaderSource(shader, '#version 300 es\n' + source);
            gl.compileShader(shader);
            gl.attachShader(program, shader);
            gl.deleteShader(shader);
        }
        try {
            attach(gl.VERTEX_SHADER, `
                uniform float inverseZoom;
                out vec2 uv;
                void main() {
                    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
                    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
                    uv = 0.5 + (vec2(p.x, 1.0 - p.y) - 0.5) * inverseZoom;
                }`);
            attach(gl.FRAGMENT_SHADER, `
                precision highp float;
                in vec2 uv;
                uniform sampler2D frame;
                out vec4 color;
                void main() { color = texture(frame, uv); }`);
            gl.linkProgram(program);
            if (!gl.getProgramParameter(program, gl.LINK_STATUS))
                throw new Error('Game view shader: ' + gl.getProgramInfoLog(program));
            gl.useProgram(program);
            return program;
        } catch (error) {
            gl.deleteProgram(program);
            throw error;
        }
    }

    // A caller-supplied context can have its own texture and unpack state.
    function withTexture(gl, texture, owned, upload) {
        const target = gl.TEXTURE_2D;
        if (owned) {
            gl.bindTexture(target, texture);
            return upload(target);
        }
        const previous = gl.getParameter(gl.TEXTURE_BINDING_2D);
        const unpack = [gl.UNPACK_ALIGNMENT, gl.UNPACK_FLIP_Y_WEBGL, gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL];
        const webgl2 = gl.PIXEL_UNPACK_BUFFER !== undefined;
        if (webgl2) unpack.push(gl.UNPACK_ROW_LENGTH, gl.UNPACK_SKIP_PIXELS, gl.UNPACK_SKIP_ROWS);
        const saved = unpack.map(k => gl.getParameter(k));
        const pbo = webgl2 && gl.getParameter(gl.PIXEL_UNPACK_BUFFER_BINDING);
        try {
            if (pbo) gl.bindBuffer(gl.PIXEL_UNPACK_BUFFER, null);
            unpack.forEach(k => gl.pixelStorei(k, k === gl.UNPACK_ALIGNMENT ? 4 : 0));
            gl.bindTexture(target, texture);
            upload(target);
        } finally {
            gl.bindTexture(target, previous);
            unpack.forEach((k, i) => gl.pixelStorei(k, saved[i]));
            if (pbo) gl.bindBuffer(gl.PIXEL_UNPACK_BUFFER, pbo);
        }
    }

    function create(gl, canvas, { fps = 30, onError = console.error, onFrame } = {}) {
        if (active) throw new Error('This page already has a game view');
        if (!host?.releaseBuffer) throw new Error('WebView2 shared buffers are unavailable');
        if (!gl || gl.isContextLost()) throw new Error('WebGL is unavailable');
        if (!Number.isFinite(fps)) throw new TypeError('Expected a finite frame rate');
        const token = Array.from(crypto.getRandomValues(new Uint32Array(4)), n => n.toString(16).padStart(8, '0')).join('');
        const program = canvas && canvasProgram(gl);
        const texture = gl.createTexture();
        if (!texture) {
            if (program) gl.deleteProgram(program);
            throw new Error('Cannot allocate a game texture');
        }
        const rate = Math.max(1, Math.min(30, Math.round(fps)));
        const period = 1000 / rate;
        let width = 0, height = 0, timer, last = performance.now(), due = last;
        const handle = { texture, destroy, get width() { return width; }, get height() { return height; } };
        const tracks = new Set();
        if (canvas) {
            // Zoom the pixels before canvas capture. CSS only affects the local presentation.
            const inverseZoom = gl.getUniformLocation(program, 'inverseZoom');
            gl.uniform1f(inverseZoom, 1);
            handle.setZoom = factor => {
                if (active !== view) throw new Error('Game view has ended');
                if (!Number.isFinite(factor)) throw new TypeError('Expected a finite zoom factor');
                const zoom = Math.max(1, Math.min(5, factor));
                gl.uniform1f(inverseZoom, 1 / zoom);
                return zoom;
            };
            handle.captureStream = (fps = rate) => {
                if (active !== view) throw new Error('Game view has ended');
                if (!Number.isFinite(fps)) throw new TypeError('Expected a finite capture rate');
                if (!canvas.captureStream) throw new Error('Canvas capture is unavailable');
                // Track the original video tracks, even if a resource adds audio or removes video.
                // Calling stop() sets readyState to ended without firing an ended event.
                for (const track of tracks) if (track.readyState === 'ended') tracks.delete(track);
                const stream = canvas.captureStream(Math.max(1, Math.min(rate, fps)));
                const [video] = stream.getVideoTracks();
                if (!video) throw new Error('Canvas capture returned no video track');
                tracks.add(video);
                return stream;
            };
        }
        function destroy() {
            if (active !== view) return;
            active = null;
            clearTimeout(timer);
            for (const track of tracks) track.stop();
            tracks.clear();
            gl.deleteTexture(texture);
            if (program) {
                gl.useProgram(null);
                gl.deleteProgram(program);
            }
        }
        function fail(error) {
            destroy();
            onError(error);
        }
        function upload(w, h, buffer) {
            if (gl.isContextLost()) throw new Error('Game view lost its WebGL context');
            if (!Number.isInteger(w) || !Number.isInteger(h) || w < 1 || h < 1 || w > 1280 || h > 720 ||
                w * h * 4 > buffer.byteLength)
                throw new Error('Invalid game view dimensions');
            const pixels = new Uint8Array(buffer, 0, w * h * 4);
            const resize = w !== width || h !== height;
            if (canvas && resize) {
                canvas.width = w;
                canvas.height = h;
                gl.viewport(0, 0, w, h);
            }
            withTexture(gl, texture, canvas, target => {
                if (!width) {
                    gl.texParameteri(target, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
                    gl.texParameteri(target, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
                    gl.texParameteri(target, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
                    gl.texParameteri(target, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
                }
                if (resize) gl.texImage2D(target, 0, gl.RGBA, w, h, 0, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
                else gl.texSubImage2D(target, 0, 0, 0, w, h, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
            });
            if (canvas) gl.drawArrays(gl.TRIANGLES, 0, 3);
            last = performance.now();
            // Start the cadence on the first *delivered* frame. Capture startup and
            // long stalls must not trigger immediate catch-up pulls of the same pixels.
            due = !width || last >= due + period ? last + period : due + period;
            width = w;
            height = h;
            clearTimeout(timer);
            timer = setTimeout(poll, due - last);
        }
        function retry() {
            clearTimeout(timer);
            timer = setTimeout(poll, 12);
        }
        function poll() {
            if (performance.now() - last >= 5000) return fail(new Error('No game view frame received in 5 seconds'));
            if (!view.pending) {
                view.pending = true;
                try { host.postMessage('vimp:view:' + token + ':' + rate); }
                catch (error) { return fail(error); }
            }
            timer = setTimeout(poll, Math.max(1, 5000 - (performance.now() - last))); // Missing reply.
        }
        const view = { token, destroy, fail, upload, retry, notify: () => onFrame?.(handle) };
        active = view;
        timer = setTimeout(poll, 0);
        return handle;
    }

    const api = window.Vimp ??= {};
    api.createGameView = (canvas, options) => create(canvas.getContext('webgl2', { alpha: false, antialias: false }), canvas, options);
    api.createGameTexture = (gl, options) => create(gl, null, options);
})();
