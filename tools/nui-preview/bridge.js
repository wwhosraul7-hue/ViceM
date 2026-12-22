/* Same-origin static assets use the original fetch; only mock resource callbacks are intercepted. */
(() => {
  'use strict';
  const { resource, callbacks } = window.__vimpPreviewConfig;
  delete window.__vimpPreviewConfig;
  const originalFetch = window.fetch.bind(window);
  const origin = location.origin;
  window.GetParentResourceName = () => resource;
  window.fetch = (input, init) => {
    const isRequest = input instanceof Request;
    const url = new URL(isRequest ? input.url : String(input), location.href);
    if (url.protocol !== 'https:' || url.host !== resource.toLowerCase() || url.username || url.password)
      return originalFetch(input, init);
    const name = url.pathname.slice(1);
    const method = (init?.method || (isRequest ? input.method : 'GET')).toUpperCase();
    const known = Object.prototype.hasOwnProperty.call(callbacks, name);
    const accepted = method === 'POST' && known;
    // No request bodies, query strings or private resources are included in diagnostics.
    if (/^[A-Za-z0-9_.:-]{1,64}$/.test(name))
      window.parent.postMessage({ preview: 'callback', name, accepted }, origin);
    const body = accepted ? callbacks[name] : { error: 'Callback not configured for this offline preview' };
    return Promise.resolve(new Response(JSON.stringify(body), {
      status: accepted ? 200 : method === 'POST' ? 404 : 405,
      headers: { 'Content-Type': 'application/json' },
    }));
  };
})();
