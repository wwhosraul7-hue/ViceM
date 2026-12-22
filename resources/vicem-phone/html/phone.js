(() => {
  const stage = document.getElementById('stage');
  const toastEl = document.getElementById('phoneToast');
  const isGame = typeof GetParentResourceName === 'function';

  const gpsSpots = [
    { label: 'Vice Beach Garage', sub: 'Ocean Beach · Garage', x: -2278.5, y: -5931.0 },
    { label: 'Sahara Marina Garage', sub: 'Sahara District · Garage', x: -377.9, y: 477.1 },
    { label: 'Vice Courier Depot', sub: 'Job · /job courier', x: -2245.0, y: -5910.0 },
    { label: 'Vice Cab Co. Stand', sub: 'Job · /job taxi', x: -2230.0, y: -5955.0 },
    { label: 'Ocean Straight Race', sub: 'Job · /job race', x: -2220.0, y: -5900.0 },
  ];

  const fmt = (n) => '$' + Number(n || 0).toLocaleString('en-US');

  function postNui(ep, body) {
    if (!isGame) return Promise.resolve({ ok: true });
    return fetch(`https://${GetParentResourceName()}/${ep}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body || {}),
    }).catch(() => {});
  }

  function showToast(text) {
    toastEl.textContent = text;
    toastEl.classList.add('show');
    setTimeout(() => toastEl.classList.remove('show'), 2800);
  }

  function openView(name) {
    document.querySelectorAll('.view').forEach((v) => v.classList.remove('active'));
    const target = document.getElementById('view-' + name);
    if (target) target.classList.add('active');
  }

  document.querySelectorAll('[data-app]').forEach((el) => {
    el.addEventListener('click', () => openView(el.dataset.app));
  });

  document.getElementById('closePhone').addEventListener('click', () => postNui('phone:close'));
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') postNui('phone:close');
  });

  // Render GPS shortcuts
  const gpsList = document.getElementById('gpsList');
  gpsList.innerHTML = gpsSpots.map((s, idx) => `
    <div class="gps-item">
      <div><strong>${s.label}</strong><span>${s.sub}</span></div>
      <button class="gps-go" data-gps="${idx}">Route</button>
    </div>
  `).join('');
  gpsList.querySelectorAll('[data-gps]').forEach((btn) => {
    btn.addEventListener('click', () => {
      const s = gpsSpots[Number(btn.dataset.gps)];
      postNui('phone:gps', s);
      showToast('GPS set to ' + s.label);
    });
  });

  function renderState(d) {
    document.getElementById('homeId').textContent = d.playerId ?? 1;
    document.getElementById('homeBank').textContent = fmt(d.bank);
    document.getElementById('homeCash').textContent = fmt(d.cash);
    document.getElementById('homeJob').textContent = d.job || 'Unemployed';
    document.getElementById('bankBal').textContent = fmt(d.bank);
    document.getElementById('bankCash').textContent = fmt(d.cash);
    document.getElementById('bankOwner').textContent = d.playerName || 'Player';

    const msgs = d.messages || [];
    document.getElementById('msgList').innerHTML = msgs.map((m) => `
      <div class="msg-bubble ${m.outgoing ? 'out' : ''}">
        <div class="msg-meta">${m.from} · ${m.time || ''}</div>
        <div>${m.text}</div>
      </div>
    `).join('');

    renderNews(d.news || []);
  }

  function renderNews(list) {
    if (list[0]) document.getElementById('homeNewsSnippet').textContent = list[0].text;
    document.getElementById('newsList').innerHTML = list.map((n) => `
      <article class="news-item">
        <div class="ni-head"><span>${n.author}</span><span>${n.time || ''}</span></div>
        <p>${n.text}</p>
      </article>
    `).join('');
  }

  document.getElementById('transferForm').addEventListener('submit', (e) => {
    e.preventDefault();
    const targetId = Number(document.getElementById('txTarget').value);
    const amount = Number(document.getElementById('txAmount').value);
    postNui('phone:transfer', { targetId, amount });
    showToast(`Sending ${fmt(amount)} to #${targetId}…`);
    e.target.reset();
  });

  document.getElementById('msgForm').addEventListener('submit', (e) => {
    e.preventDefault();
    const targetId = Number(document.getElementById('msgTarget').value);
    const text = document.getElementById('msgText').value.trim();
    if (!text) return;
    postNui('phone:sendMsg', { targetId, text });
    document.getElementById('msgText').value = '';
  });

  window.addEventListener('message', (e) => {
    const m = e.data || {};
    if (m.type === 'phone:open') stage.classList.add('open');
    else if (m.type === 'phone:close') stage.classList.remove('open');
    else if (m.type === 'phone:state' && m.data) renderState(m.data);
    else if (m.type === 'phone:news' && m.news) renderNews(m.news);
    else if (m.type === 'phone:toast' && m.text) showToast(m.text);
  });

  // Standalone preview mode
  if (!isGame) {
    document.body.classList.add('preview-bg');
    stage.classList.add('open');
    renderState({
      playerId: 1,
      playerName: 'Raul',
      cash: 1500,
      bank: 8500,
      job: 'Vice Courier',
      messages: [
        { from: 'ViceM Concierge', text: 'Welcome to Vice City! Press M anytime for Bank, Messages & GPS.', time: '21:40', outgoing: false },
        { from: 'To #2', text: 'Meet me at Vice Beach Garage in 2 mins!', time: '21:44', outgoing: true },
      ],
      news: [
        { author: 'ViceM City Hall', time: 'Just now', text: 'Welcome to ViceM Roleplay! Visit Vice Beach Garage (E) or start a job with /job courier.' },
        { author: 'Leonida Motors', time: '10m ago', text: 'Fresh Dominator Buggies and Vice GT Coupes are stocked in all player garages.' },
      ],
    });
  }
})();
