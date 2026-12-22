const phone = document.querySelector('main');
const canvas = document.querySelector('canvas');
const video = document.querySelector('video');
const statusLabel = document.querySelector('#status');
const stats = document.querySelector('#stats');
const problem = document.querySelector('p');
const zoom = document.querySelector('#zoom');
const controls = document.querySelector('#controls');
let view, rtc, callId;
let zoomFactor = 1;

function closePreview() {
    rtc?.close();
    view?.destroy();
    rtc = view = callId = undefined;
    phone.hidden = true;
    phone.classList.remove('live', 'sharing');
    stats.textContent = zoom.textContent = problem.textContent = '';
}

function showError(error) {
    if (callId) sendSignal(callId, 'stop').catch(() => {});
    closePreview();
    phone.hidden = false;
    statusLabel.textContent = 'Unavailable';
    problem.textContent = error.message;
    controls.textContent = '/viewstop to close';
}

function setZoom(factor) {
    if (view) {
        zoomFactor = view.setZoom(factor);
        zoom.textContent = `${zoomFactor}×`;
    }
}

function openPreview({ type: role, id, peer, turn }) {
    closePreview();
    callId = id;
    phone.hidden = false;
    if (role === 'published') {
        statusLabel.textContent = peer ? `For #${peer}` : 'Public stream';
        problem.textContent = 'Waiting for a viewer. The whole video frame will be shared.';
        controls.textContent = '/viewstop to stop sharing';
        return;
    }
    statusLabel.textContent = role === 'togglePreview' ? 'Starting' : 'Connecting';
    controls.textContent = role === 'watch' ? '/viewstop to close' : '/viewzoom 1–5  ·  /viewstop';
    const receiving = role === 'watch' || role === 'loopback';
    let since = 0, frames = 0;
    function frame(width, height) {
        const now = performance.now();
        if (!since) {
            phone.classList.add('live');
            if (role === 'togglePreview') statusLabel.textContent = 'Live';
            if (receiving) statusLabel.textContent = peer ? `From #${peer}` : 'WebRTC';
            since = now;
            return;
        }
        frames++;
        if (now - since >= 1000) {
            const fps = Math.round(1000 * frames / (now - since));
            stats.textContent = `${width} × ${height} · ${fps} fps`;
            frames = 0;
            since = now;
        }
    }

    try {
        if (role !== 'togglePreview') {
            rtc = gameVideoCall({
                id, role, video, turn, onFrame: frame, onError: showError,
                onConnected() {
                    phone.classList.add('sharing');
                    statusLabel.textContent = `To #${peer}`;
                }
            });
        }
        if (role === 'watch') return; // A viewer never captures their own game.
        if (!window.Vimp?.createGameView) throw new Error('Use a VI:MP client and launcher with game view support.');
        let started = false;
        view = window.Vimp.createGameView(canvas, {
            onError: showError,
            onFrame({ width, height }) {
                if (!receiving) frame(width, height);
                if (rtc && !started) {
                    started = true;
                    try { rtc.start(view.captureStream()); }
                    catch (error) { showError(error); }
                }
            }
        });
        setZoom(zoomFactor);
    } catch (error) {
        showError(error);
    }
}

window.addEventListener('message', event => {
    if (event.source !== parent || event.origin !== 'http://nui.localhost') return;
    const data = event.data;
    switch (data?.type) {
        case 'zoom': return setZoom(data.factor);
        case 'stop':
            zoomFactor = 1;
            return closePreview();
        case 'signal':
            if (data.id === callId) rtc?.receive(data.kind, data.sdp);
            return;
        case 'togglePreview':
            if (!phone.hidden) {
                zoomFactor = 1;
                return closePreview();
            }
            return openPreview(data);
        case 'published':
        case 'publish':
        case 'watch':
        case 'loopback': return openPreview(data);
    }
});
window.addEventListener('pagehide', closePreview);
