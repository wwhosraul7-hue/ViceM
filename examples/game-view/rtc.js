// The two peers in /viewrtc never exchange signalling outside this page.
// Player streams must use TURN even on the same LAN. Never retry with direct ICE.
function relayDescription(sdp) {
    let relays = 0;
    const lines = sdp.split(/\r?\n/).map(line => {
        if (/^a=candidate:/i.test(line)) {
            const fields = line.trim().split(/\s+/);
            if (fields[6] !== 'typ' || fields[7] !== 'relay')
                throw new Error('Rejected a non-relay candidate.');
            relays++;
            // Some browsers include the related address of the allocation.
            return line.replace(/ raddr \S+/gi, ' raddr 0.0.0.0').replace(/ rport \d+/gi, ' rport 0');
        }
        if (/^a=remote-candidates:/i.test(line)) throw new Error('Unexpected ICE addresses.');
        // ICE provides the destination. Do not copy connection addresses into signalling.
        if (/^(o=|c=|a=rtcp:)/i.test(line)) return line.replace(/IN IP[46] \S+$/, 'IN IP4 0.0.0.0');
        return line;
    });
    if (!relays) throw new Error('No TURN relay available. Check the game-view relay configuration.');
    return lines.join('\r\n');
}

function gameVideoCall({ id, role, video, turn, onFrame, onConnected, onError }) {
    const local = role === 'loopback';
    if (!local && (!Array.isArray(turn?.urls) || !turn.urls.length ||
        !turn.urls.every(url => typeof url === 'string' && /^turns?:[^\s]+$/i.test(url)) ||
        !turn.username || !turn.credential)) throw new Error('A TURN relay is required.');
    const lifetime = new AbortController();
    const { signal } = lifetime;
    let sender, receiver, callback;
    const timeout = setTimeout(() => fail(new Error('WebRTC connection timed out.')), 18000);

    function fail(error) {
        if (signal.aborted) return;
        close();
        onError(error);
    }

    function close() {
        if (signal.aborted) return;
        lifetime.abort();
        clearTimeout(timeout);
        if (callback != null) video.cancelVideoFrameCallback(callback);
        video.srcObject = null;
        video.hidden = true;
    }

    function peer(receive) {
        const pc = new RTCPeerConnection(local ? { iceServers: [] } :
            { iceServers: [turn], iceTransportPolicy: 'relay' });
        let disconnect;
        signal.addEventListener('abort', () => {
            clearTimeout(disconnect);
            pc.onconnectionstatechange = pc.ontrack = null;
            pc.close();
        }, { once: true });
        const lost = () => fail(new Error('WebRTC connection lost.'));
        pc.onconnectionstatechange = () => {
            if (pc.connectionState === 'failed') return lost();
            // ICE can recover from a brief interruption without renegotiating.
            if (pc.connectionState === 'disconnected') disconnect ??= setTimeout(lost, 5000);
            if (pc.connectionState !== 'connected') return;
            clearTimeout(disconnect);
            disconnect = undefined;
            if (role === 'publish') {
                clearTimeout(timeout);
                onConnected();
            }
        };
        if (receive) pc.ontrack = ({ track }) => {
            if (track.kind !== 'video' || callback != null) return;
            video.hidden = false;
            video.srcObject = new MediaStream([track]);
            video.play().catch(fail);
            function decoded() {
                if (signal.aborted) return;
                onFrame(video.videoWidth, video.videoHeight);
                if (!signal.aborted) callback = video.requestVideoFrameCallback(decoded);
            }
            callback = video.requestVideoFrameCallback(() => {
                clearTimeout(timeout);
                decoded();
            });
        };
        return pc;
    }

    async function describe(pc) {
        if (signal.aborted) return;
        await pc.setLocalDescription();
        if (!signal.aborted && pc.iceGatheringState !== 'complete') {
            await new Promise(resolve => {
                // Closing a peer may never produce a final gathering event.
                signal.addEventListener('abort', resolve, { once: true });
                pc.onicegatheringstatechange = () => {
                    if (pc.iceGatheringState !== 'complete') return;
                    signal.removeEventListener('abort', resolve);
                    resolve();
                };
            });
            pc.onicegatheringstatechange = null;
        }
        return pc.localDescription;
    }

    async function send(pc) {
        const description = await describe(pc);
        if (!signal.aborted) await sendSignal(id, description.type, relayDescription(description.sdp), signal);
    }

    async function start(stream) {
        if (signal.aborted || sender || role === 'watch') return;
        sender = peer(false);
        sender.addTransceiver(stream.getVideoTracks()[0], { direction: 'sendonly', streams: [stream] });
        if (role === 'publish') return send(sender);
        const offer = await describe(sender);
        if (signal.aborted) return;
        receiver = peer(true);
        await receiver.setRemoteDescription(offer);
        const answer = await describe(receiver);
        if (!signal.aborted) await sender.setRemoteDescription(answer);
    }

    async function receive(kind, sdp) {
        if (signal.aborted) return;
        if (role === 'watch' && kind === 'offer' && !receiver) {
            receiver = peer(true);
            await receiver.setRemoteDescription({ type: kind, sdp: relayDescription(sdp) });
            await send(receiver);
        } else if (role === 'publish' && kind === 'answer') {
            await sender.setRemoteDescription({ type: kind, sdp: relayDescription(sdp) });
        }
    }
    return {
        start: stream => start(stream).catch(fail),
        receive: (kind, sdp) => receive(kind, sdp).catch(fail),
        close
    };
}

async function sendSignal(id, kind, sdp, signal) {
    const response = await fetch(`https://${GetParentResourceName()}/viewSignal`, {
        method: 'POST',
        signal,
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ id, kind, sdp })
    });
    if (!response.ok || (await response.json())?.ok !== true) throw new Error('WebRTC signalling failed.');
}
