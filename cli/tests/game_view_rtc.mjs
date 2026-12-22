// node --test cli/tests/game_view_rtc.mjs
import { strict as assert } from 'node:assert';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

const source = readFileSync(new URL('../../examples/game-view/rtc.js', import.meta.url), 'utf8');
const stream = { getVideoTracks: () => [{ kind: 'video' }] };
const relay = { urls: ['turn:relay.example.invalid'], username: 'test', credential: 'fixture' };
const sdp = [
    'v=0', 'o=- 1 1 IN IP4 192.0.2.15', 'm=video 9 UDP/TLS/RTP/SAVPF 96',
    'c=IN IP4 192.0.2.15', 'a=rtcp:9 IN IP4 192.0.2.15',
    'a=candidate:1 1 udp 123 192.0.2.50 50000 typ relay raddr 192.0.2.15 rport 1234', ''
].join('\r\n');

function fixture(role, { gather = false, ok = true, accepted = true, turn = relay, local = sdp } = {}) {
    const peers = [], posts = [], errors = [], timers = new Set();
    class Peer {
        constructor(config) {
            this.config = config;
            peers.push(this);
            this.iceGatheringState = gather ? 'gathering' : 'complete';
        }
        addTransceiver(track, options) { assert.equal(options.direction, 'sendonly'); }
        setRemoteDescription(description) { this.remote = description; }
        setLocalDescription() {
            this.localDescription = { type: this.remote ? 'answer' : 'offer', sdp: local };
        }
        state(value) { this.connectionState = value; this.onconnectionstatechange?.(); }
        close() { assert.ok(!this.closed); this.closed = true; }
    }
    const video = {
        play: async () => {},
        requestVideoFrameCallback(fn) { this.callback = fn; return 0; },
        cancelVideoFrameCallback(id) { assert.equal(id, 0); this.callback = null; }
    };
    const create = runInNewContext(source + '\ngameVideoCall', {
        AbortController, RTCPeerConnection: Peer, MediaStream: class {},
        GetParentResourceName: () => 'game-view',
        fetch: async (url, options) => { posts.push(options); return { ok, json: async () => ({ ok: accepted }) }; },
        setTimeout(fn) { timers.add(fn); return fn; },
        clearTimeout(fn) { timers.delete(fn); }
    });
    const call = create({ role, id: 7, video, turn, onFrame() {}, onConnected() {}, onError: e => errors.push(e) });
    return { call, video, peers, posts, timers, errors };
}

test('a short disconnection can recover, a prolonged one closes both loopback peers', async () => {
    const { call, peers, video, timers, errors, posts } = fixture('loopback');
    await call.start(stream);
    const [sender, receiver] = peers;
    assert.equal(sender.config.iceServers.length + receiver.config.iceServers.length, 0);
    receiver.ontrack({ track: { kind: 'video' } });
    assert.equal(timers.size, 1); // Still waiting for the first decoded frame.
    video.callback();
    assert.equal(timers.size, 0);
    sender.state('disconnected');
    assert.equal(errors.length, 0);
    assert.equal(timers.size, 1);
    sender.state('connected');
    assert.equal(timers.size, 0);
    receiver.state('disconnected');
    [...timers][0]();
    assert.match(errors[0].message, /connection lost/);
    assert.ok(sender.closed && receiver.closed);
    assert.equal(video.callback, null);
    assert.equal(video.srcObject, null);
    assert.equal(timers.size, 0);
    assert.equal(posts.length, 0);
});

test('closing during ICE gathering settles the request without sending stale SDP', async () => {
    const { call, peers, posts, errors, timers } = fixture('watch', { gather: true });
    const pending = call.receive('offer', sdp);
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(typeof peers[0].onicegatheringstatechange, 'function');
    await call.receive('offer', 'duplicate');
    call.close();
    await pending;
    await call.receive('offer', 'late');
    assert.equal(peers.length, 1);
    assert.equal(peers[0].onicegatheringstatechange, null);
    assert.ok(peers[0].closed);
    assert.equal(timers.size + errors.length + posts.length, 0);
});

test('publisher and viewer use only TURN and strip related and connection addresses', async () => {
    for (const role of ['publish', 'watch']) {
        const { call, peers, posts, errors } = fixture(role);
        if (role === 'publish') await call.start(stream);
        else await call.receive('offer', sdp);
        assert.equal(errors.length, 0);
        assert.equal(peers[0].config.iceTransportPolicy, 'relay');
        assert.equal(peers[0].config.iceServers[0], relay);
        const outgoing = JSON.parse(posts[0].body).sdp;
        assert.match(outgoing, /192\.0\.2\.50 50000 typ relay raddr 0\.0\.0\.0 rport 0/);
        assert.doesNotMatch(outgoing, /192\.0\.2\.15|1234/);
        if (role === 'watch') assert.doesNotMatch(peers[0].remote.sdp, /192\.0\.2\.15/);
        call.close();
    }
});

test('missing relay or direct candidates fail closed on both sides', async () => {
    assert.throws(() => fixture('publish', { turn: null }), /TURN/);
    assert.throws(() => fixture('watch', { turn: { ...relay, urls: ['stun:example.invalid'] } }), /TURN/);
    for (const invalid of ['v=0\r\n', sdp.replace('typ relay', 'typ srflx'), sdp + sdp.replace('typ relay', 'typ host')]) {
        for (const role of ['publish', 'watch']) {
            const { call, peers, posts, errors } = fixture(role, { local: invalid });
            if (role === 'publish') await call.start(stream);
            else await call.receive('offer', invalid);
            assert.match(errors[0].message, /relay/);
            assert.equal(posts.length, 0);
            assert.equal(peers[0].remote, undefined);
            assert.ok(peers[0].closed);
        }
    }
});

test('HTTP success with a negative Lua acknowledgement stops the stream', async () => {
    const { call, peers, errors, timers } = fixture('publish', { accepted: false });
    await call.start(stream);
    assert.match(errors[0].message, /signalling/);
    assert.ok(peers[0].closed);
    assert.equal(timers.size, 0);
});

test('a failed signalling request closes immediately and late cleanup cannot reset another call', async () => {
    const { call, video, posts, errors, timers, peers } = fixture('publish', { ok: false });
    await call.start(stream);
    assert.equal(JSON.parse(posts[0].body).kind, 'offer');
    assert.match(errors[0].message, /signalling/);
    assert.ok(posts[0].signal.aborted && peers[0].closed);
    assert.equal(timers.size, 0);
    video.srcObject = stream;
    call.close();
    assert.equal(video.srcObject, stream);
});
