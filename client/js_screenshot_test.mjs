// node client/js_screenshot_test.mjs — exercise the client bridge with a stand-in for Lua, without a game.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

const source = (path) => readFileSync(new URL(path, import.meta.url), 'utf8');
const requests = [];
const g = {};
const api = runInNewContext(source('../server/src/js_api.js') + '\n' + source('js_client.js'), {
	__vimp_utf8: (s) => new TextEncoder().encode(s),
	__vimp_text: (b) => new TextDecoder().decode(b),
	__vimp_now: Date.now,
	__vimp_host(op, name, fn, _, payload) {
		assert.equal(name, 'camera');
		assert.equal(fn, 'TakeVimpScreenshot');
		if (op === 'has') return g.msgpack_pack(true);
		assert.equal(op, 'call');
		const [options, done] = g.msgpack_unpack(payload);
		const id = g.Citizen.makeRefFunction(done).split(':js')[1];
		requests.push({ options, id });
		return g.msgpack_pack([requests.length]);
	},
});
api.start('camera', g);
const take = api.native('camera', 'TakeVimpScreenshot');
const replies = [];
const receive = (data, error) => { replies.push([data, error]); };
assert.equal(take(receive), 1);
assert.equal(take({ width: 640, quality: 0.8 }, receive), 2);
assert.equal(requests[0].options, null);
assert.equal(requests[1].options.width, 640);
assert.equal(requests[1].options.quality, 0.8);
assert.notEqual(requests[0].id, requests[1].id);
const respond = (i, ...args) => api.ref('camera', requests[i].id, '', g.msgpack_pack(args));
const uri = 'data:image/jpeg;base64,' + 'A'.repeat(100000);
respond(1, null, 'busy');
respond(0, uri, null);
assert.deepEqual(replies, [[null, 'busy'], [uri, null]]);
assert.throws(() => respond(0, uri, null), /no such function reference/);
take(receive);
api.stop('camera');
assert.throws(() => respond(2, uri, null), /no JS resource/);
assert.equal(replies.length, 2);
