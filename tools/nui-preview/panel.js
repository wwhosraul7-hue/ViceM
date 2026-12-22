(() => {
  'use strict';
  const cfg = window.__vimpPreviewConfig;
  const select = document.getElementById('messages');
  const send = document.getElementById('send');
  const reload = document.getElementById('reload');
  const view = document.getElementById('view');
  const log = document.getElementById('log');
  const maxLog = 12;
  view.src = cfg.page;
  for (const [i, message] of cfg.messages.entries()) {
    const option = document.createElement('option');
    option.value = i;
    option.textContent = message.label;
    select.appendChild(option);
  }
  select.disabled = !cfg.messages.length;
  send.disabled = true;
  view.addEventListener('load', () => { send.disabled = !cfg.messages.length; });
  send.addEventListener('click', () => {
    const message = cfg.messages[Number(select.value)];
    if (message) view.contentWindow.postMessage(message.payload, location.origin);
  });
  reload.addEventListener('click', () => { send.disabled = true; view.src = cfg.page; });
  window.addEventListener('message', (e) => {
    if (e.origin !== location.origin || e.source !== view.contentWindow || e.data?.preview !== 'callback') return;
    if (typeof e.data.name !== 'string' || e.data.name.length > 64) return;
    const row = document.createElement('li');
    row.textContent = (e.data.accepted ? 'Mock response: ' : 'No mock response: ') + e.data.name;
    log.prepend(row);
    if (log.children.length > maxLog) log.lastElementChild.remove();
  });
})();
