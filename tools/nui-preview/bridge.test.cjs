const assert = require('node:assert/strict');
const { readFileSync } = require('node:fs');
const path = require('node:path');
const { test } = require('node:test');
const vm = require('node:vm');

const bridge = readFileSync(path.join(__dirname, 'bridge.js'), 'utf8');
const origin = 'http://127.0.0.1:12345';

function preview() {
  const activity = [];
  const forwarded = [];
  const window = {
    __vimpPreviewConfig: {
      resource: 'MyResource',
      callbacks: JSON.parse('{"close":{"ok":true},"__proto__":[1]}'),
    },
    fetch: async (input, init) => { forwarded.push([input, init]); return new Response('asset'); },
    parent: { postMessage: (message, target) => activity.push([message.name, message.accepted, target]) },
  };
  vm.runInNewContext(bridge, { window, URL, Request, Response, location: { href: origin + '/panel/page.html', origin } });
  return { window, activity, forwarded };
}

test('works with string and Request callbacks, without recording bodies', async () => {
  const { window, activity, forwarded } = preview();
  assert.equal(window.GetParentResourceName(), 'MyResource');
  assert.equal(window.__vimpPreviewConfig, undefined);
  const close = await window.fetch('https://myresource/close?secret=query', { method: 'post', body: 'secret_body' });
  assert.equal(close.status, 200);
  assert.deepEqual(await close.json(), { ok: true });
  const callback = await window.fetch(new Request('https://myresource/__proto__', { method: 'POST' }));
  assert.deepEqual(await callback.json(), [1]);
  assert.deepEqual(activity, [['close', true, origin], ['__proto__', true, origin]]);
  assert.deepEqual(forwarded, []);
});

test('refuses unknown/method mismatch, preserves ordinary asset fetches', async () => {
  const { window, activity, forwarded } = preview();
  assert.equal((await window.fetch('https://myresource/close')).status, 405);
  assert.equal((await window.fetch('https://myresource/missing', { method: 'POST' })).status, 404);
  assert.equal(await (await window.fetch('/data.json')).text(), 'asset');
  // The browser's CSP, not this mock, blocks cross-origin fetch.
  assert.equal(await (await window.fetch('https://myresource.other/close', { method: 'POST' })).text(), 'asset');
  assert.deepEqual(activity, [['close', false, origin], ['missing', false, origin]]);
  assert.equal(forwarded.length, 2);
});
