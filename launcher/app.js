// The VI:MP window. It knows nothing about the game: it asks `host` for everything, the program that shows it
// (vimp.exe with a WebView). Without a host (opened in a browser) it uses sample data, for design work.
//
// Contract with the host (docs/IDENTITY.md):
//   host -> window:  window.vimp.state({ profile, game, client, vicehook, clientParts: [{ name, state }], servers: [...] })
//                    clientParts: vimp.asi, ViceHook, loader as ready|missing|other|changed|absent (the footer's word)
//                    window.vimp.server({ id, ...fields })        one server that changed (ping, players)
//                    window.vimp.notice({ kind: 'ok'|'bad'|'info', text })   a short notice, bottom left
//   window -> host:  { cmd: 'play', id } | { cmd: 'direct', addr } | { cmd: 'fav', id, on, name }
//                    { cmd: 'copy', text } | { cmd: 'win', what: 'min'|'max'|'close'|'drag' }
//                    { cmd: 'open', link: 'discord'|'fluxer'|'github' } opens one of the footer's links in the
//                    browser, by name: the host has the addresses and opens nothing else
//                    { cmd: 'host_save', name, port, lan, max, password, spawn, resources, ensure, convars, tickHz, range, start }
//                    (ensure: one resource a line; convars: one key=value a line) | { cmd: 'host_stop' }
//                    { cmd: 'play', id, password }: password only for a locked server
//                    { cmd: 'manual', host, port, name } adds a server by hand | { cmd: 'manual', addr, on: false } removes it
//                    { cmd: 'manual_clear' } removes every server added by hand
//                    { cmd: 'recent_remove', addr } takes one out of Recent | { cmd: 'recent_remove', all: true } empties it
//                    (state.servers[].manual: the address it was added as, or null)
//   Where a server comes from (Servers' tabs): servers[].public (on the masterlist), .manual, .local (this PC),
//                    .lan (local network), .fav, .recent, and .from: fav|manual|public|scan|recent, the first of them.
//                    state.publicList: { open, tried, count, error } how the last masterlist fetch went
//                    { cmd: 'public', on } the page shows Servers > Public (or left it): only then does the host
//                    fetch the masterlist (on opening the tab, every minute while open, and on Refresh) and ask
//                    its servers; meanwhile state.servers has none of them and publicList.count is the last count
//   vimp:// links:   window.vimp.link({ addr }) a link named that server (cli/src/link.rs): a public server with no
//                    password, room and the same version is joined at once; any other is shown with its Connect button.
//                    The page answers { cmd: 'link_seen' }; the host repeats it until then
//                    { cmd: 'refresh' } | { cmd: 'ready' } | { cmd: 'settings', language, name, larp, runtime, game, base_save, auto_update, update_channel, <in-game keys> }
//                    { cmd: 'profile', name, remove } | { cmd: 'browse', what: 'larp'|'game'|'resources' }
//   state.host: the Host server screen's server.cfg; state.hosting: the server this window runs (or null)
//   host -> window:  window.vimp.picked({ what, path })   the file picked after 'browse'
//   Microphone and speakers (Settings): { cmd: 'audio_devices' } -> window.vimp.audio({ inputs, outputs: [{ id, name, default }] })
//                    { cmd: 'mic_test', on, input, output, monitor, gain } -> window.vimp.level(0..1) 25 times a second (-1: failed)
//                    { cmd: 'sound_test', output }   a two-note chime on those speakers
//   Diagnostics (Settings): { cmd: 'diag' } puts VI:MP's logs and a summary in a .zip beside config.ini and shows
//                    it in Explorer (cli/src/diag.rs), with notices as it goes | { cmd: 'logs_open' } opens that folder
//   The game Connect started -> window.vimp.session({ stage, addr, name }) or (null) once it is gone.
//                    stage: starting (`vimp play` returned, the game's .exe is not open yet: Connect waits) |
//                    ingame (the game's .exe is open) | running (older hosts: it runs, the server does not say).
//   Updates (GitHub releases): { cmd: 'update_check' } | { cmd: 'update_install' } | { cmd: 'update_restart' }
//                    | { cmd: 'update_resume' }   (a pinned version: the pin goes and updates are back on)
//                    -> window.vimp.update({ status, current, latest, beta, page, notes, progress, error, mode, channel, checkHealth })
//                    status: checking|current|available|pinned|downloading|installing|restarting|updated|error|off|dev
//                    (updated: the new files are in place but it could not restart by itself: Restart now)
//                    (pin: the version picked to stay on, or null; pinned: a newer one is out, but it stays)
//   Versions (Settings > Updates > Version to play, and a server that runs another version):
//                    { cmd: 'versions', force } -> window.vimp.versions({ current, channel, pin, dev, stable, staging,
//                    list: [{ v, beta, date, page }], error })   stable/staging: what each would install
//                    { cmd: 'version_use', to: 'stable'|'staging'|'<version>' }: installs it, older ones too, and
//                    restarts. stable/staging follow that channel from then on; a version stays (pin) until the next pick
//   Quick setup (first run): state.setup is true until it is finished or skipped, while there is no game folder.
//                    { cmd: 'setup_check', seq, larp, game, runtime, name } -> window.vimp.setupCheck({ seq,
//                      layer: { ok, text, family, label, root, mods, other }, game: { ok, text, path, auto, warn },
//                      client: { ok, text }, name: { ok, text, value } })   nothing is saved
//                    { cmd: 'setup_scan' } -> window.vimp.setupFound([{ family, label, root, exe }])   builds on this PC
//                    Save: { cmd: 'settings', larp, game, runtime, name, setup: 'done' } | Skip: { cmd: 'setup_done' }
//                    { cmd: 'browse', what, runtime }: runtime narrows the picker to that build's program
//   Resources (resources.vimp.app): { cmd: 'hub', force } -> window.vimp.hub({ base, tried, error, busy, current, resdir,
//                    personal, resources: [{ name, title, kind, personal, summary, official, downloads, tags, version, size,
//                    minVimp, dependencies, installed, own, ensured }] })   installed: the version the hub put here, or null;
//                    own: a folder of that name the hub did not put there (never replaced); ensured: in server.cfg's start list
//                    { cmd: 'hub_install', name } (what it needs too, then ensured) | { cmd: 'hub_remove', name } (to a backup)
//                    { cmd: 'hub_info', name } -> window.vimp.hubInfo({ name, error, readme, cover, screenshots, homepage }):
//                    a resource's README and pictures, for its window. Pictures are paths on the hub, shown from `base`.
//                    -> window.vimp.hubJob({ name, text, busy }) while it works, then a notice and window.vimp.hub(...)
//                    { cmd: 'hub_open', name } opens its page on the hub (no name: the hub itself)
//   News (vimp.app/news.json, cli/src/news.rs): { cmd: 'news', force } -> window.vimp.news({ off, tried, error,
//                    items: [{ id, date, until, kind, pinned, title: { <lang>: text }, text: { ... }, link }] })
//                    off: news = off in config.ini (the tab hides); link: whether it has one, opened by
//                    { cmd: 'news_open', id } (the host has the address, checked when it read the feed)
(() => {
  const $ = (s) => document.querySelector(s);
  const esc = (s) => String(s ?? '').replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
  const webview = window.chrome && window.chrome.webview;
  const mac = window.vimpPlatform === 'macos';
  if (mac) document.documentElement.classList.add('macos');
  const send = (m) => (window.ipc ? window.ipc.postMessage(JSON.stringify(m)) : webview ? webview.postMessage(m) : sample(m));

  // ---- languages ----
  // Every text the page shows is a key in launcher/locales/en.json; t(<key>) gives it in the language picked in
  // Settings (config.ini language=, empty: Windows' own), and in English when that language does not have it yet.
  // {name} in a text is filled from t's second argument. Plurals: key.one, key.other (and key.few, key.many...
  // where a language has them, Intl.PluralRules' names), through tn(<key>, n). How to add a language:
  // docs/TRANSLATING.md.
  const I18N = { en: {}, cur: {}, code: 'en', pref: null, list: [], plural: null };
  const fill = (s, v) => (v ? s.replace(/\{(\w+)\}/g, (m, k) => (v[k] != null ? v[k] : m)) : s);
  const t = (k, v) => fill(I18N.cur[k] ?? I18N.en[k] ?? k, v);
  // The same, with every {value} made safe for innerHTML (names, addresses and errors come from servers).
  const th = (k, v) => t(k, v && Object.fromEntries(Object.entries(v).map(([a, b]) => [a, esc(b)])));
  const tn = (k, n, v) => {
    const f = `${k}.${(I18N.plural || (I18N.plural = new Intl.PluralRules(I18N.code))).select(n)}`;
    return t(f in I18N.cur || f in I18N.en ? f : `${k}.other`, { n, ...v });
  };
  // Which file: the one picked, else the first of Windows' languages (navigator.languages) that has one; pt-PT
  // takes pt-BR when there is no pt-PT, and the other way round.
  const pickLang = (pref) => {
    const codes = I18N.list.map((x) => x.code), low = codes.map((c) => c.toLowerCase());
    for (const w of (pref ? [pref] : [...(navigator.languages || []), navigator.language]).filter(Boolean)) {
      const i = low.indexOf(w.toLowerCase());
      if (i >= 0) return codes[i];
      const base = w.toLowerCase().split('-')[0], j = low.findIndex((c) => c.split('-')[0] === base);
      if (j >= 0) return codes[j];
    }
    return 'en';
  };
  const getJson = (f) => mac ? Promise.resolve(window.vimpLocales[f] || {}) : fetch(`locales/${f}.json`).then((r) => (r.ok ? r.json() : {})).catch(() => ({}));
  async function loadLang(pref) {
    I18N.pref = pref || '';
    if (!I18N.list.length) { const l = await getJson('languages'); I18N.list = Array.isArray(l) && l.length ? l : [{ code: 'en', name: 'English' }]; }
    if (!Object.keys(I18N.en).length) I18N.en = await getJson('en');
    const code = pickLang(I18N.pref);
    I18N.cur = code === 'en' ? I18N.en : await getJson(code);
    I18N.code = code; I18N.plural = null;
    document.documentElement.lang = code;
    // index.html's own texts: data-i18n (the text), data-i18n-title, data-i18n-placeholder.
    document.querySelectorAll('[data-i18n]').forEach((el) => { el.textContent = t(el.dataset.i18n); });
    document.querySelectorAll('[data-i18n-title]').forEach((el) => { el.title = t(el.dataset.i18nTitle); });
    document.querySelectorAll('[data-i18n-placeholder]').forEach((el) => { el.placeholder = t(el.dataset.i18nPlaceholder); });
    if (mac) {
      $('#search + kbd').textContent = '⌘ K';
      document.querySelectorAll('#nav a[data-view="host"], #nav a[data-view="resources"], #nav a[data-view="news"]').forEach((el) => {
        el.setAttribute('aria-disabled', 'true'); el.title = t('mac.windows');
      });
    }
  }

  // The community, in the footer: [name sent in 'open', label, address shown on hover]. The host keeps the
  // same list (LINKS in cli/src/window.rs).
  const LINKS = [['discord', 'Discord', 'discord.gg/PAAVfqVw6M'], ['fluxer', 'Fluxer', 'fluxer.gg/d1mOVKb1'], ['github', 'GitHub', 'github.com/VI-MP/VI-MP']];
  // A server's icon (load_server_icon in its server.cfg), first in its row: `s.icon` is the address the host gives
  // the picture at, once it has it (cli/src/window.rs). The same space without one, so the names line up.
  const icon = (s) =>
    s.icon
      ? `<span class="sicon" style="background-image:url('${esc(s.icon)}')"></span>`
      : `<span class="sicon none" aria-hidden="true">${esc((Array.from((s.name || '').trim())[0] || '·').toUpperCase())}</span>`;
  // An icon for the design sample (the page opened in a browser, with no host): two letters on a colour.
  const sampleBanner = (from, to) => 'data:image/svg+xml,' + encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1280 400"><defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="${from}"/><stop offset="1" stop-color="${to}"/></linearGradient></defs><rect width="1280" height="400" fill="url(#g)"/><circle cx="980" cy="150" r="90" fill="#ffd27a" opacity=".85"/><path d="M0 330 L160 250 300 300 470 210 640 300 800 240 960 310 1120 260 1280 320 V400 H0z" fill="#0b0914" opacity=".55"/></svg>`);
  const sampleIcon = (colour, text) => 'data:image/svg+xml,' + encodeURIComponent(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 96 96"><rect width="96" height="96" fill="${colour}"/><text x="48" y="62" font-family="Arial" font-weight="700" font-size="40" text-anchor="middle" fill="#fff">${text}</text></svg>`);
  // ---- flags: a server's region (sets region "UK") as a small flag before its name --------------------------
  // Drawn here, 30 x 20: Windows has no flag emoji, and the launcher carries no picture files for them. Flags of
  // plain bands are a line each; the others are drawn by hand, simplified (no coats of arms, few stars). A region
  // with no drawing shows its two letters.
  const FLAG_BANDS = {
    DE: 'h:#000,#D00,#FFCE00', FR: 'v:#0055A4,#FFF,#EF4135', IT: 'v:#009246,#FFF,#CE2B37', IE: 'v:#169B62,#FFF,#FF883E',
    BE: 'v:#000,#FAE042,#ED2939', RO: 'v:#002B7F,#FCD116,#CE1126', NL: 'h:#AE1C28,#FFF,#21468B', RU: 'h:#FFF,#0039A6,#D52B1E',
    LU: 'h:#ED2939,#FFF,#00A1DE', HU: 'h:#CE2939,#FFF,#477050', BG: 'h:#FFF,#00966E,#D62612', LT: 'h:#FDB913,#006A44,#C1272D',
    EE: 'h:#0072CE,#000,#FFF', AT: 'h:#ED2939,#FFF,#ED2939', PL: 'h:#FFF,#DC143C', UA: 'h:#0057B7,#FFD700', ID: 'h:#CE1126,#FFF',
    NG: 'v:#008751,#FFF,#008751', PE: 'v:#D91023,#FFF,#D91023', CO: 'h:#FCD116,#FCD116,#003893,#CE1126',
    ES: 'h:#AA151B,#F1BF00,#F1BF00,#AA151B', LV: 'h:#9E3039,#9E3039,#FFF,#9E3039,#9E3039', AR: 'h:#74ACDF,#FFF,#74ACDF',
    TH: 'h:#A51931,#F4F5F8,#2D2A4A,#2D2A4A,#F4F5F8,#A51931', MX: 'v:#006847,#FFF,#CE1126', EG: 'h:#CE1126,#FFF,#000',
  };
  const star = (cx, cy, r, fill) => {
    const p = [];
    for (let i = 0; i < 10; i++) {
      const a = (Math.PI / 5) * i - Math.PI / 2, d = i % 2 ? r * 0.4 : r;
      p.push(`${(cx + d * Math.cos(a)).toFixed(2)},${(cy + d * Math.sin(a)).toFixed(2)}`);
    }
    return `<polygon points="${p.join(' ')}" fill="${fill}"/>`;
  };
  const bg = (c) => `<rect width="30" height="20" fill="${c}"/>`;
  const cross = (x, y, w, c) => `<path d="M${x - w / 2} 0h${w}v20h${-w}zM0 ${y - w / 2}h30v${w}H0z" fill="${c}"/>`;
  const FLAG_DRAWN = {
    GB: () => `${bg('#012169')}<path d="M0 0L30 20M30 0L0 20" stroke="#FFF" stroke-width="4"/><path d="M0 0L30 20M30 0L0 20" stroke="#C8102E" stroke-width="1.6"/>${cross(15, 10, 6, '#FFF')}${cross(15, 10, 3.6, '#C8102E')}`,
    US: () => `${bg('#B22234')}<path d="M0 1.54h30v1.54H0zM0 4.62h30v1.54H0zM0 7.7h30v1.54H0zM0 10.78h30v1.54H0zM0 13.86h30v1.54H0zM0 16.94h30v1.54H0z" fill="#FFF"/><rect width="12" height="10.78" fill="#3C3B6E"/>${[2, 6, 10].map((x) => [2, 5.4, 8.8].map((y) => `<circle cx="${x}" cy="${y}" r=".8" fill="#FFF"/>`).join('')).join('')}`,
    CA: () => `${bg('#FFF')}<path d="M0 0h7.5v20H0zM22.5 0H30v20h-7.5z" fill="#D80621"/><path d="M15 4l1.2 2.4 1.6-.6-.5 3 2-.9-.4 1.6 1.6.5-2.9 2.4.4 1.2-2.6-.4v3h-.8v-3l-2.6.4.4-1.2-2.9-2.4 1.6-.5-.4-1.6 2 .9-.5-3 1.6.6z" fill="#D80621"/>`,
    SE: () => `${bg('#006AA7')}${cross(11, 10, 4, '#FECC00')}`,
    DK: () => `${bg('#C8102E')}${cross(10.5, 10, 3, '#FFF')}`,
    FI: () => `${bg('#FFF')}${cross(10.5, 10, 5, '#003580')}`,
    NO: () => `${bg('#BA0C2F')}${cross(11, 10, 6, '#FFF')}${cross(11, 10, 3, '#00205B')}`,
    IS: () => `${bg('#02529C')}${cross(11, 10, 6, '#FFF')}${cross(11, 10, 3, '#DC1E35')}`,
    CH: () => `${bg('#DA291C')}<path d="M12.5 4h5v12h-5zM9 7.5h12v5H9z" fill="#FFF"/>`,
    JP: () => `${bg('#FFF')}<circle cx="15" cy="10" r="6" fill="#BC002D"/>`,
    BR: () => `${bg('#009B3A')}<path d="M15 2.5L27 10 15 17.5 3 10z" fill="#FEDF00"/><circle cx="15" cy="10" r="4.2" fill="#002776"/>`,
    TR: () => `${bg('#E30A17')}<circle cx="11" cy="10" r="5" fill="#FFF"/><circle cx="12.3" cy="10" r="4" fill="#E30A17"/>${star(17, 10, 2.4, '#FFF')}`,
    IL: () => `${bg('#FFF')}<path d="M0 2.5h30V5H0zM0 15h30v2.5H0z" fill="#0038B8"/><path d="M15 6.2l3.3 5.7h-6.6zM15 13.8l-3.3-5.7h6.6z" fill="none" stroke="#0038B8" stroke-width=".8"/>`,
    CN: () => `${bg('#DE2910')}${star(6, 6, 3.4, '#FFDE00')}`,
    VN: () => `${bg('#DA251D')}${star(15, 10, 5.4, '#FF0')}`,
    PT: () => `${bg('#F00')}<rect width="12" height="20" fill="#060"/><circle cx="12" cy="10" r="3.4" fill="#FF0"/>`,
    GR: () => `${bg('#0D5EAF')}<path d="M0 2.22h30v2.22H0zM0 6.67h30v2.22H0zM0 11.11h30v2.22H0zM0 15.56h30v2.22H0z" fill="#FFF"/><rect width="11.1" height="11.1" fill="#0D5EAF"/><path d="M4.44 0h2.22v11.1H4.44zM0 4.44h11.1v2.22H0z" fill="#FFF"/>`,
    CZ: () => `${bg('#FFF')}<rect y="10" width="30" height="10" fill="#D7141A"/><path d="M0 0l15 10L0 20z" fill="#11457E"/>`,
    IN: () => `${bg('#FFF')}<rect width="30" height="6.67" fill="#F93"/><rect y="13.33" width="30" height="6.67" fill="#138808"/><circle cx="15" cy="10" r="2.6" fill="none" stroke="#000080" stroke-width=".7"/>`,
    AE: () => `${bg('#FFF')}<rect width="30" height="6.67" fill="#00732F"/><rect y="13.33" width="30" height="6.67" fill="#000"/><rect width="7.5" height="20" fill="#F00"/>`,
    CL: () => `${bg('#FFF')}<rect y="10" width="30" height="10" fill="#D52B1E"/><rect width="10" height="10" fill="#0039A6"/>${star(5, 5, 2.8, '#FFF')}`,
    EU: () => `${bg('#039')}${Array.from({ length: 12 }, (_, i) => `<circle cx="${(15 + 6 * Math.sin((Math.PI / 6) * i)).toFixed(2)}" cy="${(10 - 6 * Math.cos((Math.PI / 6) * i)).toFixed(2)}" r=".9" fill="#FC0"/>`).join('')}`,
  };
  const flagArt = (code) => {
    if (FLAG_DRAWN[code]) return FLAG_DRAWN[code]();
    const b = FLAG_BANDS[code];
    if (!b) return '';
    const cols = b.slice(2).split(','), n = cols.length, v = b[0] === 'v';
    return cols.map((c, i) => `<rect shape-rendering="crispEdges" ${v ? `x="${(30 / n) * i}" width="${30 / n + 0.05}" height="20"` : `y="${(20 / n) * i}" width="30" height="${20 / n + 0.05}"`} fill="${c}"/>`).join('');
  };
  // A region's name in the launcher's language: the browser's own for countries; EU, which it does not name, from
  // the locale file (region.EU).
  let regionNames = null, regionLang = '';
  const regionName = (code) => {
    if (code === 'EU') return t('region.EU');
    const lang = document.documentElement.lang || 'en';
    try {
      if (!regionNames || regionLang !== lang) { regionNames = new Intl.DisplayNames([lang], { type: 'region' }); regionLang = lang; }
      return regionNames.of(code) || code;
    } catch { return code; }
  };
  // The flag of a server's region, in a column of its own between the players and the ping (the only picture
  // before a name is the server's icon); nothing when it names none.
  const flag = (s) => {
    const code = /^[A-Z]{2}$/.test(s.region || '') ? s.region : '';
    if (!code) return '';
    const art = flagArt(code), name = regionName(code);
    return art
      ? `<svg class="flag" viewBox="0 0 30 20" role="img" aria-label="${esc(name)}"><title>${esc(name)}</title>${art}</svg>`
      : `<span class="flag code" title="${esc(name)}">${code}</span>`;
  };
  // A server's mode: [its name, its css class]. The three known ones are translated; any other is shown as it comes.
  const modeOf = (k) => (['rp', 'free', 'races'].includes(k) ? [t(`mode.${k}`), k] : [k || '', '']);
  // [id, filter]: the label is t('filter.<id>').
  // The Mode column's menu. st.filter is a mode ('all', one of MODES or any other mode a server announces);
  // st.room and st.open are the two switches under it (has room, no password).
  const MODES = ['rp', 'free', 'races'];
  const TOGGLES = [['room', (s) => s.players < s.slots], ['open', (s) => !s.locked]];
  const byMode = (m) => (m === 'all' ? () => true : (s) => (s.mode || '') === m);
  const byToggles = (s) => TOGGLES.every(([k, f]) => !st[k] || f(s));
  // Servers' tabs: by where a server comes from (Public, Added, Local), then your own lists (Favorites,
  // Recent). A server can be in more than one (a public server you also added and starred).
  // [id, filter]: the label is t('source.<id>').
  const SOURCES = [
    ['public', (s) => !!s.public],
    ['added', (s) => !!s.manual],
    ['local', (s) => (s.local || s.lan) && s.from !== 'recent'],
    ['favorites', (s) => !!s.fav],
    ['recent', (s) => !!s.recent],
  ];
  // Your own lists: never picked by themselves as the first tab.
  const MINE = ['favorites', 'recent'];
  let savedSrc = null;
  try { savedSrc = localStorage.getItem('vimp.source'); } catch (_) { /* no storage */ }
  const st = { servers: [], sel: null, view: 'all', src: SOURCES.some((x) => x[0] === savedSrc) ? savedSrc : null, filter: 'all', q: '', info: {}, update: null, updHidden: false, confirm: null, versions: null, verAsked: false, verPick: null, verConfirm: null, gone: { manual: new Set(), recent: new Set() }, join: null, joinTick: null, session: null, news: null, newsFresh: new Set() };
  // The made-up steps of the join screen until the host says how far it is: join.step<n> and join.step<n>.sub.
  const JOIN_STEPS = [1, 2, 3, 4];
  const JOIN_PHASE = ['client', 'client', 'launch', 'network'];

  const pingClass = (p) => (p == null ? '' : p < 80 ? 'p-ok' : p < 160 ? 'p-warn' : 'p-bad');
  const alive = (s) => s.ping != null;
  // Not asked yet (the list comes first, the ping a moment later): not drawn as a server that does not answer.
  const waiting = (s) => !alive(s) && !!s.pending;
  // Answering first, then the ones still being asked, then the ones that do not answer.
  const reported = (s) => mac && !!s.listed;
  const rank = (s) => (alive(s) || reported(s) ? 2 : waiting(s) ? 1 : 0);
  const inSource = (k) => SOURCES.find((x) => x[0] === k)[1];
  // The list the current view or tab shows, before the mode filter and the search.
  const inView = (s) => inSource(st.src || 'public')(s);
  const onTab = (k) => st.view === 'all' && (st.src || 'public') === k;
  const inRecent = () => onTab('recent');
  // Which rows have a remove button: Added (out of the list for good) and Recent (forget it).
  const removable = (s) => (onTab('added') && !!s.manual) || (inRecent() && s.recent);
  // Until a tab is picked: the first one with something in it.
  const pickSource = () => {
    if (st.src) return;
    const s = SOURCES.find((x) => !MINE.includes(x[0]) && st.servers.some(x[1]));
    if (s) st.src = s[0];
  };
  const setSource = (k) => {
    st.src = k; st.confirm = null;
    try { localStorage.setItem('vimp.source', k); } catch (_) { /* no storage */ }
    drawList();
  };

  function visible() {
    const q = st.q.trim().toLowerCase();
    return st.servers
      .filter(inView)
      .filter(byMode(st.filter))
      .filter(byToggles)
      .filter((s) => !q || [s.name, s.sub, s.addr, ...(s.resources || [])].join(' ').toLowerCase().includes(q))
      .sort((a, b) => rank(b) - rank(a) || !!b.featured - !!a.featured || bySort(a, b) || !!b.official - !!a.official || !!b.verified - !!a.verified || !!b.fav - !!a.fav || b.players - a.players);
  }
  // A click on Players or Ping sorts by it (players most first, ping lowest first), a second click turns it round,
  // a third goes back to the usual order. Servers that do not answer stay at the bottom either way.
  const SORTS = { players: (a, b) => b.players - a.players, ping: (a, b) => (a.ping ?? 1e9) - (b.ping ?? 1e9) };
  const bySort = (a, b) => (st.sort ? SORTS[st.sort](a, b) * (st.sortRev ? -1 : 1) : 0);
  const cycleSort = (k) => {
    if (st.sort !== k) { st.sort = k; st.sortRev = false; } else if (!st.sortRev) st.sortRev = true; else st.sort = null;
    drawList();
  };
  const drawSortHeads = () => document.querySelectorAll('th[data-sort]').forEach((h) => {
    h.classList.toggle('sorted', st.sort === h.dataset.sort);
    h.classList.toggle('rev', st.sort === h.dataset.sort && !!st.sortRev);
  });

  function drawList() {
    const rows = visible();
    if (!rows.some((s) => s.id === st.sel)) st.sel = rows.length ? rows[0].id : null;
    const inAdded = st.view === 'all' && st.src === 'added';
    const firstDead = mac ? -1 : rows.findIndex((s) => !alive(s) && !waiting(s));
    const dead = firstDead < 0 ? 0 : rows.length - firstDead;
    $('#rows').innerHTML = rows.map((s, i) => {
      const m = modeOf(s.mode);
      const full = alive(s) && s.players >= s.slots;
      // A line above the servers that do not answer, when some do.
      const gap = i === firstDead && i > 0 ? `<tr class="gap"><td colspan="7">${esc(t('list.noanswer', { n: dead }))}</td></tr>` : '';
      const play = (mac ? macCanPlay(s) && !st.session : alive(s)) ? `<span class="play ${full ? 'qplay' : ''}" data-play title="${esc(full ? 'Join Smart Queue' : t('detail.connect'))}">${esc(full ? 'Queue' : 'Connect')}</span>` : '';
      const rm = removable(s) ? `<span class="rm" data-rm title="${esc(t(inRecent() ? 'list.rm.recent' : 'list.rm.added'))}">✕</span>` : '';
      return `${gap}<tr data-id="${esc(s.id)}" class="${s.id === st.sel ? 'sel' : ''} ${mac || alive(s) || waiting(s) ? '' : 'offline'} ${s.photo ? 'hasbg' : ''}"${s.banner && !s.photo ? ' data-banner' : ''}>
        <td>${s.photo ? `<i class="rbg" style="--bg:url('${esc(s.photo)}')"></i>` : ''}<span class="fav ${s.fav ? 'on' : ''}" data-fav title="${esc(t(s.fav ? 'list.fav.off' : 'list.fav.on'))}">${s.fav ? '★' : '☆'}</span></td>
        <td class="name"><div class="nrow">${icon(s)}<div class="ntext"><div class="nl"><b title="${esc(s.name)}">${esc(s.name)}</b>${s.featured ? '<span class="tag featured" title="Featured ViceM server">★</span>' : s.official ? `<span class="tag official" title="${esc(t('tag.official.title'))}">${esc(t('tag.official'))}</span>` : s.verified ? '<span class="tag verified" title="Verified by ViceM Masterlist">✓</span>' : ''}${s.locked ? `<span class="lock" title="${esc(t('tag.locked'))}">${LOCK}</span>` : ''}${s.manual && !inAdded ? `<span class="tag" title="${esc(t('tag.added.title'))}">${esc(t('tag.added'))}</span>` : ''}</div><small>${esc(s.sub || s.addr)}</small></div></div></td>
        <td class="mode"><i class="mdot ${m[1]}"></i>${esc(m[0])}</td>
        <td><div class="players ${full ? 'full' : ''}"><span class="num">${alive(s) || ((waiting(s) || reported(s)) && s.slots) ? `${s.players}<em>/${s.slots}</em>` : '–'}</span>${full ? `<span class="fulltag">${esc(t('list.full'))}</span>` : ''}</div></td>
        <td class="reg">${flag(s)}</td>
        <td class="r"><span class="ping ${pingClass(s.ping)}${waiting(s) ? ' wait' : ''}">${alive(s) ? `${s.ping}<small>${esc(t('unit.ms'))}</small>` : waiting(s) ? '<i></i><i></i><i></i>' : '–'}</span></td>
        <td class="x">${play}${rm}</td></tr>`;
    }).join('');
    watchBanners();
    if (mac) drawMacRowArt();
    const empty = $('#empty');
    empty.hidden = rows.length > 0;
    if (!rows.length) empty.innerHTML = emptyText();
    const shown = st.servers.filter(inView), on = shown.filter(alive);
    $('#count').textContent = mac ? tn('mac.count', shown.length) : t('list.count', { online: on.length, playing: on.reduce((n, s) => n + s.players, 0) });
    drawModes(shown);
    drawSortHeads();
    $('#sources').hidden = st.view !== 'all';
    // (After the first state: until then the tab is not picked yet.)
    const pubOn = !!st.got && st.view === 'all' && (st.src || 'public') === 'public';
    if (pubOn !== st.pubOn) { st.pubOn = pubOn; send({ cmd: 'public', on: pubOn }); }
    $('#sources').innerHTML = SOURCES.filter(([k]) => !mac || ['public', 'added', 'favorites'].includes(k)).map(([k, f]) => `<a data-src="${k}" class="${k === (st.src || 'public') ? 'on' : ''}${k === MINE[0] ? ' mine' : ''}">${esc(t(`source.${k}`))}<em>${k === 'public' ? publicCount() : st.servers.filter(f).length}</em></a>`).join('')
      + `<span class="src-note">${esc(sourceNote())}</span>`;
    // Remove all (Added) or Clear (Recent), when there is something to take out.
    const clr = $('#btn-clear');
    const n = shown.filter(removable).length;
    clr.hidden = !n;
    // A trash icon; its words are the tooltip (and what the confirm line under it says).
    clr.innerHTML = TRASH; clr.title = t(inRecent() ? 'list.clear.recent' : 'list.clear.added');
    if (!n && st.confirm) st.confirm = null;
    drawConfirm();
    drawDetail(); updateFriendsBadge(); if (st.friendsOpen) drawFriendsDrawer();
  }
  // WebKit positions absolute descendants of <tr> against the window. Paint the same banner
  // behind each row, with its box measured in scroll-content coordinates.
  let macArtLayer, macArtResize;
  let macArtSlots = new Map();
  function drawMacRowArt() {
    const wrap = $('.table-wrap'), table = wrap.querySelector('table');
    if (!macArtLayer) {
      macArtLayer = document.createElement('div');
      macArtLayer.className = 'row-art-layer';
      macArtLayer.setAttribute('aria-hidden', 'true');
      wrap.prepend(macArtLayer);
      macArtResize = new ResizeObserver(drawMacRowArt);
      macArtResize.observe(wrap);
      macArtResize.observe(table);
      wrap.addEventListener('pointerover', (e) => paintMacHover(e.target.closest('tr[data-id]')));
      wrap.addEventListener('pointerleave', () => paintMacHover(null));
    }
    const frame = wrap.getBoundingClientRect();
    if (!frame.width || !frame.height) { macArtLayer.replaceChildren(); macArtSlots.clear(); return; }
    const rows = Array.from(table.querySelectorAll('tr.hasbg[data-id]'));
    // Reconcile by id so hover transitions do not restart when the list is refreshed.
    const visibleIds = new Set(rows.map((row) => row.dataset.id));
    for (const [id, slot] of macArtSlots) {
      if (!visibleIds.has(id)) { slot.remove(); macArtSlots.delete(id); }
    }
    for (const row of rows) {
      const oldArt = row.querySelector('.rbg');
      if (!oldArt) continue;
      let slot = macArtSlots.get(row.dataset.id);
      if (!slot) {
        slot = document.createElement('div');
        slot.className = 'row-art-slot';
        slot.append(oldArt.cloneNode(false));
        macArtLayer.append(slot);
        macArtSlots.set(row.dataset.id, slot);
      }
      const art = slot.firstElementChild;
      const bg = oldArt.style.getPropertyValue('--bg');
      if (bg !== art.style.getPropertyValue('--bg')) art.style.setProperty('--bg', bg);
      const rect = row.getBoundingClientRect();
      slot.style.left = String(rect.left - frame.left + wrap.scrollLeft) + 'px';
      slot.style.top = String(rect.top - frame.top + wrap.scrollTop) + 'px';
      slot.style.width = String(rect.width) + 'px';
      slot.style.height = String(rect.height) + 'px';
      slot.classList.toggle('sel', row.classList.contains('sel'));
      slot.classList.toggle('hover', row.matches(':hover'));
    }
  }

  function paintMacHover(row) {
    const active = row?.dataset.id;
    for (const [id, slot] of macArtSlots) slot.classList.toggle('hover', id === active);
  }

  const TRASH = '<svg viewBox="0 0 14 14" aria-hidden="true"><path d="M5 1h4l.5 1H12v1.5H2V2h2.5zM3 4.5h8l-.6 8.5H3.6z" fill="currentColor"/></svg>';
  const LOCK = '<svg viewBox="0 0 12 14" aria-hidden="true"><path d="M3 6V4a3 3 0 0 1 6 0v2h1.5v8h-9V6H3zm1.6 0h2.8V4a1.4 1.4 0 0 0-2.8 0v2z" fill="currentColor"/></svg>';
  const FUNNEL = '<svg viewBox="0 0 14 14" aria-hidden="true"><path d="M1 2h12L8.5 7.5V12l-3 1.5v-6z" fill="currentColor"/></svg>';
  // The Mode column's header: its name, the mode picked, and a button that opens the menu with each mode's count
  // (in the tab, with the two switches applied) and the two switches.
  function drawModes(shown) {
    const pool = shown.filter(byToggles);
    const extra = [...new Set(pool.map((s) => s.mode || '').filter((m) => m && !MODES.includes(m)))].sort();
    const list = ['all', ...MODES, ...extra];
    if (!list.includes(st.filter)) st.filter = 'all';
    const label = (m) => (m === 'all' ? t('filter.all') : modeOf(m)[0]);
    const active = st.filter !== 'all' || TOGGLES.some(([k]) => st[k]);
    $('#modepick').innerHTML = `<span>${esc(t('list.mode'))}</span>${st.filter !== 'all' ? `<b class="mode ${modeOf(st.filter)[1]}">${esc(label(st.filter))}</b>` : ''}`
      + `<i class="fbtn ${active ? 'on' : ''}" title="${esc(t('list.mode.filter'))}">${FUNNEL}</i>`;
    $('#modemenu').innerHTML = list.map((m) => {
      const n = pool.filter(byMode(m)).length;
      return `<a data-mode="${esc(m)}" class="${m === st.filter ? 'on' : ''} ${n ? '' : 'none'}"><span class="mode ${m === 'all' ? '' : modeOf(m)[1]}">${esc(label(m))}</span><em>${n}</em></a>`;
    }).join('')
      + `<hr>` + TOGGLES.map(([k]) => `<a data-tog="${k}" class="tog ${st[k] ? 'on' : ''}"><i></i>${esc(t(`filter.${k}`))}</a>`).join('');
  }
  const toggleModes = (on) => { $('#modemenu').hidden = !(on ?? $('#modemenu').hidden); };
  const toggleDirect = (on) => {
    $('#directbox').hidden = !on;
    if (on) setTimeout(() => $('#direct').focus(), 0);
  };
  // Public's number: the list's own, the last one fetched while the tab is closed (nothing until it is opened).
  const publicCount = () => {
    const p = st.info.publicList || {};
    return p.open ? st.servers.filter(inSource('public')).length : p.tried ? p.count : '';
  };
  // A line under the tabs: what the tab is.
  function sourceNote() {
    if ((st.src || 'public') === 'public') {
      const p = st.info.publicList || {};
      if (mac) return p.errorKey ? t('mac.list_error') : t('mac.source');
      return p.error ? t('note.public.error', { error: p.error }) : t('note.public');
    }
    return t(`note.${['added', 'favorites', 'recent'].includes(st.src) ? st.src : 'local'}`);
  }
  function emptyText() {
    const searching = st.q.trim() || st.filter !== 'all' || TOGGLES.some(([k]) => st[k]);
    // empty.<case> is the title, empty.<case>.sub the line under it.
    const say = (k, v) => `<b>${esc(t(`empty.${k}`))}</b>${th(`empty.${k}.sub`, v)}`;
    if (searching && st.servers.some(inView)) return say('nomatch');
    if (['favorites', 'recent', 'added', 'local'].includes(st.src)) return say(st.src);
    const p = st.info.publicList || {};
    if (!p.tried) return say('loading');
    if ((p.error || p.errorKey) && !p.count) return say('nopublic', { error: p.errorKey ? t(p.errorKey) : p.error });
    return say('public');
  }
  // Remove all / Clear recent, asked first.
  function drawConfirm() {
    const el = $('#confirm'), c = st.confirm;
    el.hidden = !c;
    if (!c) { el.innerHTML = ''; return; }
    const n = st.servers.filter(inView).filter(removable).length;
    const favs = st.servers.filter(inView).filter((s) => removable(s) && s.fav).length;
    el.innerHTML = c === 'recent'
      ? `<div><b>${esc(t('confirm.recent'))}</b><span>${esc(tn('confirm.recent.sub', n))}</span></div>
         <div class="btn2 danger" id="confirm-ok">${esc(t('list.clear.recent'))}</div><div class="btn2 ghost" id="confirm-no">${esc(t('common.cancel'))}</div>`
      : `<div><b>${esc(tn('confirm.added', n))}</b><span>${esc(t('confirm.added.sub'))}${favs ? ` ${esc(tn('confirm.added.favs', favs))}` : ''}</span></div>
         <div class="btn2 danger" id="confirm-ok">${esc(t('list.clear.added'))}</div><div class="btn2 ghost" id="confirm-no">${esc(t('common.cancel'))}</div>`;
  }
  // What was just removed: a state the host was already making may still have it. Kept out until a state
  // comes without it.
  const hide = (list) => {
    ['manual', 'recent'].forEach((k) => {
      const key = (s) => (k === 'manual' ? s.manual : s.addr);
      const still = new Set(list.filter((s) => s[k]).map(key));
      st.gone[k].forEach((a) => { if (!still.has(a)) st.gone[k].delete(a); });
      list.forEach((s) => { if (s[k] && st.gone[k].has(key(s))) s[k] = k === 'manual' ? null : false; });
    });
    return list;
  };
  const removeOne = (s) => {
    if (!s) return;
    if (inRecent()) send({ cmd: 'recent_remove', addr: s.addr });
    else if (s.manual) send({ cmd: 'manual', addr: s.manual, on: false });
    // Gone from the list now; the host's next state agrees (see hide()).
    const i = st.servers.indexOf(s);
    if (inRecent()) { st.gone.recent.add(s.addr); s.recent = false; } else { st.gone.manual.add(s.manual); s.manual = null; }
    if (st.sel === s.id) { const v = visible(); st.sel = v.length ? v[Math.min(i, v.length - 1)].id : null; }
    drawList();
  };
  const clearAll = () => {
    const c = st.confirm; st.confirm = null;
    if (c === 'recent') { send({ cmd: 'recent_remove', all: true }); st.servers.forEach((s) => { if (s.recent) st.gone.recent.add(s.addr); s.recent = false; }); }
    else { send({ cmd: 'manual_clear' }); st.servers.forEach((s) => { if (s.manual) st.gone.manual.add(s.manual); s.manual = null; }); }
    drawList();
  };

  const bannersAsked = new Set();
  // A server's banner, asked of the host once for each banner it says it has (the list does not carry them):
  // when it is opened, or when its row scrolls into view (see watchBanners).
  function askBanner(s) {
    if (!s || !s.banner || s.photo || bannersAsked.has(`${s.addr}|${s.banner}`)) return;
    bannersAsked.add(`${s.addr}|${s.banner}`);
    send({ cmd: 'banner', addr: s.addr });
  }
  // Rows whose banner is not here yet: asked only once they are (nearly) on screen, so a long public list does
  // not fetch every banner at once.
  let bannerSeen = null;
  function watchBanners() {
    if (!('IntersectionObserver' in window)) return;
    if (!bannerSeen) {
      bannerSeen = new IntersectionObserver((seen) => seen.forEach((e) => {
        if (!e.isIntersecting) return;
        bannerSeen.unobserve(e.target);
        askBanner(st.servers.find((x) => x.id === e.target.dataset.id));
      }), { root: $('.table-wrap'), rootMargin: '200px 0px' });
    }
    bannerSeen.disconnect();
    $('#rows').querySelectorAll('tr[data-banner]').forEach((tr) => bannerSeen.observe(tr));
  }
  // The game Connect started, as the host follows it (window.vimp.session): starting (no second Connect until it
  // is in or gone), ingame, running (it runs, and the server does not say whether the player got there).
  const starting = () => !!st.session && st.session.stage === 'starting';
  const playingOn = (s) => !!st.session && st.session.stage === 'ingame' && !!s && st.session.addr === s.addr;
  // Connect: while the game starts it says so and waits, with a bar that moves; on the server you play on, "In game".
  const macCanPlay = (s) => !!(st.info?.macPlay && !st.info.macClientUpdating && s?.listed && !s.locked && !(s.slots > 0 && s.players >= s.slots));
  function connectButton(s, can) {
    if (mac && st.info?.macClientUpdating) {
      return `<div class="connect no" aria-disabled="true"><span>${esc(t('mac.update_wait'))}</span></div>`;
    }
    if (mac && !st.info?.macPlay) {
      if (st.info?.macSupported && s?.listed && !s.locked) {
        return `<button type="button" class="connect mac-action" data-mac-update><span>${esc(t('mac.install_client'))}</span></button>`;
      }
      const key = st.info?.macBrowseOnly ? 'mac.browse_only' : st.info?.macSupported ? 'mac.play_unavailable' : 'mac.play';
      return `<div class="connect no" aria-disabled="true"><span>${esc(t(key))}</span></div>`;
    }
    if (mac) can = macCanPlay(s) && !st.session;
    if (starting()) return `<div class="connect no busy" id="connect" title="${esc(t('session.starting.hint'))}"><span>${esc(t('session.starting.btn'))}</span></div>`;
    if (playingOn(s)) return `<div class="connect no in" id="connect"><span>${esc(t('session.ingame.btn'))}</span></div>`;
    if (!mac && alive(s) && s.slots > 0 && s.players >= s.slots) {
      const inQ = st.queue && st.queue.id === s.id;
      return `<div class="connect queue-btn ${inQ ? 'in-q' : ''}" id="connect"><span>${inQ ? 'In Queue…' : 'Join Queue'}</span><small>${s.players}/${s.slots}</small></div>`;
    }
    return `<div class="connect ${can ? '' : 'no'}" id="connect"><span>${esc(t(mac ? (can ? 'mac.play_vodka' : 'mac.play_unavailable') : !alive(s) ? 'detail.connect.noanswer' : can ? 'detail.connect' : 'detail.connect.full'))}</span><small>${can ? esc(t('key.enter')) : ''}</small></div>`;
  }
  // The footer's first words while a game of ours runs: what it is doing, and on which server.
  function sessionFooter() {
    const x = st.session;
    if (!x || !['starting', 'ingame', 'running'].includes(x.stage)) return '';
    const name = x.name || x.addr || '';
    return `<span class="sess ${x.stage}" title="${esc(t(`session.${x.stage}.hint`))}"><i class="p"></i>${th(`session.${x.stage}`, { name })}</span>`;
  }
  // A Connect that must wait says why, once, instead of starting a second game.
  const waitForGame = (s) => {
    if (st.join && st.join.active && !st.join.error) return true;
    if (!starting() && !playingOn(s)) return false;
    window.vimp.notice({ kind: 'info', text: t(starting() ? 'session.starting.hint' : 'session.ingame.hint') });
    return true;
  };

  // A server's name over its banner: long names get a smaller size (and at most two lines, see .photo h2),
  // so they never cover the whole picture. The full name stays on hover.
  function titleFit(name) {
    const n = String(name || '').length;
    return n > 44 ? 'fit-3' : n > 30 ? 'fit-2' : n > 18 ? 'fit-1' : '';
  }

  function macPlayProblem(server) {
    const issue = st.info?.macPlayIssue;
    if (!mac || !issue || issue.id !== server.id) return '';
    const version = issue.versionProblem && issue.required
      ? `<span>${th('mac.update_required', { version: issue.required })}</span>` : '';
    const disabled = st.info.macClientUpdating || !!st.session;
    const action = issue.versionProblem
      ? `<button type="button" class="btn2 sm mac-action" data-mac-server-update="${esc(server.id)}" ${disabled ? 'disabled' : ''}>
           ${esc(t(st.info.macClientUpdating ? 'mac.update_wait' : 'mac.update_check'))}</button>` : '';
    return `<div class="vermatch" role="status"><div class="vm-row">
      <div><b>${esc(t(issue.key))}</b>${version}${issue.versionProblem && st.session ? `<span>${esc(t('mac.update_close_game'))}</span>` : ''}</div>
      ${action}</div></div>`;
  }


  // ---- ViceM v5: Mode-specific GTA 6 Vice City 16:9 Preview Banners ----
  function serverBannerUrl(s) {
    if (!s) return '';
    if (s.photo) return s.photo;
    if (s.banner_url && /^(https?:|data:)/i.test(s.banner_url)) return s.banner_url;
    if (s.banner && /^(https?:|data:)/i.test(s.banner)) return s.banner;
    const mode = (s.mode || 'free').toLowerCase();
    const palettes = {
      rp: {
        sky1: '#120826', sky2: '#4c1d6e', sky3: '#ec4899', sun1: '#fde68a', sun2: '#fb7185',
        glow: '#f472b6', water: '#1e1038', accent: '#22d3ee', label: 'VICE CITY ROLEPLAY',
      },
      free: {
        sky1: '#09152b', sky2: '#1d4ed8', sky3: '#06b6d4', sun1: '#fef08a', sun2: '#fb923c',
        glow: '#38bdf8', water: '#0b1c36', accent: '#a855f7', label: 'LEONIDA FREEROAM',
      },
      races: {
        sky1: '#09071a', sky2: '#31105c', sky3: '#e11d48', sun1: '#67e8f9', sun2: '#c084fc',
        glow: '#22d3ee', water: '#0f0722', accent: '#f43f5e', label: 'MIDNIGHT STREET RACING',
      },
      survival: {
        sky1: '#140c18', sky2: '#3b1d2e', sky3: '#d97706', sun1: '#fcd34d', sun2: '#ea580c',
        glow: '#f59e0b', water: '#160d18', accent: '#fb7185', label: 'LEONIDA SURVIVAL',
      },
    };
    const p = palettes[mode] || palettes.free;
    const svg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 960 540" preserveAspectRatio="xMidYMid slice">
      <defs>
        <linearGradient id="sky" x1="0" y1="0" x2="0.2" y2="1">
          <stop offset="0%" stop-color="${p.sky1}"/>
          <stop offset="56%" stop-color="${p.sky2}"/>
          <stop offset="100%" stop-color="${p.sky3}"/>
        </linearGradient>
        <radialGradient id="sun" cx="68%" cy="54%" r="36%">
          <stop offset="0%" stop-color="${p.sun1}" stop-opacity="0.96"/>
          <stop offset="42%" stop-color="${p.sun2}" stop-opacity="0.72"/>
          <stop offset="100%" stop-color="${p.glow}" stop-opacity="0"/>
        </radialGradient>
        <linearGradient id="sea" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stop-color="${p.sky3}" stop-opacity="0.45"/>
          <stop offset="40%" stop-color="${p.water}"/>
          <stop offset="100%" stop-color="#060510"/>
        </linearGradient>
      </defs>
      <rect width="960" height="540" fill="url(#sky)"/>
      <circle cx="655" cy="292" r="210" fill="url(#sun)"/>
      <circle cx="655" cy="292" r="76" fill="${p.sun1}" opacity="0.92"/>
      <g fill="${p.sky2}" opacity="0.34">
        <rect x="570" y="316" width="170" height="6" rx="3"/>
        <rect x="578" y="330" width="154" height="7" rx="3"/>
        <rect x="590" y="346" width="130" height="8" rx="4"/>
      </g>
      <path d="M0 365 L0 292 L36 292 L36 250 L68 250 L68 282 L94 282 L94 218 L138 218 L138 276 L166 276 L166 236 L210 236 L210 294 L256 294 L256 205 L296 205 L296 266 L334 266 L334 240 L372 240 L372 302 L440 302 L440 278 L474 278 L474 322 L560 322 L560 288 L596 288 L596 330 L740 330 L740 264 L782 264 L782 306 L826 306 L826 244 L868 244 L868 294 L916 294 L916 270 L960 270 L960 365 Z" fill="#0d081d" opacity="0.78"/>
      <rect y="356" width="960" height="184" fill="url(#sea)"/>
      <g stroke="${p.accent}" stroke-opacity="0.38" stroke-width="2">
        <line x1="560" y1="382" x2="750" y2="382"/><line x1="585" y1="402" x2="725" y2="402"/><line x1="608" y1="424" x2="704" y2="424"/>
      </g>
      <g fill="#080514" opacity="0.92">
        <path d="M78 540 C86 438 104 345 130 258 L142 262 C118 352 103 442 98 540 Z"/>
        <path d="M135 260 C92 242 54 252 24 282 C60 266 95 264 132 272 Z"/>
        <path d="M136 258 C108 214 68 198 30 212 C72 214 102 228 130 264 Z"/>
        <path d="M138 258 C154 212 196 198 232 218 C196 216 168 228 144 264 Z"/>
        <path d="M138 262 C176 248 216 262 244 296 C208 276 176 272 140 274 Z"/>
        <path d="M884 540 C874 448 858 370 836 296 L826 300 C846 374 860 452 868 540 Z"/>
        <path d="M832 298 C868 282 904 292 932 320 C898 306 868 304 834 310 Z"/>
        <path d="M830 296 C806 258 768 248 738 268 C772 264 798 274 824 302 Z"/>
        <path d="M832 296 C856 254 892 246 924 262 C890 262 864 274 838 302 Z"/>
      </g>
    </svg>`;
    return 'data:image/svg+xml,' + encodeURIComponent(svg);
  }

  function drawDetail() {
    const s = st.servers.find((x) => x.id === st.sel);
    const d = $('#detail');
    if (!s) { d.innerHTML = ''; return; }
    const m = modeOf(s.mode);
    const can = !mac && alive(s) && s.players < s.slots;
    const res = s.resources || [];
    const who = alive(s) ? s.who || [] : [];
    // Up to 10 names (two columns of five); the ping only when the server gives one.
    const shown = who.slice(0, 10);
    const more = Math.max(s.players || 0, who.length) - shown.length;
    // Its banner (load_server_banner): `s.banner` is the one it says it has, `s.photo` the picture once the host
    // has it. Asked for here, once for each, when the server is first looked at: the list does not carry banners.
    askBanner(s);
    d.innerHTML = `
      <div class="photo-wrap"><div class="photo" style="background-image:url('${esc(serverBannerUrl(s))}')"><div class="photo-sheen" aria-hidden="true"></div><div class="over"><div class="mode dmode"><i class="mdot ${m[1]}"></i>${esc([m[0], s.language].filter(Boolean).join(' · '))}${s.featured ? '<span class="tag featured">★ Featured</span>' : ''}${s.official ? `<span class="tag official">${esc(t('tag.official'))}</span>` : ''}${s.verified && !s.featured && !s.official ? '<span class="tag verified">✓ Verified</span>' : ''}</div><div class="title">${s.icon ? icon(s) : ''}<h2 class="${titleFit(s.name)}" title="${esc(s.name)}">${esc(s.name)}</h2></div></div></div></div>
      <div class="stripe"><i></i><i></i><i></i></div>
      <div class="body-pane">
        <div class="stats">
          <div><small>${esc(t('stat.players'))}</small><b>${(alive(s) || (reported(s) && s.slots)) ? `${s.players}<em>/${s.slots}</em>` : '–'}</b></div>
          <div><small>${esc(t('stat.ping'))}</small><b class="${pingClass(s.ping)}">${alive(s) ? `${s.ping}<em> ${esc(t('unit.ms'))}</em>` : '–'}</b></div>
          <div><small>${esc(t('stat.version'))}</small><b class="${s.otherVersion ? 'warn' : ''}" style="font-size:20px">${s.version ? esc(s.version) : '–'}</b></div>
        </div>
        <p>${esc(s.description || (mac ? t('mac.source') : t(alive(s) ? 'detail.nodesc' : 'detail.noanswer')))}</p>
        ${mac ? macPlayProblem(s) : s.otherVersion && s.version ? serverVersion(s) : ''}
        ${res.length ? `<div><h3 class="${res.length > 5 ? 'res-h' : ''}" ${res.length > 5 ? 'data-resall' : ''}>${esc(t('detail.resources'))} <em>${res.length}</em></h3>${fiveResources(res)}</div>` : ''}
        ${shown.length ? `<div><h3>${esc(t('detail.playing'))}</h3><div class="who">${shown.map((p) => `<div><b title="${esc(p.name)}">${esc(p.name)}</b>${p.ping > 0 ? ` <span>${p.ping} ${esc(t('unit.ms'))}</span>` : ''}</div>`).join('')}${more > 0 ? `<div>${esc(tn('detail.more', more))}</div>` : ''}</div></div>` : ''}
      </div>
      <div class="enter">
        ${s.locked && can ? `<label class="field pw"><input id="join-pw" type="password" placeholder="${esc(t('detail.password'))}" spellcheck="false"></label>` : ''}
        ${connectButton(s, can)}
        <div class="btn2" id="copy">${esc(t('detail.copy'))}</div>
        <div class="btn2 invite-btn" id="copy-invite" title="Copy vicem://connect invite link">Copy invite</div>
        ${inRecent() && s.recent ? `<div class="btn2 rm" id="rm-one" title="${esc(t('detail.forget'))}: ${esc(t('list.rm.recent'))}">${TRASH}</div>`
          : s.manual ? `<div class="btn2 rm" id="rm-one" title="${esc(t('common.remove'))}: ${esc(t('detail.remove.title'))}">${TRASH}</div>` : ''}
      </div>`;
  }

  // ---- settings ----
  // Functions, not lists: their labels follow the language.
  // ---- ViceM v4: Apple UI Themes + VODKA Graphics Presets ----
  const VICEM_THEMES = [
    { id: 'vision', name: 'Vision Glass', desc: '70% dark matte · 20% spatial glass · 10% icy cyan', swatches: ['#141A2A', '#38BDF8', '#5EEAD4'] },
    { id: 'vice', name: 'Vice Sunset', desc: 'Violet, Miami pink & warm coral', swatches: ['#8B5CF6', '#EC4899', '#FB7185'] },
    { id: 'miami', name: 'Miami Cyan', desc: 'Electric ocean cyan, sky & indigo', swatches: ['#06B6D4', '#38BDF8', '#818CF6'] },
    { id: 'midnight', name: 'Midnight Obsidian', desc: 'Apple Space Black & silver-indigo glass', swatches: ['#050507', '#6366F1', '#A5B4FC'] },
    { id: 'coral', name: 'Coral Gold', desc: 'Warm Vice City sunset amber & rose', swatches: ['#F97316', '#FB7185', '#F43F5E'] },
  ];
  const validTheme = (t) => VICEM_THEMES.some((x) => x.id === t) ? t : 'vision';
  function getTheme() {
    const q = new URLSearchParams(location.search).get('theme');
    if (q && VICEM_THEMES.some((x) => x.id === q)) return q;
    try { return validTheme(localStorage.getItem('vicem_theme') || 'vision'); } catch { return 'vision'; }
  }
  function applyTheme(id, persist) {
    const tId = validTheme(id);
    document.documentElement.setAttribute('data-theme', tId);
    if (persist) { try { localStorage.setItem('vicem_theme', tId); } catch {} }
    document.querySelectorAll('[data-theme-pick]').forEach((b) => b.classList.toggle('on', b.dataset.themePick === tId));
    return tId;
  }
  applyTheme(getTheme(), false);

  const VODKA_PRESETS = {
    auto: {
      label: 'VODKA Default',
      hint: "Uses VODKA's own launcher-config.json without overrides.",
      values: { vodka_resolution: '', vodka_vsync: '', vodka_allow_tearing: '', vodka_mfg_unlocker: '', vodka_upscaler: '' },
    },
    fps: {
      label: 'FPS Boost',
      hint: '1280×720 · VSync Off · Low Latency Tearing On · AMD FSR for maximum FPS.',
      values: { vodka_resolution: '1280x720', vodka_vsync: 'off', vodka_allow_tearing: 'on', vodka_mfg_unlocker: '', vodka_upscaler: 'fsr' },
    },
    balanced: {
      label: 'Balanced',
      hint: '1920×1080 · VSync Off · Low Latency Tearing On · crisp 1080p performance.',
      values: { vodka_resolution: '1920x1080', vodka_vsync: 'off', vodka_allow_tearing: 'on', vodka_mfg_unlocker: '', vodka_upscaler: '' },
    },
    ultra: {
      label: 'Ultra Vice',
      hint: '2560×1440 · VSync On · DLSS Streamline + MFG Frame-Gen Unlocker.',
      values: { vodka_resolution: '2560x1440', vodka_vsync: 'on', vodka_allow_tearing: 'off', vodka_mfg_unlocker: 'on', vodka_upscaler: 'dlss' },
    },
  };
  const VODKA_KEYS = ['graphics_preset', 'vodka_resolution', 'vodka_vsync', 'vodka_allow_tearing', 'vodka_mfg_unlocker', 'vodka_upscaler', 'vodka_fsr_path', 'vodka_xess_path', 'vodka_streamline_dir', 'vodka_show_console'];
  function applyVodkaPreset(presetId) {
    const p = VODKA_PRESETS[presetId];
    if (!p) return;
    const h = $('#s-graphics_preset');
    if (h) h.value = presetId;
    Object.entries(p.values).forEach(([k, val]) => {
      const inp = $('#s-' + k);
      if (inp) inp.value = val;
    });
    document.querySelectorAll('[data-vpreset]').forEach((b) => b.classList.toggle('on', b.dataset.vpreset === presetId));
    const note = $('#vpreset-hint');
    if (note) note.textContent = p.hint;
  }
  const OPTS = () => ({
    runtime: [['', t('opt.runtime.auto')], ['larp', t('opt.runtime.larp')], ['victory', t('opt.runtime.victory')], ['bogdy', t('opt.runtime.bogdy')], ['darner', 'Darner'], ['custom', t('opt.runtime.custom')]],
    console: [['', t('opt.console.auto')], ['x', t('opt.console.x')], ['s', t('opt.console.s')]],
    base_save: [['off', t('opt.base_save.off')], ['on', t('opt.base_save.on')]],
    auto_update: [['auto', t('opt.update.auto')], ['notify', t('opt.update.notify')], ['off', t('opt.update.off')]],
    update_channel: [['stable', t('opt.channel.stable')], ['beta', t('opt.channel.beta')]],
    news: [['on', t('opt.news.on')], ['off', t('opt.news.off')]],
    discord: [['on', t('opt.discord.on')], ['private', t('opt.discord.private')], ['off', t('opt.discord.off')]],
    language: [['', t('opt.language.auto')], ...I18N.list.map((x) => [x.code, x.name])],
  });
  // In game (the client's vimp.ini; the game's F2 menu has the same rows and picks a change up while playing).
  // [key, its options]: the label is t('game.<key>'), the hint t('game.<key>.hint') where there is one.
  const ONOFF = () => [['1', t('opt.on')], ['0', t('opt.off')]];
  const PCT = (vs) => vs.map((v) => [String(v), Math.round(v * 100) + '%']);
  const GAME = () => [
    ['debug', ONOFF()],
    ['tag_range', [50, 100, 150, 250, 500].map((v) => [String(v), t('unit.m', { n: v })])],
    ['ui_scale', PCT([0.75, 0.9, 1, 1.1, 1.25, 1.5])],
    ['voice', ONOFF()],
    ['voice_mode', [['ptt', t('opt.voice.ptt')], ['open', t('opt.voice.open')], ['listen', t('opt.voice.listen')]]],
    ['voice_volume', PCT([0, 0.25, 0.5, 0.75, 1, 1.25, 1.5, 2])],
    ['mic_gain', PCT([0.5, 0.75, 1, 1.5, 2, 3])],
    ['chat_lines', [3, 5, 7, 10, 15].map((v) => [String(v), String(v)])],
    ['chat_lines_typing', [8, 12, 16, 20, 30].map((v) => [String(v), String(v)])],
  ];
  // The game's keys, as vimp.ini names them (client/vimp.cpp keyByName); a key set by hand stays a choice (gamePick).
  const KEY = (names) => names.map((n) => [n, n === 'none' ? t('opt.none') : `key.${n}` in I18N.en ? t(`key.${n}`) : n]);
  const KEYS = () => [
    ['chat_key', KEY(['Enter', 'T', 'Y', 'U'])],
    ['players_key', KEY(['F3', 'F1', 'F12', 'P'])],
    ['voice_key', KEY(['N', 'CAPSLOCK', 'LALT', 'B', 'Z'])],
    ['menu_key', KEY(['F2', 'F1', 'F12'])],
    ['console_key', KEY(['F8', 'F1', 'F12'])],
    ['debug_key', KEY(['F11', 'F12', 'F1'])],
    ['scoreboard_key', KEY(['F4', 'F1', 'F12', 'none'])],
    ['map_key', KEY(['DOWN', 'UP', 'LEFT', 'RIGHT', 'none'])],
    ['big_map_key', KEY(['none', 'M'])],
    ['weapon_pickup_key', KEY(['E', 'F', 'G', 'Q', 'none'])],
    ['weapon_drop_key', KEY(['none', 'X', 'Z', 'Q', 'G'])],
    ['passenger_key', KEY(['G', 'F', 'E', 'none'])],
    ['point_key', KEY(['B', 'X', 'Z', 'none'])],
  ];
  // Advanced: the trace channel (docs/TRACE.md). '' is the client's default; read when the game starts.
  const ADVANCED = () => [
    ['trace', [['', t('opt.auto.dev')], ['1', t('opt.on')], ['0', t('opt.off')]]],
    ['trace_level', ['error', 'warn', 'info', 'debug'].map((v) => [v, t(`opt.level.${v}`)])],
    ['trace_snapshot_hz', [['', t('opt.auto.debug')], ...[0, 1, 2, 5, 10].map((v) => [String(v), v ? t('unit.hz', { n: v }) : t('opt.off')])]],
    ['trace_legacy_log', ONOFF()],
    ['trace_csv', [['', t('opt.auto.vista')], ['1', t('opt.on')], ['0', t('opt.off')]]],
    ['car_copies_max', [16, 32, 64, 96, 128, 256].map((v) => [String(v), String(v)])],
    ['stand_heading_deg', [3, 6, 10].map((v) => [String(v), v + '°'])],
    ['jump_turn_pause_ms', [150, 300, 500].map((v) => [String(v), v + ' ms'])],
    ['order_budget', [8, 16, 32, 64].map((v) => [String(v), String(v)])],
    ['jump_vz_air', [['0.8', '0.8 m/s'], ['1.2', '1.2 m/s'], ['1.6', '1.6 m/s']]],
    ['duck_drop_m', [['0.20', '0.20 m'], ['0.28', '0.28 m'], ['0.36', '0.36 m']]],
  ];
  const gamePick = (g, [k, opts]) => {
    const cur = g[k] ?? '', label = esc(t(`game.${k}`)), hint = `game.${k}.hint` in I18N.en ? esc(t(`game.${k}.hint`)) : '';
    const list = opts.some(([val]) => val === cur) || cur === '' ? opts : [[cur, cur], ...opts];
    return `<div class="row"><label for="g-${k}">${label}</label>
      <select id="g-${k}" data-game>${list.map(([val, l]) => `<option value="${esc(val)}" ${cur === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select><span></span>
      ${hint ? `<div class="hint">${hint}</div>` : ''}</div>`;
  };
  // The Discord account row of Settings. Drawn on its own: the rest of the page is not redrawn while it is open (the
  // player may be typing), but this row changes when the browser comes back from linking. The button says what it does
  // (data-act), so a click never does the other thing than what it shows.
  function drawDiscordLink() {
    const note = $('#s-dlink-note'), btn = $('#s-dlink');
    if (!note || !btn) return;
    const d = (st.info.settings || {}).discordLink;
    note.textContent = d == null ? t('set.discord_link.none') : d ? t('set.discord_link.as', { name: d }) : t('set.discord_link.yes');
    btn.dataset.act = d == null ? 'discord_link' : 'discord_unlink';
    btn.textContent = t(d == null ? 'set.discord_link.link' : 'set.discord_link.unlink');
  }


  // ---- ViceM v5: VODKA Health & Updates Card ----
  function renderVodkaHealthInner() {
    const h = st.vodkaHealth;
    if (!h || h.loading) {
      return `<div class="vh-pills"><span class="vh-pill loading"><i class="spin">↻</i> Checking VODKA files &amp; latest GitHub release…</span></div>`;
    }
    const pill = (ok, label, sub) => `<div class="vh-pill ${ok ? 'ok' : 'warn'}" title="${esc(sub || '')}"><i>${ok ? '✓' : '!'}</i><div><b>${esc(label)}</b><span>${esc(sub || (ok ? 'Found' : 'Missing'))}</span></div></div>`;
    const verLabel = h.latest_version ? `Latest VODKA ${h.latest_version}` : 'Latest VODKA';
    const verSub = h.error
      ? h.error
      : h.update_available
        ? `Update available (local: ${h.local_version || 'unknown'})`
        : h.latest_version
          ? (h.local_version ? `Up to date (${h.local_version})` : 'Release check ready')
          : 'Not checked';
    const verOk = !h.error && !h.update_available && !!h.latest_version;
    return `<div class="vh-pills">
      ${pill(!!h.vodka_exe, 'vodka.exe', h.exe_path || (h.vodka_exe ? 'Detected' : 'Set VODKA folder below'))}
      ${pill(!!h.mods_dir, 'mods/', h.mods_dir ? `${h.mods_count || 0} item${(h.mods_count || 0) === 1 ? '' : 's'} ready` : 'mods/ folder not found')}
      ${pill(!!h.vodka_data, 'VODKA data', h.launcher_config ? 'launcher-config.json + data/' : h.vodka_data ? 'data/ detected' : '%APPDATA%\\app.skuza.vodka missing')}
      ${pill(verOk, verLabel, verSub)}
    </div>`;
  }
  function drawVodkaHealth() {
    const el = $('#vodka-health-body');
    if (el) el.innerHTML = renderVodkaHealthInner();
    const btn = $('#vodka-recheck');
    if (btn) btn.classList.toggle('busy', !!(st.vodkaHealth && st.vodkaHealth.loading));
  }
  function checkVodkaHealth() {
    st.vodkaHealth = { loading: true };
    drawVodkaHealth();
    send({ cmd: 'vodka_health' });
  }

  // ---- ViceM v6: VODKA Mod Manager + Discord Rich Presence Card ----
  const fmtModSize = (n) => (!n ? '0 B' : n >= 1048576 ? `${(n / 1048576).toFixed(1)} MB` : n >= 1024 ? `${Math.max(1, Math.round(n / 1024))} KB` : `${n} B`);
  function renderVodkaModsInner() {
    const m = st.vodkaMods;
    if (!m || m.loading) {
      return `<div class="vm-empty"><i class="spin">↻</i> Scanning VODKA mods folder…</div>`;
    }
    if (!m.ok && m.error) {
      return `<div class="vm-empty vm-err"><b>Mods folder unavailable</b><span>${esc(m.error)}</span></div>`;
    }
    const list = m.mods || [];
    if (!list.length) {
      return `<div class="vm-empty"><b>No local mods installed</b><span>Drop .asi, .dll, ReShade or texture folders into <code>mods/</code> and click Refresh. ViceM's own multiplayer client is kept protected automatically.</span></div>`;
    }
    return `<div class="vm-list">${list.map((mod) => `
      <div class="vm-row ${mod.enabled ? 'on' : 'off'}">
        <div class="vm-ic" aria-hidden="true">${mod.kind === 'folder'
          ? '<svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M22 19a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h5l2 3h9a2 2 0 0 1 2 2z"/></svg>'
          : '<svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/><polyline points="14 2 14 8 20 8"/></svg>'}</div>
        <div class="vm-meta">
          <b>${esc(mod.name)}</b>
          <span>${mod.kind === 'folder' ? 'Folder' : 'File'} · ${esc(fmtModSize(mod.size_bytes))}</span>
        </div>
        <span class="vm-pill ${mod.enabled ? 'on' : 'off'}">${mod.enabled ? 'ON' : 'OFF'}</span>
        <button type="button" class="vm-toggle ${mod.enabled ? 'on' : ''}" role="switch" aria-checked="${mod.enabled ? 'true' : 'false'}" aria-label="Toggle ${esc(mod.name)}" data-vmod-toggle="${esc(mod.name)}"><i></i></button>
      </div>`).join('')}</div>`;
  }
  function drawVodkaMods() {
    const el = $('#vodka-mods-body');
    if (el) el.innerHTML = renderVodkaModsInner();
    const btn = $('#vodka-mods-refresh');
    if (btn) btn.classList.toggle('busy', !!(st.vodkaMods && st.vodkaMods.loading));
  }
  function checkVodkaMods() {
    st.vodkaMods = { loading: true, mods: (st.vodkaMods && st.vodkaMods.mods) || [] };
    drawVodkaMods();
    send({ cmd: 'vodka_mods_list' });
  }
  function toggleVodkaMod(name) {
    if (!name) return;
    send({ cmd: 'vodka_mods_toggle', name });
  }
  function discordRpcState() {
    const mode = ((st.info && st.info.settings && st.info.settings.discord) || 'on').trim();
    const on = mode !== 'off';
    const label = mode === 'off'
      ? 'Rich Presence paused — nothing is shared with Discord'
      : mode === 'private'
        ? 'Private Mode · Playing GTA VI · ViceM Spatial'
        : 'Browsing GTA VI Servers · ViceM Spatial Launcher';
    return { mode, on, label };
  }
  function drawDiscordRpcCard() {
    const d = discordRpcState();
    const sw = $('#s-discord-rpc-toggle');
    if (sw) { sw.classList.toggle('on', d.on); sw.setAttribute('aria-checked', d.on ? 'true' : 'false'); }
    const pill = $('#drpc-status-pill');
    if (pill) { pill.textContent = d.on ? (d.mode === 'private' ? 'Private' : 'Active') : 'Off'; pill.className = `vm-pill ${d.on ? 'on' : 'off'}`; }
    const txt = $('#drpc-preview-text');
    if (txt) txt.textContent = d.label;
    const sel = $('#s-discord');
    if (sel && sel.value !== d.mode) sel.value = d.mode;
  }
  function toggleDiscordRpc() {
    const cur = discordRpcState();
    const next = cur.on ? 'off' : 'on';
    if (!st.info) st.info = {};
    if (!st.info.settings) st.info.settings = {};
    st.info.settings.discord = next;
    drawDiscordRpcCard();
    send({ cmd: 'settings', discord: next });
    window.vimp.notice({ kind: 'ok', text: next === 'on' ? 'Discord Rich Presence enabled.' : 'Discord Rich Presence paused.' });
  }

  function drawSettings() {
    const v = st.info.settings || {};
    const text = (k, label, hint, browse) => `<div class="row"><label for="s-${k}">${label}</label>
      <label class="field"><input id="s-${k}" value="${esc(v[k])}" spellcheck="false"></label>${browse ? `<div class="btn2" data-browse="${k}">${esc(t('common.browse'))}</div>` : '<span></span>'}
      ${hint ? `<div class="hint">${hint}</div>` : ''}</div>`;
    const pick = (k, label, hint) => `<div class="row"><label for="s-${k}">${label}</label>
      <select id="s-${k}">${OPTS()[k].map(([val, l]) => `<option value="${val}" ${(v[k] || ({ base_save: 'off', auto_update: 'auto', update_channel: 'stable', news: 'on', discord: 'on' }[k] || '')) === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select><span></span>
      ${hint ? `<div class="hint">${hint}</div>` : ''}</div>`;
    // set.<key> is a row's label, set.<key>.hint the line under it.
    const lh = (k) => [esc(t(`set.${k}`)), `set.${k}.hint` in I18N.en ? esc(t(`set.${k}.hint`)) : ''];
    if (mac) {
      $('#settings').innerHTML = `<h1>${esc(t('nav.settings'))}</h1>
        <h2>${esc(t('set.h.language'))}</h2>${pick('language', ...lh('language'))}
        ${st.info.macBaseSaveAvailable ? `<div class="row">
          <label for="s-mac-base-save">${esc(t('set.base_save'))}</label>
          <select id="s-mac-base-save">
            <option value="base" ${st.info.macBaseSave ? 'selected' : ''}>${esc(t('mac.base_save'))}</option>
            <option value="copy" ${!st.info.macBaseSave ? 'selected' : ''}>${esc(t('mac.copy_save'))}</option>
          </select><span></span><div class="hint">${esc(t('mac.base_hint'))}</div></div>` : ''}
        ${st.info.macSupported ? `<div class="row">
          <label for="s-mac-display">${esc(t('mac.display'))}</label>
          <select id="s-mac-display">${['windowed', 'borderless'].map(mode =>
            `<option value="${mode}" ${st.info.macDisplay === mode ? 'selected' : ''}>${esc(t(`mac.display.${mode}`))}</option>`).join('')}</select>
          <span></span><div class="hint">${esc(t('mac.next_launch'))}</div></div>
        <div class="row">
          <label for="s-mac-fps">${esc(t('mac.fps'))}</label>
          <select id="s-mac-fps">${['20', '30', '40', '60'].map(fps =>
            `<option value="${fps}" ${st.info.macFPS === fps ? 'selected' : ''}>${fps} FPS</option>`).join('')}</select>
          <span></span><div class="hint">${esc(t('mac.next_launch'))}</div></div>
        <div class="row">
          <label for="s-mac-upscale">${esc(t('mac.upscale'))}</label>
          <select id="s-mac-upscale">
            <option value="off" ${!st.info.macMetalFX ? 'selected' : ''}>${esc(t('mac.native_render'))}</option>
            <option value="metalfx" ${st.info.macMetalFX ? 'selected' : ''}>MetalFX</option>
          </select><span></span><div class="hint">${esc(t('mac.upscale_hint'))}</div></div>
        <div class="row">
          <label>${esc(t('mac.client'))}</label><span class="note">${esc(st.info.macClientVersion || t('mac.update_none'))}</span>
          <button type="button" class="btn2 mac-action" data-mac-update ${st.info.macClientUpdating || st.session ? 'disabled' : ''}>
            ${esc(t(st.info.macClientUpdating ? 'mac.update_wait' : 'mac.update_check'))}</button>
          <div class="hint">${esc(t(st.session ? 'mac.update_close_game' : 'mac.update_hint'))}</div></div>` : ''}
        ${st.info.macCanChooseSource ? `<div class="row">
          <label for="s-mac-client-source">${esc(t('mac.client_source'))}</label>
          <select id="s-mac-client-source" ${st.session || st.info.macClientUpdating ? 'disabled' : ''}>
            <option value="managed" ${st.info.macFromBundle ? '' : 'selected'}>${esc(t('mac.client_managed'))}</option>
            <option value="bundled" ${st.info.macFromBundle ? 'selected' : ''}>${esc(t('mac.client_bundled'))}</option>
          </select><span></span><div class="hint">${esc(t('mac.client_source_hint'))}</div></div>` : ''}
        <div class="row"><label>${esc(t('mac.preview'))}</label><div class="hint">${esc(t(st.info.macBrowseOnly ? 'mac.browse_only' : st.info.macPlay ? 'mac.arcade_preview' : 'mac.windows'))}</div></div>`;
      return;
    }
    $('#settings').innerHTML = `<h1>${esc(t('nav.settings'))}</h1>
      <p class="lead">Configure your spatial launcher, VODKA graphics engine, and gameplay experience.</p>
      <div class="vg-card vh-card" id="s-vodka-health-card">
        <div class="vg-head"><div>
          <h3>VODKA Health &amp; Updates</h3>
          <p class="vg-sub">Verifies your local VODKA files, mods folder, launcher config &amp; latest GitHub release.</p>
        </div><button type="button" class="btn2 sm" id="vodka-recheck"><i class="spin">↻</i><span>Re-check</span></button></div>
        <div id="vodka-health-body">${renderVodkaHealthInner()}</div>
      </div>
      <div class="vg-card vm-card" id="s-vodka-mods-card">
        <div class="vg-head"><div>
          <h3>VODKA Mod Manager</h3>
          <p class="vg-sub">Toggle local VODKA mods (engine sounds, ReShade, texture packs) ON or OFF without copying files manually.</p>
        </div><div class="vm-actions">
          <button type="button" class="btn2 sm" id="vodka-mods-open">Open mods folder</button>
          <button type="button" class="btn2 sm" id="vodka-mods-refresh"><i class="spin">↻</i><span>Refresh</span></button>
        </div></div>
        <div id="vodka-mods-body">${renderVodkaModsInner()}</div>
      </div>
      <div class="vg-card drpc-card" id="s-discord-rpc-card">
        <div class="vg-head"><div>
          <h3>Discord Rich Presence</h3>
          <p class="vg-sub">Display ViceM, your current server, player count &amp; a direct Join button on your Discord profile.</p>
        </div><div class="drpc-ctrl">
          <span class="vm-pill ${discordRpcState().on ? 'on' : 'off'}" id="drpc-status-pill">${discordRpcState().on ? (discordRpcState().mode === 'private' ? 'Private' : 'Active') : 'Off'}</span>
          <button type="button" class="vm-toggle ${discordRpcState().on ? 'on' : ''}" id="s-discord-rpc-toggle" role="switch" aria-checked="${discordRpcState().on ? 'true' : 'false'}" aria-label="Toggle Discord Rich Presence"><i></i></button>
        </div></div>
        <div class="drpc-preview">
          <span class="drpc-dot ${discordRpcState().on ? 'on' : ''}"></span>
          <span id="drpc-preview-text">${esc(discordRpcState().label)}</span>
        </div>
      </div>
      <div class="vg-card" id="s-graphics-card">
        <div class="vg-head"><div>
          <h3>Graphics (VODKA)</h3>
          <p class="vg-sub">Control VODKA resolution, VSync, low-latency tearing, upscalers &amp; MFG Frame-Gen without opening VODKA separately.</p>
        </div></div>
        <input type="hidden" id="s-graphics_preset" value="${esc(v.graphics_preset || 'auto')}">
        <div class="vg-preset-bar" role="group" aria-label="VODKA Graphics Presets">
          ${['auto', 'fps', 'balanced', 'ultra'].map((pid) => `<button type="button" class="vg-pill ${(v.graphics_preset || 'auto') === pid ? 'on' : ''}" data-vpreset="${pid}">${esc(VODKA_PRESETS[pid].label)}</button>`).join('')}
        </div>
        <div class="vg-preset-hint" id="vpreset-hint">${esc((VODKA_PRESETS[v.graphics_preset || 'auto'] || { hint: 'Custom VODKA graphics settings active.' }).hint)}</div>
        <div class="vg-grid">
          <div class="vg-field"><label for="s-vodka_resolution">Resolution <span>LARP_RESOLUTION</span></label>
            <select id="s-vodka_resolution" data-vg>${[['', 'Auto (VODKA Default)'], ['1280x720', '1280 × 720 (720p)'], ['1600x900', '1600 × 900 (900p)'], ['1920x1080', '1920 × 1080 (1080p)'], ['2560x1440', '2560 × 1440 (1440p)'], ['3840x2160', '3840 × 2160 (4K)']].map(([val, l]) => `<option value="${val}" ${(v.vodka_resolution || '') === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select></div>
          <div class="vg-field"><label for="s-vodka_vsync">VSync <span>LARP_VSYNC</span></label>
            <select id="s-vodka_vsync" data-vg>${[['', 'Auto (VODKA Default)'], ['off', 'Off (Unlocked)'], ['on', 'On (Synced)']].map(([val, l]) => `<option value="${val}" ${(v.vodka_vsync || '') === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select></div>
          <div class="vg-field"><label for="s-vodka_allow_tearing">Allow Tearing / Low Latency <span>LARP_NO_TEARING</span></label>
            <select id="s-vodka_allow_tearing" data-vg>${[['', 'Auto (VODKA Default)'], ['on', 'On — Low Latency'], ['off', 'Off — No Tearing']].map(([val, l]) => `<option value="${val}" ${(v.vodka_allow_tearing || '') === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select></div>
          <div class="vg-field"><label for="s-vodka_mfg_unlocker">MFG Frame-Gen Unlocker <span>LARP_MFG_UNLOCKER</span></label>
            <select id="s-vodka_mfg_unlocker" data-vg>${[['', 'Auto (VODKA Default)'], ['on', 'On (Force Enable)'], ['off', 'Off (Disable)']].map(([val, l]) => `<option value="${val}" ${(v.vodka_mfg_unlocker || '') === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select></div>
          <div class="vg-field"><label for="s-vodka_upscaler">Upscaler <span>LARP_UPSCALER</span></label>
            <select id="s-vodka_upscaler" data-vg>${[['', 'Auto (VODKA Default)'], ['fsr', 'AMD FSR'], ['xess', 'Intel XeSS'], ['dlss', 'DLSS Streamline']].map(([val, l]) => `<option value="${val}" ${(v.vodka_upscaler || '') === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select></div>
          <div class="vg-field"><label for="s-vodka_show_console">Show VODKA Console <span>Console Window</span></label>
            <select id="s-vodka_show_console">${[['off', 'Off (Hidden — log to file)'], ['on', 'On (Open live console window)']].map(([val, l]) => `<option value="${val}" ${(v.vodka_show_console || 'off') === val ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select></div>
        </div>
        <details class="vg-paths"><summary>Custom Upscaler Paths (optional)</summary><div class="vg-paths-grid">
          <div class="vg-field"><label for="s-vodka_fsr_path">FSR Path <span>LARP_FSR_PATH</span></label><label class="field"><input id="s-vodka_fsr_path" value="${esc(v.vodka_fsr_path || '')}" placeholder="Auto-detected beside vodka.exe" spellcheck="false"></label></div>
          <div class="vg-field"><label for="s-vodka_xess_path">XeSS Path <span>LARP_XESS_PATH</span></label><label class="field"><input id="s-vodka_xess_path" value="${esc(v.vodka_xess_path || '')}" placeholder="Auto-detected beside vodka.exe" spellcheck="false"></label></div>
          <div class="vg-field"><label for="s-vodka_streamline_dir">DLSS Streamline Dir <span>LARP_STREAMLINE_DIR</span></label><label class="field"><input id="s-vodka_streamline_dir" value="${esc(v.vodka_streamline_dir || '')}" placeholder="Auto-detected beside vodka.exe" spellcheck="false"></label></div>
        </div></details>
      </div>
      <div class="vg-card" id="s-theme-card">
        <div class="vg-head"><div>
          <h3>Appearance &amp; Spatial Themes</h3>
          <p class="vg-sub">70% dark matte surfaces, 20% frosted glass, 10% luminous accents — applied immediately.</p>
        </div></div>
        <div class="theme-grid">
          ${VICEM_THEMES.map((th) => `<button type="button" class="theme-tile ${getTheme() === th.id ? 'on' : ''}" data-theme-pick="${th.id}">
            <span class="theme-swatches">${th.swatches.map((c) => `<i style="background:${c}"></i>`).join('')}</span>
            <span class="theme-meta"><b>${esc(th.name)}</b><small>${esc(th.desc)}</small></span>
          </button>`).join('')}
        </div>
      </div>
      <div class="row"><label>${esc(t('set.setup'))}</label><span class="note">${esc(t('set.setup.hint'))}</span><div class="btn2" id="s-setup">${esc(t('set.setup.run'))}</div></div>
      <div class="row"><label>${esc(t('set.diag'))}</label><span class="note">${esc(t('set.diag.hint'))}</span><div class="btn2" id="s-diag">${esc(t('set.diag.run'))}</div>
        <div class="hint">${esc(t('set.diag.more'))} <a href="#" class="lnk" id="s-logs">${esc(t('set.diag.folder'))}</a></div></div>
      <h2>${esc(t('set.h.language'))}</h2>${pick('language', ...lh('language'))}
      <h2>${esc(t('set.h.profile'))}</h2>${text('name', ...lh('name'))}
      ${pick('discord', ...lh('discord'))}
      <div class="row"><label>${esc(t('set.discord_link'))}</label><span class="note" id="s-dlink-note"></span><div class="btn2" id="s-dlink"></div>
        <div class="hint">${esc(t('set.discord_link.hint'))}</div></div>
      <h2>${esc(t('set.h.game'))}</h2>${text('larp', ...lh('larp'), true)}
      ${pick('runtime', ...lh('runtime'))}
      ${pick('console', ...lh('console'))}
      ${text('game', ...lh('game'), true)}
      ${pick('base_save', ...lh('base_save'))}
      <h2>${esc(t('set.h.updates'))}</h2>${pick('auto_update', ...lh('auto_update'))}
      ${pick('update_channel', ...lh('update_channel'))}
      ${pick('news', ...lh('news'))}
      <div class="row"><label>${esc(t('set.version'))}</label><span class="note" id="upd-note">${esc(updNote())}</span><div class="btn2" id="upd-check2">${esc(t('set.version.check'))}</div>
        <div class="hint" id="upd-health" ${updateHealthNote() ? '' : 'hidden'}>${esc(updateHealthNote())}</div></div>
      <div id="ver-row">${versionRow()}</div>
      <h2>${esc(t('set.h.ingame'))}</h2>${v.ingame ? `<div class="hint">${esc(t('set.h.ingame.hint'))}</div>` + GAME().map((r) => gamePick(v.ingame, r)).join('') + audioRows(v.ingame)
        + `<h2>${esc(t('set.h.keys'))}</h2><div class="hint">${esc(t('set.h.keys.hint'))}</div>` + KEYS().map((r) => gamePick(v.ingame, r)).join('')
        + `<h2>${esc(t('set.h.advanced'))}</h2><div class="hint">${esc(t('set.h.advanced.hint'))}</div>` + ADVANCED().map((r) => gamePick(v.ingame, r)).join('') :`<div class="hint">${esc(t('set.h.ingame.none'))}</div>`}
      <div class="save"><div class="connect" id="s-save"><span>${esc(t('common.save'))}</span></div></div>`;
    drawDiscordLink();
  }
  // ---- microphone and speakers ----
  // Device ids are Windows' (the game's vimp.ini keeps the same ones); '' follows Windows' default.
  const devPick = (g, k, label, list, hint) => {
    const cur = g[k] ?? '';
    const def = (list || []).find((d) => d.default);
    const opts = [['', def ? t('audio.default.named', { name: def.name }) : t('audio.default')], ...(list || []).map((d) => [d.id, d.name])];
    if (cur && !opts.some(([id]) => id === cur)) opts.push([cur, t(list ? 'audio.gone' : 'audio.saved')]);
    return `<div class="row"><label for="g-${k}">${label}</label>
      <select id="g-${k}" data-game data-dev>${opts.map(([id, l]) => `<option value="${esc(id)}" ${cur === id ? 'selected' : ''}>${esc(l)}</option>`).join('')}</select><span></span>
      ${hint ? `<div class="hint">${hint}</div>` : ''}</div>`;
  };
  const audioRows = (g) => {
    const a = st.audio || {};
    return `<h2>${esc(t('audio.h'))}</h2>
      ${devPick(g, 'voice_input_device', esc(t('audio.mic')), a.inputs, esc(t('audio.mic.hint')))}
      ${devPick(g, 'voice_output_device', esc(t('audio.out')), a.outputs, esc(t('audio.out.hint')))}
      <div class="row"><label>${esc(t('audio.mictest'))}</label>
        <div class="meter" id="a-meter">${'<i></i>'.repeat(30)}</div>
        <div class="btn2 ${st.micOn ? 'on' : ''}" id="a-mic" aria-disabled="${g.voice_mode === 'listen' ? 'true' : 'false'}">${esc(t(st.micOn ? 'audio.stop' : 'audio.test'))}</div>
        <div class="hint"><label class="check"><input type="checkbox" id="a-monitor" ${st.monitor ? 'checked' : ''}> ${esc(t('audio.monitor'))}</label> · ${esc(t('audio.mictest.hint'))}</div></div>
      <div class="row"><label>${esc(t('audio.outtest'))}</label><span class="note">${esc(t('audio.outtest.hint'))}</span><div class="btn2" id="a-play">${esc(t('audio.play'))}</div></div>`;
  };
  const micTest = (on) => {
    if (on && $('#g-voice_mode')?.value === 'listen') return;
    st.micOn = on;
    const v = (id) => ($(id) || {}).value || '';
    send(on ? { cmd: 'mic_test', on: true, input: v('#g-voice_input_device'), output: v('#g-voice_output_device'), monitor: !!st.monitor, gain: v('#g-mic_gain') || '1' } : { cmd: 'mic_test', on: false });
    const b = $('#a-mic'); if (b) { b.textContent = t(on ? 'audio.stop' : 'audio.test'); b.classList.toggle('on', on); }
    if (!on) drawLevel(0);
  };
  const drawLevel = (x) => {
    const bars = document.querySelectorAll('#a-meter i');
    const lit = Math.round(Math.max(0, x) * bars.length);
    bars.forEach((b, i) => { b.className = i < lit ? (i / bars.length < 0.65 ? 'ok' : i / bars.length < 0.85 ? 'warn' : 'bad') : ''; });
  };

  const saveSettings = () => {
    const m = { cmd: 'settings' };
    ['language', 'name', 'larp', 'runtime', 'console', 'game', 'base_save', 'auto_update', 'update_channel', 'news', 'discord', ...VODKA_KEYS].forEach((k) => { const el = $('#s-' + k); if (el) m[k] = el.value; });
    document.querySelectorAll('[data-game]').forEach((el) => { m[el.id.slice(2)] = el.value; });
    send(m);
  };


  // ---- host server ----
  // The form lives in st.hf while the screen is open: the state that comes every few seconds only
  // updates the status column, not what is being typed.
  const fmtUp = (s) => (s < 60 ? `${s}s` : s < 3600 ? `${Math.floor(s / 60)}m ${s % 60}s` : `${Math.floor(s / 3600)}h ${Math.floor((s % 3600) / 60)}m`);
  function openHost() {
    const h = st.info.host || {};
    const sp = String(h.spawn || h.defaultSpawn || '').split(',').map((x) => x.trim());
    st.hf = { ...h, advOpen: !!st.advOpen, spawnParts: [0, 1, 2, 3].map((i) => sp[i] ?? (i === 3 ? '0' : '')), ensure: [...(h.ensure || [])], convars: (h.convars || []).map((c) => [...c]), errors: {} };
    drawHost();
  }
  function drawHost() {
    const f = st.hf;
    const err = (k) => (f.errors[k] ? `<div class="hint err">${esc(f.errors[k])}</div>` : '');
    const bad = (k) => (f.errors[k] ? 'bad' : '');
    const running = st.info.hosting && st.info.hosting.running;
    const hint = (k) => `<div class="hint">${esc(t(k))}</div>`;
    $('#host-form').innerHTML = `<h1>${esc(t('nav.host'))}</h1>
      <p class="lead">${t('host.lead')}</p>
      <h2>${esc(t('host.h.server'))}</h2>
      <div class="row"><label for="h-name">${esc(t('host.name'))}</label><label class="field ${bad('name')}"><input id="h-name" value="${esc(f.name)}" maxlength="64" spellcheck="false"></label><span></span>
        ${err('name') || hint('host.name.hint')}</div>
      <div class="row"><label for="h-password">${esc(t('host.password'))}</label><label class="field ${bad('password')}"><input id="h-password" type="password" value="${esc(f.password)}" maxlength="64" placeholder="${esc(t('host.password.none'))}" spellcheck="false"></label><div class="btn2" id="h-showpw">${esc(t('host.password.show'))}</div>
        ${err('password') || hint('host.password.hint')}</div>
      <h2>${esc(t('host.h.network'))}</h2>
      <div class="row"><label for="h-port">${esc(t('host.port'))}</label><label class="field ${bad('port')}" style="width:140px"><input id="h-port" type="number" min="1" max="65535" value="${esc(f.port)}"></label><span></span>
        ${err('port') || hint('host.port.hint')}</div>
      <div class="row"><label>${esc(t('host.who'))}</label><div class="seg" id="h-lan"><span data-lan="0" class="${f.lan ? '' : 'on'}">${esc(t('host.who.pc'))}</span><span data-lan="1" class="${f.lan ? 'on' : ''}">${esc(t('host.who.net'))}</span></div><span></span>
        ${hint(f.lan ? 'host.who.net.hint' : 'host.who.pc.hint')}</div>
      <h2>${esc(t('host.h.players'))}</h2>
      <div class="row"><label for="h-max">${esc(t('host.max'))}</label><label class="field ${bad('max')}" style="width:140px"><input id="h-max" type="number" min="1" max="255" value="${esc(f.max)}"></label><span></span>
        ${err('max') || hint('host.max.hint')}</div>
      <div class="row"><label>${esc(t('host.spawn'))}</label><div class="xyz">${['X', 'Y', 'Z', t('host.spawn.heading')].map((l, i) => `<label class="field ${bad('spawn')}"><em>${esc(l)}</em><input id="h-sp${i}" value="${esc(f.spawnParts[i])}" spellcheck="false"></label>`).join('')}</div><div class="btn2" id="h-spreset">${esc(t('host.spawn.default'))}</div>
        ${err('spawn') || hint('host.spawn.hint')}</div>
      <h2>${esc(t('host.h.resources'))}</h2>
      <div class="row"><label for="h-res">${esc(t('host.folder'))}</label><label class="field ${bad('resources')}"><input id="h-res" value="${esc(f.resources)}" placeholder="${f.resdir ? th('host.folder.default', { path: f.resdir }) : ''}" spellcheck="false"></label><div class="btn2" data-browse="res">${esc(t('common.browse'))}</div>
        ${err('resources') || hint('host.folder.hint')}</div>
      <div class="row" style="margin-bottom:0"><label>${esc(t('host.start.order'))}</label><span></span><span></span></div>
      <div class="ensure" id="h-ensure"></div>
      <div class="avail" id="h-avail"></div>
      ${err('ensure')}
      <h2>${esc(t('host.h.convars'))}</h2>
      <div class="convars" id="h-convars"></div>
      ${err('convars')}
      ${drawAdvanced(f, err, bad)}
      <div class="host-actions">
        <div class="btn2" id="h-back">${esc(t('common.back'))}</div><div class="btn2" id="h-save">${esc(t('common.save'))}</div>
        <span class="path" title="${esc(f.path || '')}">${esc(f.path || '')}</span>
        <div class="connect" id="h-start"><span>${esc(t(running ? 'host.restart' : 'host.start'))}</span></div>
      </div>`;
    drawEnsure(); drawConvars(); drawHostStatus();
  }
  // Advanced: the tick rate and the range (vimp_tick_hz, vimp_range), folded unless open or changed.
  function drawAdvanced(f, err, bad) {
    const a = f.advanced || { tickHz: [10, 20, 30], range: [50, 300, 1000] };
    const changed = Number(f.tickHz) !== a.tickHz[1] || Number(f.range) !== a.range[1];
    const open = f.advOpen || !!(f.errors.tickHz || f.errors.range);
    return `<h2 class="adv-head ${open ? 'open' : ''}" id="h-adv"><i class="chev">▸</i>${esc(t('host.adv'))}<small>${open ? '' : changed ? `${esc(f.tickHz)} Hz · ${esc(t('unit.m', { n: f.range }))}` : esc(t('host.adv.defaults'))}</small></h2>
      <div class="adv-body" ${open ? '' : 'hidden'}>
      <div class="row"><label for="h-hz">${esc(t('host.tick'))}</label><label class="field ${bad('tickHz')}" style="width:140px"><input id="h-hz" type="number" min="${a.tickHz[0]}" max="${a.tickHz[2]}" value="${esc(f.tickHz)}"><span class="unit">HZ</span></label><span></span>
        ${err('tickHz') || `<div class="hint">${esc(t('host.tick.hint', { min: a.tickHz[0], max: a.tickHz[2], def: a.tickHz[1] }))}</div>`}</div>
      <div class="row"><label for="h-range">${esc(t('host.range'))}</label><label class="field ${bad('range')}" style="width:140px"><input id="h-range" type="number" min="${a.range[0]}" max="${a.range[2]}" step="10" value="${esc(f.range)}"><span class="unit">M</span></label><div class="btn2" id="h-advreset">${esc(t('host.adv.defaults'))}</div>
        ${err('range') || `<div class="hint">${esc(t('host.range.hint', { min: a.range[0], max: a.range[2], def: a.range[1] }))}</div>`}</div>
      </div>`;
  }
  function drawEnsure() {
    const f = st.hf;
    const avail = f.available || [];
    $('#h-ensure').innerHTML = f.ensure.length
      ? f.ensure.map((r, i) => `<div class="res" data-i="${i}"><span><b>${esc(r)}</b>${avail.includes(r) ? '' : `<span class="missing">${esc(t('host.res.missing'))}</span>`}</span>
          <i data-mv="-1" title="${esc(t('host.res.up'))}">▲</i><i data-mv="1" title="${esc(t('host.res.down'))}">▼</i><i class="x" data-rm title="${esc(t('host.res.rm'))}">✕</i></div>`).join('')
      : `<div class="none">${esc(t('host.res.none'))}</div>`;
    const rest = avail.filter((r) => !f.ensure.includes(r));
    $('#h-avail').innerHTML = `<small>${esc(t(avail.length ? 'host.res.avail' : 'host.res.empty'))}</small>${rest.map((r) => `<span data-add="${esc(r)}">${esc(r)}</span>`).join('')}
      <label class="field"><input id="h-addres" placeholder="${esc(t('host.res.add'))}" spellcheck="false"></label>`;
  }
  function syncConvars() {
    document.querySelectorAll('#h-convars .cv').forEach((row, i) => { st.hf.convars[i] = [row.querySelector('.k').value, row.querySelector('.v').value]; });
  }
  function drawConvars() {
    $('#h-convars').innerHTML = st.hf.convars.map(([k, v]) => `<div class="cv"><label class="field"><input class="k" value="${esc(k)}" placeholder="${esc(t('host.cv.key'))}" spellcheck="false"></label>
      <label class="field"><input class="v" value="${esc(v)}" placeholder="${esc(t('host.cv.value'))}" spellcheck="false"></label><i data-cvrm title="${esc(t('common.remove'))}">✕</i></div>`).join('')
      + `<div class="btn2" id="h-addcv">${esc(t('host.cv.add'))}</div><div class="hint" style="margin-top:8px;color:var(--mist-2);font-size:12px">${esc(t('host.cv.hint'))}</div>`;
  }
  function drawHostStatus() {
    if (st.view !== 'host') return;
    const h = st.info.hosting;
    const run = h && h.running;
    const srv = run && st.servers.find((s) => s.local && String(s.addr).endsWith(`:${h.port}`));
    const state = run ? ['on', t('host.st.running')] : h && h.exit ? ['bad', t('host.st.stopped')] : ['', t('host.st.stopped')];
    $('#host-status').innerHTML = `
      <div class="head"><small>${esc(t('host.st.yours'))}</small><div class="state ${state[0]}"><i></i>${esc(state[1])}</div>
        <span class="who">${run ? `<b>${esc(h.name)}</b> · ${esc(h.addr)}` : h && h.exit ? `${esc(h.name)} ${esc(h.exit)}.` : esc(t('host.st.off'))}</span></div>
      <div class="stripe"><i></i><i></i><i></i></div>
      ${run ? `<div class="stats" style="margin-top:18px"><div><small>${esc(t('stat.players'))}</small><b>${srv && srv.ping != null ? `${srv.players}<em>/${srv.slots}</em>` : '–'}</b></div>
        <div><small>${esc(t('host.port'))}</small><b>${esc(h.port)}</b></div><div><small>${esc(t('host.st.uptime'))}</small><b>${fmtUp(h.uptime || 0)}</b></div></div>` : ''}
      <div class="body">
        ${run ? '' : `<p>${esc(t('host.st.how'))}</p>`}
        ${h && h.log && h.log.length ? `<h3>${esc(t('host.st.log'))}</h3><div class="log">${h.log.map((l) => `<span>${esc(l)}</span>`).join('')}</div>` : ''}
      </div>
      <div class="enter">${run ? `<div class="btn2" id="h-play">${esc(t('host.st.play'))}</div><div class="btn2 stop" id="h-stop">${esc(t('host.st.stop'))}</div>` : ''}</div>`;
    const lg = document.querySelector('#host-status .log'); if (lg) lg.scrollTop = lg.scrollHeight;
  }
  // Reads the form into st.hf, checks it here (the host checks again), and marks what is wrong.
  function readHost() {
    const f = st.hf;
    syncConvars();
    f.name = $('#h-name').value; f.password = $('#h-password').value; f.port = $('#h-port').value; f.max = $('#h-max').value;
    if ($('#h-hz')) { f.tickHz = $('#h-hz').value; f.range = $('#h-range').value; }
    f.resources = $('#h-res').value; f.spawnParts = [0, 1, 2, 3].map((i) => $(`#h-sp${i}`).value.trim());
    const e = {};
    if (!f.name.trim()) e.name = t('host.err.name');
    const port = Number(f.port);
    if (!Number.isInteger(port) || port < 1 || port > 65535) e.port = t('host.err.port');
    const max = Number(f.max);
    if (!Number.isInteger(max) || max < 1 || max > 255) e.max = t('host.err.max');
    if (f.spawnParts.slice(0, 3).some((v) => v === '' || !Number.isFinite(Number(v))) || (f.spawnParts[3] !== '' && !Number.isFinite(Number(f.spawnParts[3])))) e.spawn = t('host.err.spawn');
    const a = f.advanced || { tickHz: [10, 20, 30], range: [50, 300, 1000] };
    const hz = Number(f.tickHz), range = Number(f.range);
    if (!Number.isInteger(hz) || hz < a.tickHz[0] || hz > a.tickHz[2]) e.tickHz = t('host.err.tick', { min: a.tickHz[0], max: a.tickHz[2] });
    if (!Number.isInteger(range) || range < a.range[0] || range > a.range[2]) e.range = t('host.err.range', { min: a.range[0], max: a.range[2] });
    const word = /^[A-Za-z0-9_.:-]+$/;
    const cv = f.convars.filter(([k, v]) => k.trim() || v.trim());
    const badk = cv.find(([k]) => !word.test(k.trim()));
    if (badk) e.convars = t('host.err.convar', { name: badk[0] });
    f.errors = e;
    return Object.keys(e).length === 0;
  }
  function saveHost(start) {
    if (!readHost()) { drawHost(); return; }
    const f = st.hf;
    const sp = f.spawnParts[3] === '' ? f.spawnParts.slice(0, 3) : f.spawnParts;
    send({ cmd: 'host_save', name: f.name.trim(), port: String(Number(f.port)), lan: !!f.lan, max: String(Number(f.max)), password: f.password,
      spawn: sp.join(','), resources: f.resources.trim(), ensure: f.ensure.join('\n'),
      convars: f.convars.filter(([k, v]) => k.trim() || v.trim()).map(([k, v]) => `${k.trim()}=${v}`).join('\n'),
      tickHz: String(Number(f.tickHz)), range: String(Number(f.range)), start: !!start });
    drawHost();
  }
  function showView(view) {
    if (mac && !['all', 'settings'].includes(view)) {
      window.vimp.notice({ kind: 'info', text: t('mac.windows') });
      return;
    }
    st.view = view;
    st.confirm = null;
    document.querySelectorAll('#nav a').forEach((a) => a.classList.toggle('on', a.dataset.view === view));
    const set = view === 'settings', host = view === 'host', res = view === 'resources', news = view === 'news';
    const m = document.querySelector('main');
    m.classList.toggle('only-settings', set); m.classList.toggle('only-host', host); m.classList.toggle('only-res', res || news);
    $('#settings').hidden = !set; $('#hostpage').hidden = !host; $('#resources').hidden = !res; $('#news').hidden = !news;
    if (!set && st.micOn) micTest(false);
    if (st.hubOpen) closeHub();
    if (st.resList) closeServerResources();
    drawNewsBadge(); drawNewsBar();
    // The News tab: what was not read yet shows as new while it is open, and counts as read from now on.
    if (news) { st.newsFresh = new Set(unread().map((i) => i.id)); markRead([...st.newsFresh]); drawNews(); send({ cmd: 'news', force: false }); return; }
    if (res) { drawResources(); send({ cmd: 'hub', force: false }); return; }
    if (set && !mac) { send({ cmd: 'audio_devices' }); askVersions(); if (!st.vodkaHealth) checkVodkaHealth(); if (!st.vodkaMods) checkVodkaMods(); st.verPick = null; if (st.verConfirm && st.verConfirm.from === 'settings') st.verConfirm = null; }
    if (set) drawSettings(); else if (host) openHost();
    else { $('#title').textContent = t('nav.servers'); drawList(); }
  }

  // ---- news (vimp.app/news.json, cli/src/news.rs) ----
  // The items read: their ids, in the window's storage (the newest 200).
  let newsSeen = [];
  try { newsSeen = JSON.parse(localStorage.getItem('vimp.news.seen') || '[]'); } catch (_) { /* no storage */ }
  if (!Array.isArray(newsSeen)) newsSeen = [];
  const saveSeen = () => {
    newsSeen = newsSeen.slice(-200);
    try { localStorage.setItem('vimp.news.seen', JSON.stringify(newsSeen)); } catch (_) { /* no storage */ }
  };
  const today = () => { const d = new Date(); return `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`; };
  // The items still current: one whose `until` has passed is not shown.
  const newsItems = () => { const n = st.news; if (!n || n.off) return []; const d = today(); return (n.items || []).filter((i) => !i.until || i.until >= d); };
  const unread = () => newsItems().filter((i) => !newsSeen.includes(i.id));
  // A text in the window's language: its own, else the same language from another country (pt for pt-BR), else
  // English, else the first there is.
  const inLang = (m) => {
    if (!m) return '';
    const c = I18N.code.toLowerCase(), base = c.split('-')[0], k = Object.keys(m);
    const own = k.find((x) => x.toLowerCase() === c) ?? k.find((x) => x.toLowerCase().split('-')[0] === base);
    return m[own] ?? m.en ?? m[k[0]] ?? '';
  };
  const newsDate = (d) => { try { return new Date(`${d}T12:00:00`).toLocaleDateString(I18N.code, { day: 'numeric', month: 'long', year: 'numeric' }); } catch (_) { return d; } };
  const markRead = (ids) => {
    let changed = false;
    ids.forEach((id) => { if (!newsSeen.includes(id)) { newsSeen.push(id); changed = true; } });
    if (changed) saveSeen();
    drawNewsBadge(); drawNewsBar();
  };
  // The tab, with how many are not read yet (hidden when news = off).
  function drawNewsBadge() {
    const a = document.querySelector('#nav a[data-view="news"]'), b = $('#news-badge');
    if (!a || !b) return;
    a.hidden = !!(st.news && st.news.off);
    const n = unread().length;
    b.hidden = !n || st.view === 'news';
    b.textContent = n > 9 ? '9+' : String(n);
  }
  // A pinned item not read yet, above the server list, until it is read or closed.
  function drawNewsBar() {
    const bar = $('#newsbar'); if (!bar) return;
    const i = unread().find((x) => x.pinned);
    bar.hidden = !i;
    if (!i) { bar.innerHTML = ''; return; }
    bar.className = `newsbar k-${i.kind}`;
    bar.innerHTML = `<span class="tag nk-${esc(i.kind)}">${esc(t(`news.kind.${i.kind}`))}</span><b>${esc(inLang(i.title))}</b>
      <span class="sub">${esc(inLang(i.text).split('\n')[0])}</span>
      <a id="newsbar-open">${esc(t('news.bar.open'))}</a><i id="newsbar-close" data-newsid="${esc(i.id)}" title="${esc(t('news.bar.close'))}">✕</i>`;
  }
  function drawNews() {
    const n = st.news, items = newsItems();
    const err = n && n.error ? `<div class="hub-err">${th('news.err', { error: n.error })}${items.length ? ` ${esc(t('news.err.last'))}` : ''}</div>` : '';
    const card = (i) => {
      const fresh = st.newsFresh.has(i.id), text = inLang(i.text);
      return `<article class="news-card k-${esc(i.kind)}${fresh ? ' fresh' : ''}">
        <div class="news-head"><span class="tag nk-${esc(i.kind)}">${esc(t(`news.kind.${i.kind}`))}</span>${fresh ? `<span class="tag nk-new">${esc(t('news.new'))}</span>` : ''}<time>${esc(newsDate(i.date))}</time></div>
        <h3>${esc(inLang(i.title))}</h3>
        ${text ? `<p>${esc(text).replace(/\n/g, '<br>')}</p>` : ''}
        ${i.link ? `<a class="news-more" data-newsopen="${esc(i.id)}">${esc(t('news.more'))} ↗</a>` : ''}
      </article>`;
    };
    const body = !n || !n.tried ? (n && n.error ? '' : `<div class="empty"><b>${esc(t('news.loading'))}</b></div>`)
      : items.length ? items.map(card).join('') : `<div class="empty"><b>${esc(t('news.none'))}</b>${esc(t('news.none.sub'))}</div>`;
    $('#news').innerHTML = `<h1>${esc(t('nav.news'))}</h1>
      <p class="lead">${esc(t('news.lead'))}</p>
      <div class="hub-bar"><div class="btn2 sm" id="news-refresh"><i class="spin">↻</i><span>${esc(t('common.refresh'))}</span></div></div>
      <div class="news-list">${err}${body}</div>`;
  }

  // ---- resources (resources.vimp.app) ----
  // The label is t('hub.kind.<id>').
  const HUB_KINDS = ['all', 'vicem', 'official', 'server', 'personal', 'installed'];
  const VICEM_PACK_KEY = 'vicem_pack_enabled';
  const VICEM_STARTER_PACK = [
    { name: 'vicem-loading', title: 'ViceM Loading Screen', version: '1.0.0', size: 184320, downloads: 1240, summary: 'Custom GTA 6 Vice City animated NUI loading screen with ambient synth music, live progress bar and server rules.', tags: ['vicem', 'nui', 'loading', 'rp'], dependencies: [], personal: false, official: false, vicemPack: true, iconText: 'VL' },
    { name: 'vicem-admin', title: 'ViceM Web Admin Panel', version: '1.0.0', size: 245760, downloads: 980, summary: 'Live browser and mobile admin dashboard for your server: online players, kick/ban, announcements and live console.', tags: ['vicem', 'admin', 'web', 'panel'], dependencies: [], personal: false, official: false, vicemPack: true, iconText: 'VA' },
    { name: 'vicem-core', title: 'ViceM Core RP & Economy', version: '1.0.0', size: 156672, downloads: 1520, summary: 'Cash & bank accounts, clean Apple frosted-glass HUD, /savepos coordinate saver and built-in database persistence.', tags: ['vicem', 'rp', 'economy', 'hud', 'savepos'], dependencies: [], personal: false, official: false, vicemPack: true, iconText: 'VC' },
    { name: 'vicem-garage', title: 'ViceM Apple Garage (NUI)', version: '1.0.0', size: 132096, downloads: 1110, summary: 'Apple frosted-glass NUI vehicle garage to store, retrieve and manage your GTA 6 cars with one click.', tags: ['vicem', 'garage', 'nui', 'vehicles'], dependencies: ['vicem-core'], personal: false, official: false, vicemPack: true, iconText: 'VG' },
    { name: 'vicem-jobs', title: 'ViceM Starter Jobs Pack', version: '1.0.0', size: 168960, downloads: 1340, summary: '3 ready-to-play RP jobs out of the box: Courier Delivery, Vice Taxi and Midnight Street Racing with live payouts.', tags: ['vicem', 'jobs', 'rp', 'courier', 'taxi', 'racing'], dependencies: ['vicem-core'], personal: false, official: false, vicemPack: true, iconText: 'VJ' },
    { name: 'vicem-phone', title: 'ViceM iPhone RP (NUI)', version: '1.0.0', size: 215040, downloads: 1410, summary: 'In-game iPhone-style NUI phone with Banking, Messages, GPS waypoints to garages/jobs and live server announcements.', tags: ['vicem', 'phone', 'nui', 'iphone', 'rp'], dependencies: ['vicem-core'], personal: false, official: false, vicemPack: true, iconText: 'VP' },
    { name: 'vicem-dealership', title: 'ViceM Dealership (NUI)', version: '1.0.0', size: 174080, downloads: 890, summary: 'Spatial frosted-glass vehicle dealership with categories, test-drive preview and instant purchase straight into vicem-garage.', tags: ['vicem', 'dealership', 'nui', 'vehicles', 'rp'], dependencies: ['vicem-core', 'vicem-garage'], personal: false, official: false, vicemPack: true, iconText: 'VD' },
    { name: 'vicem-inventory', title: 'ViceM Inventory & Shops', version: '1.0.0', size: 192512, downloads: 940, summary: 'Clean ViceM Spatial inventory grid, item usage, quick-slots and 24/7 corner shops wired directly into vicem-core cash.', tags: ['vicem', 'inventory', 'shops', 'nui', 'rp'], dependencies: ['vicem-core'], personal: false, official: false, vicemPack: true, iconText: 'VI' },
  ];
  function getVicemPackMap() {
    const defaults = Object.fromEntries(VICEM_STARTER_PACK.map((r) => [r.name, true]));
    try {
      const raw = localStorage.getItem(VICEM_PACK_KEY);
      if (raw) return { ...defaults, ...JSON.parse(raw) };
    } catch {}
    return defaults;
  }
  function toggleVicemPackItem(name) {
    const map = getVicemPackMap();
    map[name] = map[name] === false ? true : false;
    try { localStorage.setItem(VICEM_PACK_KEY, JSON.stringify(map)); } catch {}
    drawHubGrid();
    window.vimp.notice({ kind: 'ok', text: `${name} ${map[name] ? 'enabled in' : 'paused from'} ViceM Server Pack` });
  }
  const kb = (n) => (n >= 1048576 ? `${(n / 1048576).toFixed(1)} MB` : `${Math.max(1, Math.round(n / 1024))} KB`);
  function drawResources() {
    const k = st.hubKind || 'all';
    $('#resources').innerHTML = `<h1>${esc(t('nav.resources'))}</h1>
      <p class="lead">${t('hub.lead')}</p>
      <div class="hub-bar">
        <label class="field"><input id="hub-q" placeholder="${esc(t('hub.search'))}" spellcheck="false" value="${esc(st.hubQ || '')}"></label>
        <div class="filters">${HUB_KINDS.map((id) => `<span data-hubkind="${id}" class="${k === id ? 'on' : ''}">${esc(t(`hub.kind.${id}`))}</span>`).join('')}</div>
        <div class="btn2 sm" id="hub-refresh"><i class="spin">↻</i><span>${esc(t('common.refresh'))}</span></div>
        <div class="btn2 sm" id="hub-site" title="${esc(t('hub.publish.title'))}">${esc(t('hub.publish'))}</div>
      </div>
      <div class="hub-grid" id="hub-grid"></div>
      <div class="hub-where" id="hub-where"></div>`;
    $('#hub-q').addEventListener('input', (e) => { st.hubQ = e.target.value; drawHubGrid(); });
    drawHubGrid();
  }
  function hubButton(r) {
    const job = st.hubJob && st.hubJob.name === r.name;
    if (job) return `<div class="btn2 busy"><i class="spin">↻</i>&nbsp;${esc(st.hubJob.text || t('hub.working'))}</div>`;
    const busy = st.hub && st.hub.busy ? ' busy' : '';
    if (r.own) return `<div class="btn2 busy" title="${th('hub.own.title', { name: r.name })}">${esc(t('hub.own'))}</div>`;
    if (r.minVimp && cmpVer(r.minVimp, (st.hub || {}).current) > 0) return `<div class="btn2 busy">${th('hub.needs', { version: r.minVimp })}</div>`;
    if (r.installed && cmpVer(r.installed, r.version) === 0) return `<div class="btn2 ok-btn busy">✓ ${esc(t('hub.installed'))}</div><div class="btn2 sm ghost${busy}" data-hubrm="${esc(r.name)}" title="${esc(t('hub.remove.title'))}">${esc(t('common.remove'))}</div>`;
    if (r.installed) return `<div class="btn2 install${busy}" data-hubin="${esc(r.name)}">${th('hub.update', { version: r.version })}</div><div class="btn2 sm ghost${busy}" data-hubrm="${esc(r.name)}">${esc(t('common.remove'))}</div>`;
    return `<div class="btn2 install${busy}" data-hubin="${esc(r.name)}">${esc(t('hub.install'))}</div>`;
  }
  // A picture on the hub: `path` is one the host checked (hub::picture_path), `base` the hub it came from.
  const hubPic = (path) => (path && st.hub && st.hub.base ? st.hub.base + path : '');
  // The resource's initials, under its cover (and in its place when it has none or it does not load).
  const initials = (r) => (r.title || r.name).replace(/^VI:?MP\s+/i, '').split(/[\s_-]+/).filter(Boolean).slice(0, 2).map((w) => w[0]).join('').toUpperCase();
  const hubCover = (r) => `<div class="hub-cover ${r.official ? 'official' : r.personal ? 'personal' : 'server'}"><span>${esc(initials(r))}</span>${r.cover
    ? `<img src="${esc(hubPic(r.cover))}" alt="" loading="lazy" onerror="this.remove()">` : ''}</div>`;

  // A resource's window: its pictures, what it is, its README (in the launcher's language when it has one) and
  // the same Install button as its card. st.hubOpen is its name; st.hubInfo[name] what the hub said of it.
  function openHub(name) {
    st.hubOpen = name; st.hubShot = 0;
    st.hubInfo = st.hubInfo || {};
    if (!st.hubInfo[name] || st.hubInfo[name].error) { st.hubInfo[name] = { loading: true }; send({ cmd: 'hub_info', name }); }
    $('#hubbox').hidden = false;
    drawHubBox();
  }
  function closeHub() { st.hubOpen = null; $('#hubbox').hidden = true; $('#hubbox').innerHTML = ''; }
  function drawHubBox() {
    const box = $('#hubbox');
    const r = st.hubOpen && st.hub && st.hub.resources.find((x) => x.name === st.hubOpen);
    if (!r) { if (st.hubOpen) closeHub(); return; }
    const info = (st.hubInfo || {})[r.name] || {};
    const pics = [r.cover || info.cover, ...(info.screenshots || [])].filter(Boolean).map(hubPic);
    const at = Math.min(st.hubShot || 0, Math.max(0, pics.length - 1));
    const readme = info.loading ? `<div class="hub-readme muted">${esc(t('hub.info.loading'))}</div>`
      : info.error ? `<div class="hub-readme muted">${th('hub.info.err', { error: info.error })}</div>`
      : info.readme ? `<div class="hub-readme">${mdLite(pickLanguage(info.readme))}</div>` : '';
    box.innerHTML = `<div class="modal-card hub-modal" role="dialog" aria-label="${esc(r.title)}">
      <div class="hub-x" data-hubclose title="${esc(t('common.close'))}">✕</div>
      ${pics.length ? `<div class="hub-gallery"><div class="hub-shot"><img src="${esc(pics[at])}" alt="${esc(r.title)}"></div>
        ${pics.length > 1 ? `<div class="hub-thumbs">${pics.map((p, i) => `<div class="${i === at ? 'on' : ''}" data-hubshot="${i}"><img src="${esc(p)}" alt="" loading="lazy"></div>`).join('')}</div>` : ''}</div>`
        : hubCover(r)}
      <div class="hub-tags"><span class="tag ${r.personal ? 'personal' : 'server'}">${esc(t(r.personal ? 'tag.personal' : 'tag.server'))}</span>${r.official ? `<span class="tag official">${esc(t('tag.official'))}</span>` : ''}${r.ensured ? `<span class="tag" title="${esc(t('tag.ensured.title'))}">${esc(t('tag.ensured'))}</span>` : ''}</div>
      <h3>${esc(r.title)}</h3>
      <p>${esc(r.summary)}</p>
      <div class="hub-meta"><span>v${esc(r.version)}</span><span>${kb(r.size)}</span><span>${esc(tn('hub.downloads', r.downloads))}</span>${r.dependencies.length ? `<span title="${esc(t('hub.deps.title'))}">${th('hub.deps', { list: r.dependencies.join(', ') })}</span>` : ''}</div>
      <div class="hub-act">${hubButton(r)}<a class="hub-page" data-hubpage="${esc(r.name)}" title="${esc(t('hub.page.title'))}">${esc(t('hub.page'))} ↗</a></div>
      ${readme}
    </div>`;
  }
  // A README written in several languages ("## English", "## Español"...): the launcher's own, else English, else all.
  const LANG_HEADINGS = { en: 'english', es: 'español', 'pt-BR': 'português', fr: 'français', de: 'deutsch' };
  function pickLanguage(md) {
    const parts = md.split(/\n(?=## )/);
    const head = (p) => (p.match(/^## (.+)/) || [])[1]?.trim().toLowerCase() || '';
    const known = Object.values(LANG_HEADINGS);
    if (parts.filter((p) => known.includes(head(p))).length < 2) return md;
    const want = LANG_HEADINGS[document.documentElement.lang] || 'english';
    const pick = parts.find((p) => head(p) === want) || parts.find((p) => head(p) === 'english');
    // The title and what comes after the languages (License...) stay; the line of language links goes.
    const rest = parts.filter((p) => !known.includes(head(p)) && /^## /.test(p));
    return [pick.replace(/^## .+\n/, ''), ...rest].join('\n');
  }
  // Markdown, the little a README needs: headings, lists, code, quotes, tables, **bold**, *italics*, `code`, links
  // (their text: the launcher opens no address from a README). Everything is escaped first; pictures are left out.
  function mdLite(md) {
    const inline = (x) => esc(x)
      .replace(/!\[[^\]]*\]\([^)]*\)/g, '')
      .replace(/`([^`]+)`/g, '<code>$1</code>')
      .replace(/\*\*([^*]+)\*\*/g, '<b>$1</b>')
      .replace(/(^|[^*\w])\*([^*\s][^*]*)\*/g, '$1<i>$2</i>')
      .replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, '<u title="$2">$1</u>');
    const out = []; let list = null, para = [], code = null, table = null;
    const flush = () => {
      if (para.length) { out.push(`<p>${inline(para.join(' '))}</p>`); para = []; }
      if (list) { out.push(`<${list.tag}>${list.items.map((i) => `<li>${inline(i)}</li>`).join('')}</${list.tag}>`); list = null; }
      if (table) { out.push(`<table>${table.map((row, i) => `<tr>${row.map((c) => `<${i ? 'td' : 'th'}>${inline(c)}</${i ? 'td' : 'th'}>`).join('')}</tr>`).join('')}</table>`); table = null; }
    };
    for (const line of md.replace(/\r/g, '').split('\n')) {
      if (code !== null) { if (/^```/.test(line)) { out.push(`<pre>${esc(code.join('\n'))}</pre>`); code = null; } else code.push(line); continue; }
      if (/^```/.test(line)) { flush(); code = []; continue; }
      let m;
      if ((m = line.match(/^(#{1,6})\s+(.*)/))) { flush(); out.push(`<h${Math.min(6, m[1].length + 3)}>${inline(m[2])}</h${Math.min(6, m[1].length + 3)}>`); continue; }
      if ((m = line.match(/^\s*([-*]|\d+\.)\s+(.*)/))) {
        const tag = /\d/.test(m[1]) ? 'ol' : 'ul';
        if (para.length || (list && list.tag !== tag) || table) flush();
        list = list || { tag, items: [] }; list.items.push(m[2]); continue;
      }
      if (/^\s*\|.*\|\s*$/.test(line)) {
        if (para.length || list) flush();
        const cells = line.trim().replace(/^\||\|$/g, '').split('|').map((c) => c.trim());
        if (cells.every((c) => /^:?-{2,}:?$/.test(c))) continue;
        (table = table || []).push(cells); continue;
      }
      if ((m = line.match(/^>\s?(.*)/))) { flush(); out.push(`<blockquote>${inline(m[1])}</blockquote>`); continue; }
      if (!line.trim()) { flush(); continue; }
      if (list && /^\s{2,}\S/.test(line)) { list.items[list.items.length - 1] += ` ${line.trim()}`; continue; }
      if (list || table) flush();
      para.push(line.trim());
    }
    if (code !== null) out.push(`<pre>${esc(code.join('\n'))}</pre>`);
    flush();
    return out.join('');
  }

  // Every resource a server has, in a window of its own: the side panel shows five.
  function openServerResources(list, name) {
    st.resList = { list, name, q: '' };
    $('#resbox').hidden = false;
    drawServerResources();
    setTimeout(() => { const i = $('#res-q'); if (i) i.focus(); }, 0);
  }
  function drawServerResources(keepInput) {
    const box = $('#resbox'); const d = st.resList; if (!d) return;
    const q = d.q.trim().toLowerCase();
    const shown = d.list.filter((r) => !q || r.toLowerCase().includes(q));
    const body = shown.length ? shown.map((r) => `<span>${esc(r)}</span>`).join('') : `<em>${esc(t('empty.nomatch'))}</em>`;
    if (keepInput && $('#res-list')) { $('#res-list').innerHTML = body; $('#res-count').textContent = d.q ? `${shown.length} / ${d.list.length}` : String(d.list.length); return; }
    box.innerHTML = `<div class="modal-card res-modal" role="dialog">
      <div class="hub-x" data-resclose title="${esc(t('common.close'))}">✕</div>
      <h3>${esc(t('detail.resources'))} <em id="res-count">${d.list.length}</em></h3>
      <p>${esc(d.name)}</p>
      ${d.list.length > 12 ? `<label class="field"><input id="res-q" placeholder="${esc(t('res.search'))}" spellcheck="false"></label>` : ''}
      <div class="resources res-all" id="res-list">${body}</div>
    </div>`;
    const i = $('#res-q'); if (i) i.addEventListener('input', (e) => { d.q = e.target.value; drawServerResources(true); });
  }
  function closeServerResources() { st.resList = null; $('#resbox').hidden = true; $('#resbox').innerHTML = ''; }
  // The first five of a server's resources, and "+N" that opens them all.
  const fiveResources = (res) => `<div class="resources">${res.slice(0, 5).map((r) => `<span>${esc(r)}</span>`).join('')}${res.length > 5
    ? `<span class="more" data-resall title="${esc(t('res.all'))}">+${res.length - 5}</span>` : ''}</div>`;

  function drawHubGrid() {
    const grid = $('#hub-grid'); if (!grid) return;
    const d = st.hub || { tried: true, resources: [], resdir: 'server/resources', personal: 'personal' };
    const where = $('#hub-where');
    const packMap = getVicemPackMap();
    const packItems = VICEM_STARTER_PACK.map((r) => ({
      ...r,
      installed: packMap[r.name] !== false ? r.version : null,
      ensured: packMap[r.name] !== false,
    }));
    const remote = (d.resources || []).filter((r) => !VICEM_STARTER_PACK.some((p) => p.name === r.name));
    const allRes = [...packItems, ...remote];
    const k = st.hubKind || 'all', q = (st.hubQ || '').trim().toLowerCase();
    const keep = {
      all: () => true,
      vicem: (r) => !!r.vicemPack,
      official: (r) => r.official,
      server: (r) => !r.personal,
      personal: (r) => r.personal,
      installed: (r) => !!r.installed,
    }[k] || (() => true);
    const rows = allRes.filter(keep).filter((r) => !q || [r.name, r.title, r.summary, ...(r.tags || [])].join(' ').toLowerCase().includes(q));
    const err = d.error ? `<div class="hub-err">${th('hub.err', { error: d.error })}${remote.length ? ` ${esc(t('hub.err.last'))}` : ''}</div>` : '';
    grid.innerHTML = err + (rows.length ? rows.map((r) => r.vicemPack
      ? `<div class="hub-card vicem-pack-card">
        <div class="hub-cover vicem-cover"><span>${esc(r.iconText || initials(r))}</span></div>
        <div class="hub-body">
        <div class="hub-tags"><span class="tag vicem-pack">✦ ViceM Pack</span><span class="tag server">Server</span>${r.ensured ? '<span class="tag ensured-on">✓ Included</span>' : '<span class="tag">Paused</span>'}</div>
        <h3>${esc(r.title)}</h3>
        <p>${esc(r.summary)}</p>
        <div class="hub-meta"><span>v${esc(r.version)}</span><span>${kb(r.size)}</span><span><code>${esc(r.name)}</code></span>${r.dependencies.length ? `<span>Needs ${esc(r.dependencies.join(', '))}</span>` : ''}</div>
        <div class="hub-act"><button type="button" class="btn2 sm ${r.ensured ? 'ok-btn' : 'install'}" data-vpack-toggle="${esc(r.name)}">${r.ensured ? '✓ Included in server pack' : 'Enable in pack'}</button></div>
        </div>
      </div>`
      : `<div class="hub-card" data-hubopen="${esc(r.name)}" title="${esc(t('hub.more'))}">
        ${hubCover(r)}
        <div class="hub-body">
        <div class="hub-tags"><span class="tag ${r.personal ? 'personal' : 'server'}">${esc(t(r.personal ? 'tag.personal' : 'tag.server'))}</span>${r.official ? `<span class="tag official">${esc(t('tag.official'))}</span>` : ''}${r.ensured ? `<span class="tag" title="${esc(t('tag.ensured.title'))}">${esc(t('tag.ensured'))}</span>` : ''}</div>
        <h3>${esc(r.title)}</h3>
        <p>${esc(r.summary)}</p>
        <div class="hub-meta"><span>v${esc(r.version)}</span><span>${kb(r.size)}</span><span>${esc(tn('hub.downloads', r.downloads))}</span>${r.dependencies.length ? `<span title="${esc(t('hub.deps.title'))}">${th('hub.deps', { list: r.dependencies.join(', ') })}</span>` : ''}</div>
        <div class="hub-act">${hubButton(r)}<a class="hub-page" data-hubpage="${esc(r.name)}" title="${esc(t('hub.page.title'))}">${esc(t('hub.page'))} ↗</a></div>
        </div>
      </div>`).join('') : `<div class="empty"><b>${esc(t(allRes.length ? 'empty.nomatch' : 'hub.none'))}</b>${allRes.length ? esc(t('hub.nomatch.sub')) : ''}</div>`);
    where.innerHTML = d.resdir ? th('hub.where', { server: d.resdir, personal: d.personal }) : '';
  }

  // ---- profiles ----
  function drawProfiles() {
    const cur = st.info.profile;
    $('#profiles').innerHTML = (st.info.profiles || [cur]).map((p) => `<div class="who-row ${p === cur ? 'on' : ''}" data-profile="${esc(p)}">
      <div class="av">${esc(p.charAt(0).toUpperCase())}</div><b>${esc(p)}</b>${p === cur ? '' : '<span class="x" data-remove>✕</span>'}</div>`).join('')
      + `<label class="field"><input id="new-profile" placeholder="${esc(t('profile.new'))}" spellcheck="false" maxlength="24"></label>`;
  }

  // ---- quick setup (first run) ----
  // What Connect needs, one step at a time, each ticked off when the host finds it: the game folder (the host
  // tells which build, or "port", it is by itself: no question about it), the game and a name. It opens by itself
  // on the first run and from Settings. The labels are t('su.step<n>'); Settings > Build still picks one by hand.
  const SETUP_STEPS = [2, 3, 4, 5];
  // Whether step i is done: what the host's last check says.
  const suOk = (i) => {
    const c = st.setup.check || {};
    if (i === 3) return [0, 1, 2].every(suOk);
    return !!(c[['layer', 'game', 'name'][i]] || {}).ok;
  };
  const suReach = (i) => i <= st.setup.step || [...Array(i).keys()].every(suOk);
  const suCanNext = () => !st.setup.pending && suOk(st.setup.step);
  function openSetup(manual) {
    const v = st.info.settings || {};
    if (st.micOn) micTest(false);
    st.setupSeen = true;
    st.setup = { step: 0, manual: !!manual, larp: v.larp || '', game: v.game || '', name: v.name || st.info.profile || '',
      check: null, seq: 0, pending: false, found: null };
    send({ cmd: 'setup_scan' });
    setupCheck();
    drawSetup();
  }
  const closeSetup = () => { clearTimeout(st.setupT); st.setup = null; drawSetup(); };
  // The host checks everything the setup has; an answer to an older question (typed over since) is dropped.
  const setupCheck = () => {
    const s = st.setup; if (!s) return;
    clearTimeout(st.setupT);
    s.seq += 1; s.pending = true;
    send({ cmd: 'setup_check', seq: s.seq, larp: s.larp, game: s.game, runtime: '', name: s.name });
  };
  const setupCheckSoon = () => { st.setup.pending = true; drawSetupLive(); clearTimeout(st.setupT); st.setupT = setTimeout(setupCheck, 250); };

  function suRail() {
    const s = st.setup, c = s.check || {};
    const L = c.layer || {}, G = c.game || {}, N = c.name || {};
    const sub = [
      L.ok ? t('su.found.build', { build: L.build || L.label }) : '',
      G.ok ? (G.auto ? t('su.found.auto') : String(G.path).split('\\').pop()) : '', N.ok ? N.value : '', '',
    ];
    return SETUP_STEPS.map((n, i) => {
      const label = esc(t(`su.step${n}`));
      const ok = suOk(i), cur = i === s.step;
      return `<div class="su-step ${ok ? 'ok' : ''} ${cur ? 'cur' : ''} ${!cur && suReach(i) ? 'go' : ''}" data-su-step="${i}">
        <span class="n">${ok ? '✓' : i + 1}</span><div><b>${label}</b>${sub[i] ? `<em title="${esc(sub[i])}">${esc(sub[i])}</em>` : ''}</div></div>`;
    }).join('');
  }
  // The line under a field: ✓ found, ✕ what is wrong, or checking.
  function suStatus(key, empty) {
    const s = st.setup, c = (s.check || {})[key];
    if (empty) return `<div class="su-status"><i class="ic">·</i><div>${empty}</div></div>`;
    if (s.pending || !c) return `<div class="su-status wait"><i class="ic">…</i><div>${esc(t('su.checking'))}</div></div>`;
    const more = key === 'layer' && c.ok ? `<small>${th('su.mods', { path: c.mods })}</small>` : '';
    const kind = c.ok ? (c.warn ? 'warn' : 'ok') : 'bad';
    return `<div class="su-status ${kind}"><i class="ic">${{ ok: '✓', warn: '!', bad: '✕' }[kind]}</i><div>${esc(c.text)}${more}</div></div>`;
  }
  const suLive = () => {
    const s = st.setup;
    if (s.step === 0) return suStatus('layer', s.larp.trim() ? '' : esc(t('su.folder.empty')));
    return s.step === 1 ? suStatus('game') : s.step === 2 ? suStatus('name') : '';
  };
  const suField = (k, ph, browse, more = '') => `<div class="su-field"><label class="field"><input id="su-${k}" value="${esc(st.setup[k])}" placeholder="${esc(ph)}" spellcheck="false" ${more}></label>${browse ? `<div class="btn2" data-su-browse="${k}">${esc(t('common.browse'))}</div>` : ''}</div>`;
  // The builds the host found on this PC, each with its name ("VODKA · vodka-win64") and a button to use it.
  const suFound = () => {
    const f = st.setup.found;
    if (f == null) return `<h3>${esc(t('su.scan'))}</h3>`;
    return f.length ? `<h3>${esc(t('su.scan.found'))}</h3>${f.map((x, i) => `<div class="su-hit"><div><b>${esc(x.label)}</b><small>${esc(x.root)}</small></div><div class="btn2" data-su-use="${i}">${esc(t('su.scan.use'))}</div></div>`).join('')}` : '';
  };
  function suBody() {
    const s = st.setup, c = s.check || {};
    const head = (q, lead) => `<div class="su-kicker">${esc(t('su.kicker', { n: s.step + 1, of: SETUP_STEPS.length }))}</div><h2 class="su-q">${q}</h2><p class="su-lead">${lead}</p>`;
    if (s.step === 0) {
      // The builds found on this PC first (one click), then the folder by hand.
      return `${head(esc(t('su.q2.any')), t('su.folder.unsure'))}
        <div class="su-found" id="su-found">${suFound()}</div>
        ${suField('larp', 'C:\\Games\\larp', true)}<div id="su-live">${suLive()}</div>`;
    }
    if (s.step === 1) return `${head(esc(t('su.q3')), t('su.q3.lead'))}
      ${suField('game', (c.game || {}).auto ? t('su.game.auto') : 'D:\\GTA VI\\game_scarlett_master.exe', true)}<div id="su-live">${suLive()}</div>`;
    if (s.step === 2) return `${head(esc(t('su.q4')), esc(t('su.q4.lead')))}
      ${suField('name', t('su.name'), false, 'maxlength="24"')}<div id="su-live">${suLive()}</div>`;
    const L = c.layer || {}, G = c.game || {}, C = c.client || {}, N = c.name || {};
    const line = (ok, label, val, small, go) => `<div class="line"><i class="ic ${ok ? 'ok' : 'bad'}">${ok ? '✓' : '✕'}</i><b>${esc(label)}</b>
      <span>${esc(val)}${small ? `<small>${esc(small)}</small>` : ''}</span>${go == null ? '<i></i>' : `<a data-su-step="${go}">${esc(t('su.change'))}</a>`}</div>`;
    const all = suOk(3) && C.ok;
    return `${head(esc(t(all ? 'su.q5' : 'su.q5.not')), esc(t(all ? 'su.q5.lead' : 'su.q5.not.lead')))}
      <div class="su-summary">
        ${line(L.ok, t('su.step1'), L.ok ? L.build || L.label : t('su.sum.notpicked'), L.ok ? t('su.sum.infolder') : '', 0)}
        ${line(L.ok, t('su.step2'), L.ok ? L.root : L.text || t('su.sum.notpicked'), '', 0)}
        ${line(G.ok, t('su.step3'), G.ok ? G.path : G.text || t('su.sum.notfound'), G.ok && G.auto ? t('su.found.auto') : '', 1)}
        ${line(C.ok, t('su.sum.client'), C.text || t('su.sum.client.first'), '', null)}
        ${line(N.ok, t('su.step4'), N.ok ? N.value : N.text || t('su.sum.notset'), '', 2)}
      </div>
      <p class="su-note">${esc(t('su.sum.later'))}</p>`;
  }
  const suActions = () => `<a class="skip" id="su-skip" title="${esc(t(st.setup.manual ? 'su.close.title' : 'su.skip.title'))}">${esc(t(st.setup.manual ? 'su.close' : 'su.skip'))}</a>
    ${st.setup.step ? `<div class="btn2" id="su-back">${esc(t('common.back'))}</div>` : ''}
    <div class="connect ${suCanNext() ? '' : 'no'}" id="su-next"><span>${esc(t(st.setup.step === SETUP_STEPS.length - 1 ? 'common.save' : 'su.next'))}</span><small>${esc(t('key.enter'))}</small></div>`;
  const FR_LOGO_SVG = `<svg class="fr-logo" viewBox="0 0 256 256" width="64" height="64" aria-hidden="true">
    <defs>
      <linearGradient id="vm-fr-bg" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="#130D26"/><stop offset="52%" stop-color="#1A1033"/><stop offset="100%" stop-color="#29103D"/></linearGradient>
      <radialGradient id="vm-fr-sun" cx="56%" cy="92%" r="74%"><stop offset="0%" stop-color="#FB7185" stop-opacity="0.92"/><stop offset="36%" stop-color="#EC4899" stop-opacity="0.62"/><stop offset="72%" stop-color="#8B5CF6" stop-opacity="0.34"/><stop offset="100%" stop-color="#8B5CF6" stop-opacity="0"/></radialGradient>
      <radialGradient id="vm-fr-cy" cx="14%" cy="10%" r="54%"><stop offset="0%" stop-color="#22D3EE" stop-opacity="0.36"/><stop offset="100%" stop-color="#6366F1" stop-opacity="0"/></radialGradient>
      <linearGradient id="vm-fr-rim" x1="0" y1="0" x2="1" y2="1"><stop offset="0%" stop-color="#FFFFFF" stop-opacity="0.42"/><stop offset="50%" stop-color="#C4B5FD" stop-opacity="0.20"/><stop offset="100%" stop-color="#FB7185" stop-opacity="0.52"/></linearGradient>
      <linearGradient id="vm-fr-m" x1="0" y1="0" x2="0.4" y2="1"><stop offset="0%" stop-color="#FFF5FB"/><stop offset="52%" stop-color="#F9A8D4"/><stop offset="100%" stop-color="#FB7185"/></linearGradient>
      <linearGradient id="vm-fr-bar" x1="0" y1="0" x2="1" y2="0"><stop offset="0%" stop-color="#22D3EE"/><stop offset="40%" stop-color="#A855F7"/><stop offset="74%" stop-color="#EC4899"/><stop offset="100%" stop-color="#FB7185"/></linearGradient>
      <clipPath id="vm-fr-clip"><rect x="8" y="8" width="240" height="240" rx="56"/></clipPath>
    </defs>
    <g clip-path="url(#vm-fr-clip)">
      <rect x="8" y="8" width="240" height="240" rx="56" fill="url(#vm-fr-bg)"/>
      <rect x="8" y="8" width="240" height="240" rx="56" fill="url(#vm-fr-sun)"/>
      <rect x="8" y="8" width="240" height="240" rx="56" fill="url(#vm-fr-cy)"/>
    </g>
    <rect x="10" y="10" width="236" height="236" rx="54" fill="none" stroke="url(#vm-fr-rim)" stroke-width="4"/>
    <path d="M 43 74 L 68 74 L 88 139 L 108 74 L 133 74 L 99 175 L 77 175 Z" fill="#FFFFFF"/>
    <path d="M 134 175 L 134 74 L 158 74 L 174 123 L 190 74 L 214 74 L 214 175 L 192 175 L 192 113 L 180 150 L 168 150 L 156 113 L 156 175 Z" fill="url(#vm-fr-m)"/>
    <rect x="74" y="196" width="108" height="7" rx="3.5" fill="url(#vm-fr-bar)"/>
  </svg>`;

  function frStatusHtml() {
    const s = st.setup;
    if (!s) return '';
    const L = (s.check || {}).layer;
    if (s.scanning) return '<div class="fr-status"><i class="fr-dot"></i><span>Scanning for VODKA / GTA VI installations…</span></div>';
    if (!s.larp.trim()) return '<div class="fr-status"><i class="fr-dot"></i><span>Select the folder containing <b>vodka.exe</b>, or click Auto-detect.</span></div>';
    if (s.pending && !L) return '<div class="fr-status"><i class="fr-dot"></i><span>Checking folder…</span></div>';
    if (L && L.ok) {
      const label = L.build || L.label || 'VODKA';
      return `<div class="fr-status ok"><i class="fr-dot"></i><span>✓ ${esc(label)} detected and ready</span></div>`;
    }
    if (L && !L.ok) {
      return `<div class="fr-status bad"><i class="fr-dot"></i><span>${esc(L.text || 'Could not find vodka.exe in this folder')}</span></div>`;
    }
    if (s.found && s.found.length) {
      const f0 = s.found[0];
      return `<div class="fr-status ok"><i class="fr-dot"></i><span>✓ ${esc(f0.label || 'VODKA')} detected</span></div>`;
    }
    return '<div class="fr-status"><i class="fr-dot"></i><span>Folder selected — ready to continue.</span></div>';
  }

  function drawSetup() {
    const el = $('#first-run-modal'), legacy = $('#setup'), s = st.setup;
    if (legacy) { legacy.hidden = true; legacy.innerHTML = ''; }
    document.body.classList.toggle('in-setup', !!s);
    if (!s) {
      if (el) { el.hidden = true; el.classList.remove('closing'); el.innerHTML = ''; }
      return;
    }
    el.hidden = false;
    el.classList.remove('closing');
    el.innerHTML = `<div class="fr-card" role="dialog" aria-modal="true" aria-labelledby="fr-title">
      <div class="fr-hero">
        ${FR_LOGO_SVG}
        <h2 class="fr-title" id="fr-title">Welcome to ViceM</h2>
        <p class="fr-sub">Set your player name and point ViceM to your VODKA folder to join GTA VI multiplayer servers.</p>
      </div>
      <div class="fr-steps">
        <div class="fr-section">
          <div class="fr-step-head">
            <span class="fr-badge">1</span>
            <span class="fr-step-title">Player Name</span>
            <span class="fr-step-hint">Shown in-game</span>
          </div>
          <div class="fr-input-wrap">
            <input class="fr-input" id="fr-name" value="${esc(s.name)}" placeholder="Enter your nickname" maxlength="32" spellcheck="false" autocomplete="off">
          </div>
        </div>
        <div class="fr-section">
          <div class="fr-step-head">
            <span class="fr-badge">2</span>
            <span class="fr-step-title">VODKA / GTA VI Folder</span>
            <span class="fr-step-hint">Contains vodka.exe</span>
          </div>
          <div class="fr-input-wrap">
            <input class="fr-input mono" id="fr-vodka" value="${esc(s.larp)}" placeholder="C:\\Games\\VODKA" spellcheck="false" autocomplete="off">
          </div>
          <div class="fr-folder-actions">
            <button type="button" class="fr-btn-secondary" id="fr-browse">Browse VODKA folder</button>
            <button type="button" class="fr-btn-secondary fr-btn-ghost" id="fr-detect">Auto-detect</button>
          </div>
          <div id="fr-status">${frStatusHtml()}</div>
        </div>
      </div>
      <div class="fr-footer">
        <a class="fr-skip" id="fr-skip">${s.manual ? 'Close' : 'Skip for now'}</a>
        <button type="button" class="fr-primary" id="fr-save">Get Started <span>→</span></button>
      </div>
    </div>`;
    const inp = $('#fr-name');
    if (inp && !new URLSearchParams(location.search).get('setup')) {
      inp.focus();
      inp.setSelectionRange(inp.value.length, inp.value.length);
    }
  }

  function drawSetupLive() {
    const s = st.setup; if (!s) return;
    const statusEl = $('#fr-status');
    if (statusEl) statusEl.innerHTML = frStatusHtml();
    const vodkaEl = $('#fr-vodka');
    if (vodkaEl && document.activeElement !== vodkaEl && vodkaEl.value !== s.larp) {
      vodkaEl.value = s.larp;
    }
  }

  function dismissSetupAnimated(after) {
    const el = $('#first-run-modal');
    if (el && !el.hidden) {
      el.classList.add('closing');
      setTimeout(() => { closeSetup(); if (after) after(); }, 200);
    } else {
      closeSetup();
      if (after) after();
    }
  }

  function suNext() {
    return suSave();
  }

  function suSave() {
    const s = st.setup;
    if (!s) return;
    const nameVal = (($('#fr-name') || {}).value ?? s.name ?? '').trim() || 'Player';
    const larpVal = (($('#fr-vodka') || {}).value ?? s.larp ?? '').trim();
    const c = s.check || {};
    const resolvedLarp = (c.layer && c.layer.ok && c.layer.root) ? c.layer.root : larpVal;
    const resolvedName = (c.name && c.name.ok && c.name.value) ? c.name.value : nameVal;
    send({ cmd: 'settings', larp: resolvedLarp, game: (s.game || '').trim(), runtime: '', name: resolvedName, setup: 'done' });
    dismissSetupAnimated(() => showView('all'));
  }

  function setupClick(tg) {
    const s = st.setup;
    if (!s) return;
    if (tg.closest('#fr-browse')) return send({ cmd: 'browse', what: 'larp', runtime: '' });
    if (tg.closest('#fr-detect')) {
      s.scanning = true;
      drawSetupLive();
      send({ cmd: 'setup_scan' });
      return;
    }
    if (tg.closest('#fr-save')) return suSave();
    if (tg.closest('#fr-skip')) {
      if (!s.manual) send({ cmd: 'setup_done' });
      return dismissSetupAnimated();
    }
  }

  function drawFooter() {
    const i = st.info;
    $('#profile').textContent = i.profile || t('profile.player');
    $('#av').textContent = (i.profile || '?').trim().charAt(0).toUpperCase();
    // One line: the game, the client in a word (the long lines in its tooltip), the version, the links and the
    // fan notice. What does not fit ends in "…" and shows whole on hover.
    if (mac) {
      $('#footer').innerHTML = `<span class="game">${esc(t('mac.preview'))} · ViceM v${esc(i.macVersion || '…')}</span>
        <span class="links"><a data-open="releases">GitHub Releases</a></span>
        <span class="end">${esc(t('foot.fan'))}</span>`;
      return;
    }
    $('#footer').innerHTML = `
      ${sessionFooter()}<span class="game" title="${esc(i.game ? `${t('foot.game.title')}: ${i.game}` : t('foot.nogame.title'))}"><i class="p" style="${i.game ? '' : 'background:var(--danger)'}"></i>${i.game ? th('foot.game.short', { game: i.game }) : t('foot.nogame', { setup: `<a class="upd" id="f-setup">${esc(t('foot.nogame.link'))}</a>` })}</span>
      ${clientFooter(i)}
      ${updFooter()}<span class="links">${LINKS.map(([k, label, addr]) => `<a data-open="${k}" title="${addr}">${label}</a>`).join('')}</span>
      <span class="end" title="${esc(t('foot.fan'))}">${esc(t('foot.fan'))}</span>`;
  }

  // The client (vimp.asi, ViceHook and its loader) in one word, the worst of them: ready, installs or updates on
  // Connect, or a problem in red. The host's long English lines are the tooltip. An older host sends no
  // clientParts: its lines then show as before.
  const CLIENT_ORDER = ['ready', 'other', 'missing', 'changed', 'absent'];
  function clientFooter(i) {
    const parts = Array.isArray(i.clientParts) ? i.clientParts : null;
    if (!parts || !parts.length) {
      return `${i.client ? `<span>${th('foot.client', { client: i.client })}</span>` : ''}${i.vicehook ? `<span ${/^missing:/.test(i.vicehook) ? 'style="color:var(--danger)"' : ''}>ViceHook <b>${esc(i.vicehook)}</b></span>` : ''}`;
    }
    const worst = parts.reduce((w, p) => (CLIENT_ORDER.indexOf(p.state) > CLIENT_ORDER.indexOf(w) ? p.state : w), 'ready');
    const tip = [i.client, i.vicehook && `ViceHook ${i.vicehook}`].filter(Boolean).join('\n');
    const bad = worst === 'changed' || worst === 'absent';
    return `<span class="client${bad ? ' bad' : ''}" title="${esc(tip)}">${t(`foot.client.${CLIENT_ORDER.includes(worst) ? worst : 'other'}`)}</span>`;
  }

  // ---- updates ----
  const pct = (p) => `${Math.round((p || 0) * 100)}%`;
  function updNote() {
    const u = st.update; if (!u) return '';
    // upd.<status>: {cur} is upd.you, {latest} the new version.
    const v = { current: u.current, latest: u.latest, progress: pct(u.progress), error: u.error || t('upd.noanswer') };
    const cur = t('upd.you', v);
    const k = u.status === 'current' && u.pin ? 'current.pin' : u.status;
    return ['checking', 'current', 'current.pin', 'available', 'pinned', 'downloading', 'installing', 'restarting', 'updated', 'error', 'off', 'dev'].includes(k)
      ? t(`upd.${k}`, { ...v, cur }) : cur;
  }
  function updateHealthNote() {
    const u = st.update;
    if (!u?.checkHealth || u.status === 'dev') return '';
    const { lastSuccessMs, failedSinceMs } = u.checkHealth;
    const date = (ms) => !Number.isSafeInteger(ms) || ms <= 0 || ms > 8640000000000000 ? ''
      : new Date(ms).toLocaleString(I18N.code, { dateStyle: 'medium', timeStyle: 'short' });
    const channel = t(u.channel === 'beta' ? 'ver.staging' : 'ver.stable');
    const last = date(lastSuccessMs), failed = date(failedSinceMs);
    const success = last ? t('set.version.last_check', { channel, date: last }) : t('set.version.no_check', { channel });
    return failed ? `${success} · ${t('set.version.failed_since', { date: failed })}` : success;
  }
  function updFooter() {
    const u = st.update; if (!u) return '';
    const v = { version: u.latest, progress: pct(u.progress) };
    const link = u.status === 'available' ? `<a class="upd new" id="upd-install">${th('hub.update', v)}</a>`
      : u.status === 'pinned' ? `<span class="upd-pin">${th('updf.out', v)}</span> · <a class="upd new" id="upd-resume" title="${esc(t('updf.resume.title'))}">${esc(t('updf.resume'))}</a>`
      : u.pin && u.status === 'current' ? `<a class="upd" id="upd-resume" title="${esc(t('updf.resume.title'))}">${esc(t('updf.resume'))}</a>`
      : u.status === 'downloading' ? `<a class="upd">${th('updf.downloading', v)}</a>`
      : u.status === 'updated' ? `<a class="upd new" id="upd-restart">${th('updf.restart', v)}</a>`
      : u.status === 'installing' || u.status === 'restarting' ? `<a class="upd">${esc(t(u.status === 'installing' ? 'updf.installing' : 'upd.restarting'))}</a>`
      : u.status === 'checking' ? `<a class="upd">${esc(t('updf.checking'))}</a>` : u.status === 'dev' ? `<a class="upd">${esc(t('updf.dev'))}</a>` : `<a class="upd" id="upd-check">${esc(t('updf.check'))}</a>`;
    const chip = u.pin ? ` <em class="beta pin" title="${esc(t('updf.pin.title'))}">${esc(t('updf.pin'))}</em>`
      : u.channel === 'beta' ? ` <em class="beta">${esc(t('updf.beta'))}</em>` : '';
    return `<span>ViceM <a class="ver" data-veropen title="${esc(t('ver.label'))}"><b>v${esc(u.current)}</b></a>${chip} · ${link}</span>`;
  }

  // ---- version to play (Settings > Updates, and a server that runs another version) ----
  const bare = (v) => String(v || '').trim().replace(/^v/i, '');
  // Semver order, as cli/src/update.rs: 0.2.8-beta.2 < 0.2.8-beta.10 < 0.2.8.
  const cmpVer = (a, b) => {
    const parse = (v) => { const [core, pre] = bare(v).split('+')[0].split(/-(.*)/s); return [core.split('.').map((n) => Number(n) || 0), pre ? pre.split('.') : []]; };
    const [an, ap] = parse(a), [bn, bp] = parse(b);
    for (let i = 0; i < Math.max(an.length, bn.length); i++) { const d = (an[i] || 0) - (bn[i] || 0); if (d) return Math.sign(d); }
    if (!ap.length || !bp.length) return ap.length === bp.length ? 0 : ap.length ? -1 : 1;
    for (let i = 0; i < Math.min(ap.length, bp.length); i++) {
      const x = ap[i], y = bp[i], nx = /^\d+$/.test(x), ny = /^\d+$/.test(y);
      const d = nx && ny ? Number(x) - Number(y) : nx ? -1 : ny ? 1 : x < y ? -1 : x > y ? 1 : 0;
      if (d) return Math.sign(d);
    }
    return Math.sign(ap.length - bp.length);
  };
  const sameVer = (a, b) => !!bare(a) && !!bare(b) && cmpVer(a, b) === 0;
  // What a pick installs: stable / staging are the newest release of that channel.
  const verOf = (pick) => { const v = st.versions || {}; return pick === 'stable' ? v.stable : pick === 'staging' ? v.staging : pick; };
  // The pick the settings say now: the pinned version, else the channel.
  const verNow = () => { const v = st.versions || {}; return v.pin ? bare(v.pin) : v.channel === 'beta' ? 'staging' : 'stable'; };
  // A server's version as a pick: its channel when it is the newest of it, so VI:MP keeps following.
  const pickFor = (ver) => { const v = st.versions || {}; return sameVer(ver, v.stable) ? 'stable' : sameVer(ver, v.staging) ? 'staging' : bare(ver); };
  const askVersions = (force) => { st.verAsked = true; send({ cmd: 'versions', force: !!force }); };
  const hosting = () => !!(st.info.hosting && st.info.hosting.running);
  function verConfirm(c) {
    const cur = (st.versions || {}).current || st.info.clientVersion;
    const back = cur && cmpVer(c.v, cur) < 0;
    // ver.restart: {older} is ver.restart.older or nothing, {again} ver.restart.again or nothing.
    return `<div class="ver-confirm"><span>${th('ver.restart', { version: bare(c.v), older: back ? t('ver.restart.older') : '', again: c.from === 'server' ? t('ver.restart.again') : '' }).replace('{b}', '<b>').replace('{/b}', '</b>')} ${esc(t(hosting() ? 'ver.stay.hosting' : 'ver.stay'))}</span>
      <div class="btn2 sm" id="ver-yes">${esc(t('ver.switch'))}</div><div class="btn2 sm ghost" id="ver-no">${esc(t('common.cancel'))}</div></div>`;
  }
  function versionRow() {
    const v = st.versions, label = `<label for="s-version">${esc(t('ver.label'))}</label>`;
    if (!v) return `<div class="row">${label}<select id="s-version" disabled><option>${esc(t('ver.asking'))}</option></select><span></span></div>`;
    if (!(v.list || []).length) return `<div class="row">${label}<span class="note err">${th('ver.err', { error: v.error || t('ver.err.none') })}</span><div class="btn2" id="ver-retry">${esc(t('ver.retry'))}</div></div>`;
    const pick = st.verPick || verNow(), target = verOf(pick);
    const yours = (x) => (sameVer(x, v.current) ? ` · ${t('ver.yours')}` : '');
    const opt = ([val, l]) => `<option value="${esc(val)}" ${val === pick ? 'selected' : ''}>${esc(l)}</option>`;
    const main = [v.stable && ['stable', `${t('ver.stable')} · v${v.stable}${yours(v.stable)}`], v.staging && ['staging', `${t('ver.staging')} · v${v.staging}${yours(v.staging)}`]].filter(Boolean);
    const others = v.list.map((r) => [r.v, `v${r.v} · ${t(r.beta ? 'ver.kind.beta' : 'ver.kind.stable')}${r.date ? ` · ${r.date}` : ''}${yours(r.v)}`]);
    // In use: this version, picked the way the settings already say. The same version picked another way (a
    // pin, or following a channel) only changes the settings.
    const inUse = sameVer(target, v.current) && pick === verNow();
    const c = st.verConfirm && st.verConfirm.from === 'settings' ? st.verConfirm : null;
    const sw = esc(t('ver.switch'));
    const btn = v.dev ? `<div class="btn2 off" title="${esc(t('ver.dev'))}">${sw}</div>`
      : inUse ? `<div class="btn2 off">${esc(t('ver.inuse'))}</div>`
      : c ? `<div class="btn2 off">${sw}</div>`
      : `<div class="btn2" id="ver-use">${sameVer(target, v.current) ? esc(t('ver.use')) : sw}</div>`;
    const back = target && cmpVer(target, v.current) < 0;
    const what = pick === 'stable' || pick === 'staging'
      ? t(`ver.what.${pick}${back ? '.back' : ''}`)
      : t('ver.what.pin', { version: pick });
    const resume = v.pin && !c ? ` <a class="upd" id="ver-resume">${esc(t('updf.resume'))}</a>` : '';
    return `<div class="row">${label}<select id="s-version">${main.map(opt).join('')}<optgroup label="${esc(t('ver.other'))}">${others.map(opt).join('')}</optgroup></select>${btn}
      ${c ? verConfirm(c) : `<div class="hint">${esc(what)}${resume} ${esc(t('ver.hint'))}</div>`}</div>`;
  }
  function drawVersionRow() { const el = $('#ver-row'); if (el) el.innerHTML = versionRow(); }
  // In a server's details: it runs another version than yours, and a button to play that one.
  function serverVersion(s) {
    const v = st.versions;
    if (!v && !st.verAsked) askVersions();
    const mine = (v && v.current) || st.info.clientVersion || '';
    const known = !!v && (v.list || []).some((r) => sameVer(r.v, s.version));
    const c = st.verConfirm && st.verConfirm.from === 'server' && sameVer(st.verConfirm.v, s.version) ? st.verConfirm : null;
    const note = (k, x) => `<span class="note">${th(k, x)}</span>`;
    const act = c ? '' : !v ? note('vm.looking')
      : !(v.list || []).length ? note('vm.err', { error: v.error || t('upd.noanswer') })
      : v.dev ? note('vm.dev')
      : known ? `<div class="btn2 sm" id="srv-ver" data-v="${esc(s.version)}">${th('vm.play', { version: s.version })}</div>`
      : note('vm.unknown');
    return `<div class="vermatch"><div class="vm-row"><div><b>${th('vm.runs', { version: s.version })}</b><span>${th('upd.you', { current: mine }).replace(/\.$/, '')}</span></div>${act}</div>${c ? verConfirm(c) : ''}</div>`;
  }
  function drawUpdate() {
    const u = st.update || {}, bar = $('#updbar');
    const busy = ['downloading', 'installing', 'restarting'].includes(u.status);
    if (u.status === 'updated') {
      bar.hidden = false;
      bar.innerHTML = `<div class="upd-head"><b>ViceM v${esc(u.latest)}</b>${u.beta ? `<em class="beta">${esc(t('updf.beta'))}</em>` : ''}<span>${esc(t('updb.installed'))}</span></div>
        <div class="upd-btns"><div class="connect" id="upd-restart2"><span>${esc(t('updb.restart'))}</span></div></div>`;
      return;
    }
    if (!(busy || (u.status === 'available' && !st.updHidden))) { bar.hidden = true; return; }
    // The release notes: their first lines, as text.
    const notes = String(u.notes || '').split(/\r?\n/).filter((l) => !/^\s*#/.test(l)).map((l) => l.replace(/^[#>*\-\s]+/, '').trim()).filter(Boolean).slice(0, 4);
    bar.hidden = false;
    bar.innerHTML = `<div class="upd-head"><b>ViceM v${esc(u.latest)}</b>${u.beta ? `<em class="beta">${esc(t('updf.beta'))}</em>` : ''}<span>${esc(busy ? updNote() : t('updb.out', { current: u.current }))}</span></div>
      ${busy ? `<div class="upd-bar"><i style="width:${u.status === 'downloading' ? pct(u.progress) : '100%'}"></i></div>`
        : `${notes.length ? `<ul>${notes.map((n) => `<li>${esc(n)}</li>`).join('')}</ul>` : ''}
        ${u.error ? `<div class="upd-err">${esc(u.error)}</div>` : ''}
        <div class="upd-btns"><div class="connect" id="upd-install2"><span>${esc(t('updb.now'))}</span></div><div class="btn2 ghost" id="upd-later">${esc(t('updb.later'))}</div></div>
        <div class="upd-foot">${esc(t(hosting() ? 'updb.foot.hosting' : 'updb.foot'))}</div>`}`;
  }

  // The phase: join.phase.<id>. The page's own steps say theirs; the host's (in English) are read.
  const joinMode = () => {
    const k = (() => {
      if (st.join.error) return st.join.action ? 'action' : 'refused';
      if (st.join.phase) return st.join.phase;
      const s = String(st.join.step || '').toLowerCase();
      if (s.includes('download') || s.includes('resource') || s.includes('loading')) return 'resources';
      if (s.includes('install') || s.includes('prepar')) return 'client';
      if (s.includes('game') || s.includes('start') || s.includes('finish')) return 'launch';
      return 'network';
    })();
    return t(`join.phase.${k}`);
  };
  const drawJoin = () => {
    const el = $('#joinflow');
    if (!st.join || !st.join.active) { if (el) el.hidden = true; return; }
    el.hidden = false;
    el.classList.toggle('err', !!st.join.error);
    const pct = Math.round(Math.min(100, Math.max(0, (st.join.progress || 0) * 100)));
    const log = st.join.log || [];
    const step = st.join.step || t('join.step4');
    const name = st.join.server || st.join.addr || t('join.server');
    const m = st.join.mode ? modeOf(st.join.mode) : [joinMode(), ''];
    const modeLine = [m[0], st.join.language].filter(Boolean).join(' · ') || joinMode();
    const res = st.join.resources || [];
    const photo = st.join.photo ? `background-image:url('${esc(st.join.photo)}')` : '';
    el.innerHTML = `<div class="join-backdrop" aria-hidden="true"></div>
      <aside class="detail join-panel">
      <div class="photo" style="${photo}"><div class="over"><div class="mode">${esc(modeLine)}</div><h2 class="${titleFit(name)}" title="${esc(name)}">${esc(name)}</h2></div></div>
      <div class="stripe"><i></i><i></i><i></i></div>
      <div class="body-pane">
        <div class="stats">
          <div><small>${esc(t('join.progress'))}</small><b class="num">${pct}<em>%</em></b></div>
          <div><small>${esc(t('stat.resources'))}</small><b>${res.length || st.join.resourceCount || 0}</b></div>
          <div><small>${esc(t('join.phase'))}</small><b style="font-size:22px">${esc(joinMode())}</b></div>
        </div>
        <p>${esc(st.join.sub || step)}</p>
        ${res.length ? `<div><h3>${esc(t('detail.resources'))}</h3>${fiveResources(res)}</div>` : ''}
        <div><h3>${esc(t('join.log'))}</h3><div class="join-log">${log.length ? log.map((l, i) => `<div class="${i === log.length - 1 ? 'cur' : ''}">${esc(l)}</div>`).join('') : `<div class="cur">${esc(t('join.waiting'))}</div>`}</div></div>
        <div class="join-bar"><div class="slots"><i style="width:${pct}%"></i></div></div>
      </div>
      <div class="enter"><div class="connect no"><span>${esc(step)}</span><small class="num">${pct}%</small></div></div>
      </aside>`;
  };
  // `action`: the player has a step to do on this PC (the server did not refuse anything): the panel says so and
  // stays longer, as it is read, until a click closes it.
  const endJoin = (err, action) => {
    clearInterval(st.joinTick);
    st.joinTick = null;
    if (err) {
      st.join = { ...(st.join || {}), active: true, error: true, action: !!action, sub: err, step: t(action ? 'join.failed.action' : 'join.failed'), progress: 1 };
      drawJoin();
      const mine = st.join;
      setTimeout(() => { if (st.join === mine) { st.join = null; drawJoin(); } }, action ? 30000 : 9000);
      return;
    }
    if (st.join) {
      st.join.progress = 1;
      st.join.step = t('join.started'); st.join.phase = 'launch';
      st.join.sub = t('join.started.sub');
      st.join.log = [...(st.join.log || []), t('join.handoff')];
      drawJoin();
    }
    // The panel goes; the Connect button and the footer say the game is starting until it is in (st.session).
    setTimeout(() => { st.join = null; drawJoin(); }, 3000);
  };
  const startJoin = (s) => {
    const res = (s.resources || []).filter(Boolean);
    st.join = {
      active: true, server: s.name, addr: s.addr, resources: res, resourceCount: res.length,
      photo: s.photo, mode: s.mode, language: s.language,
      progress: 0.06, step: t('join.step1'), sub: t('join.step1.sub'), phase: JOIN_PHASE[0],
      log: [t('join.log.to', { addr: s.addr }), t('join.log.server', { name: s.name })], resIdx: 0, tick: 0,
    };
    drawJoin();
    clearInterval(st.joinTick);
    st.joinTick = setInterval(() => {
      if (!st.join || !st.join.active || st.join.error) return;
      st.join.tick += 1;
      const n = st.join.tick;
      const base = Math.min(0.75, 0.08 + n * 0.016);
      if (n <= JOIN_STEPS.length) {
        st.join.step = t(`join.step${n}`);
        st.join.sub = t(`join.step${n}.sub`);
        st.join.phase = JOIN_PHASE[n - 1];
        st.join.log.push(st.join.step + '…');
      } else if (res.length && st.join.resIdx < res.length) {
        const r = res[st.join.resIdx++];
        st.join.step = t('join.downloading'); st.join.phase = 'resources';
        st.join.sub = t('join.fetching', { name: r });
        st.join.log.push(t('join.log.downloading', { name: r }));
      } else {
        st.join.step = t('join.loading'); st.join.phase = 'resources';
        st.join.sub = t('join.loading.sub');
        st.join.progress = Math.min(0.9, (st.join.progress || 0) + 0.015);
      }
      st.join.progress = Math.max(st.join.progress || 0, base);
      if (st.join.log.length > 14) st.join.log = st.join.log.slice(-14);
      drawJoin();
    }, 520);
  };

  // ---- ViceM v5: Smart Queue on Full Servers ----
  function playQueueChime() {
    try {
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return;
      const ctx = new AC();
      const now = ctx.currentTime;
      [[587.33, 0, 0.16], [880, 0.12, 0.28]].forEach(([freq, delay, dur]) => {
        const osc = ctx.createOscillator();
        const gain = ctx.createGain();
        osc.type = 'sine';
        osc.frequency.setValueAtTime(freq, now + delay);
        gain.gain.setValueAtTime(0.001, now + delay);
        gain.gain.exponentialRampToValueAtTime(0.14, now + delay + 0.02);
        gain.gain.exponentialRampToValueAtTime(0.001, now + delay + dur);
        osc.connect(gain); gain.connect(ctx.destination);
        osc.start(now + delay); osc.stop(now + delay + dur + 0.02);
      });
      setTimeout(() => ctx.close().catch(() => {}), 700);
    } catch {}
  }

  function stopQueue(silent) {
    if (!st.queue) return;
    clearInterval(st.queue.pollTimer);
    clearInterval(st.queue.tickTimer);
    const name = st.queue.name;
    st.queue = null;
    drawQueue();
    drawDetail();
    if (!silent) window.vimp.notice({ kind: 'info', text: `Left queue for ${name}.` });
  }

  function drawQueue() {
    const el = $('#queue-bar');
    if (!el) return;
    const q = st.queue;
    if (!q) { el.hidden = true; el.innerHTML = ''; return; }
    const elapsed = Math.max(0, Math.floor((Date.now() - q.startedAt) / 1000));
    const mm = Math.floor(elapsed / 60), ss = String(elapsed % 60).padStart(2, '0');
    el.hidden = false;
    el.innerHTML = `<div class="q-left">
        <i class="q-pulse" aria-hidden="true"></i>
        <div class="q-copy">
          <b>In queue for ${esc(q.name)} — ${q.players}/${q.slots}</b>
          <span>Checking every 5s… · Elapsed ${mm}:${ss}</span>
        </div>
      </div>
      <div class="q-actions">
        <button type="button" class="btn2 sm ghost q-chime ${q.chime ? 'on' : ''}" id="q-chime" title="Toggle notification chime when a slot opens">${q.chime ? '🔔 Chime On' : '🔕 Muted'}</button>
        <button type="button" class="btn2 sm" id="q-anyway">Join Anyway</button>
        <button type="button" class="btn2 sm ghost" id="q-cancel">Cancel</button>
      </div>`;
  }

  function checkQueueProgress() {
    const q = st.queue;
    if (!q) return;
    const s = st.servers.find((x) => x.id === q.id || x.addr === q.addr);
    if (!s) return;
    q.players = s.players;
    q.slots = s.slots;
    if (alive(s) && s.slots > 0 && s.players < s.slots) {
      const wantChime = q.chime;
      stopQueue(true);
      if (wantChime) playQueueChime();
      window.vimp.notice({ kind: 'ok', text: `Slot opened on ${s.name}! Connecting…` });
      st.sel = s.id;
      forceConnect(s);
    } else {
      drawQueue();
    }
  }

  function startQueue(s) {
    if (st.queue && st.queue.id === s.id) return;
    stopQueue(true);
    st.queue = {
      id: s.id, name: s.name, addr: s.addr, players: s.players, slots: s.slots,
      startedAt: Date.now(), chime: true,
      pollTimer: setInterval(() => { send({ cmd: 'refresh' }); }, 5000),
      tickTimer: setInterval(drawQueue, 1000),
    };
    drawQueue();
    drawDetail();
    window.vimp.notice({ kind: 'info', text: `Joined smart queue for ${s.name}. We'll connect automatically when a slot opens.` });
  }

  function forceConnect(s) {
    if (!s || !alive(s) || waitForGame(s)) return;
    const pw = s.locked ? ($('#join-pw') || {}).value || '' : '';
    if (s.locked && !pw) {
      const inp = $('#join-pw'); if (inp) inp.focus();
      return window.vimp.notice({ kind: 'info', text: t('toast.password', { name: s.name }) });
    }
    startJoin(s);
    const payload = { cmd: 'play', launcherLanguage: pickLang(I18N.pref), id: s.id, serverName: s.name, resources: (s.resources || []).join('\n') };
    if (s.locked) payload.password = pw;
    send(payload);
  }

  // ---- ViceM v5: Friends & Direct Join Drawer ----
  const FRIENDS_KEY = 'vicem_friends';
  function loadFriends() {
    try {
      const raw = localStorage.getItem(FRIENDS_KEY);
      if (raw) {
        const arr = JSON.parse(raw);
        if (Array.isArray(arr)) return arr;
      }
    } catch {}
    if (!window.ipc && !webview) {
      return [
        { name: 'Lucia', partyAddr: null },
        { name: 'Mateo', partyAddr: null },
        { name: 'Kova', partyAddr: null },
      ];
    }
    return [];
  }
  function saveFriends(list) {
    st.friends = list;
    try { localStorage.setItem(FRIENDS_KEY, JSON.stringify(list)); } catch {}
    updateFriendsBadge();
    if (st.friendsOpen) drawFriendsDrawer();
  }
  function resolveFriendServer(f) {
    const low = String(f.name || '').trim().toLowerCase();
    for (const s of st.servers) {
      if (alive(s) && Array.isArray(s.who) && s.who.some((p) => String(p.name || '').trim().toLowerCase() === low)) {
        return { server: s, source: 'live' };
      }
    }
    if (f.partyAddr) {
      const s = st.servers.find((x) => x.addr === f.partyAddr);
      if (s) return { server: s, source: 'party' };
      return { server: { id: null, name: f.partyName || f.partyAddr, addr: f.partyAddr, players: 0, slots: 0 }, source: 'party' };
    }
    return null;
  }
  function updateFriendsBadge() {
    if (!st.friends) st.friends = loadFriends();
    const online = st.friends.filter((f) => !!resolveFriendServer(f)).length;
    const b = $('#friends-online-badge');
    if (b) { b.hidden = online === 0; b.textContent = String(online); }
  }
  function toggleFriendsDrawer(open) {
    st.friendsOpen = open ?? !st.friendsOpen;
    const dr = $('#friends-drawer'), bd = $('#friends-backdrop');
    if (dr) dr.hidden = !st.friendsOpen;
    if (bd) bd.hidden = !st.friendsOpen;
    if (st.friendsOpen) {
      drawFriendsDrawer();
      const inp = $('#friend-add-input');
      if (inp) setTimeout(() => inp.focus(), 40);
    }
  }
  function copyText(text, msg) {
    if (webview || window.ipc) send({ cmd: 'copy', text });
    else {
      if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(text).catch(() => {});
      window.vimp.notice({ kind: 'ok', text: msg || 'Copied!' });
    }
  }
  function drawFriendsDrawer() {
    const dr = $('#friends-drawer');
    if (!dr) return;
    if (!st.friends) st.friends = loadFriends();
    const enriched = st.friends.map((f) => ({ ...f, match: resolveFriendServer(f) }));
    enriched.sort((a, b) => (b.match ? 1 : 0) - (a.match ? 1 : 0) || a.name.localeCompare(b.name));
    const onlineCount = enriched.filter((x) => x.match).length;
    const selSrv = st.servers.find((x) => x.id === st.sel);
    dr.innerHTML = `<div class="fr-head">
        <div><h3>Friends &amp; Party</h3><span class="fr-sub">${onlineCount} online · ${enriched.length} total</span></div>
        <button type="button" class="fr-close" id="friends-close" title="Close">✕</button>
      </div>
      <div class="fr-add">
        <label class="field"><input id="friend-add-input" placeholder="Add friend by nickname…" maxlength="32" spellcheck="false"></label>
        <button type="button" class="btn2 sm primary" id="friend-add-btn">Add</button>
      </div>
      ${selSrv ? `<div class="fr-party">
        <div class="fr-party-info"><small>ACTIVE SERVER INVITE</small><b title="${esc(selSrv.name)}">${esc(selSrv.name)}</b></div>
        <button type="button" class="btn2 sm invite-btn" data-party-copy="${esc(selSrv.addr)}">Copy Party Invite</button>
      </div>` : ''}
      <div class="fr-list">
        ${enriched.length ? enriched.map((f) => {
          const srv = f.match && f.match.server;
          const ini = f.name.slice(0, 2).toUpperCase();
          return `<div class="fr-item ${srv ? 'on' : ''}">
            <div class="fr-av">${esc(ini)}<i class="fr-dot ${srv ? 'live' : ''}"></i></div>
            <div class="fr-meta">
              <b>${esc(f.name)}</b>
              ${srv ? `<span class="fr-srv" title="${esc(srv.name)}">Playing on ${esc(srv.name)}${srv.slots ? ` · ${srv.players}/${srv.slots}` : ''}</span>` : '<span class="fr-off">Offline · Not on a server</span>'}
            </div>
            <div class="fr-btns">
              ${srv ? `<button type="button" class="btn2 sm primary" data-friend-join="${esc(srv.addr)}" title="Join ${esc(f.name)}">Join</button>
                <button type="button" class="btn2 sm ghost" data-party-copy="${esc(srv.addr)}" title="Copy vicem://connect invite">Invite</button>` : (selSrv ? `<button type="button" class="btn2 sm ghost" data-friend-party="${esc(f.name)}" title="Set party server to ${esc(selSrv.name)}">Set Party</button>` : '')}
              <button type="button" class="fr-rm" data-friend-rm="${esc(f.name)}" title="Remove friend">✕</button>
            </div>
          </div>`;
        }).join('') : '<div class="fr-empty"><b>No friends added yet</b><span>Add a teammate by nickname to see when they are online and join them in one click.</span></div>'}
      </div>`;
  }
  function addFriendFromInput() {
    const inp = $('#friend-add-input');
    const name = (inp && inp.value || '').trim();
    if (!name) return;
    if (!st.friends) st.friends = loadFriends();
    if (st.friends.some((f) => f.name.toLowerCase() === name.toLowerCase())) {
      return window.vimp.notice({ kind: 'info', text: `${name} is already in your friends list.` });
    }
    saveFriends([...st.friends, { name, partyAddr: null }]);
    window.vimp.notice({ kind: 'ok', text: `Added ${name} to Friends.` });
  }
  function joinByAddr(addr) {
    const s = st.servers.find((x) => x.addr === addr);
    toggleFriendsDrawer(false);
    if (s) {
      st.sel = s.id;
      if (st.view !== 'all') showView('all');
      else drawList();
      connect();
    } else {
      send({ cmd: 'direct', addr });
    }
  }

  const connect = () => {
    const s = st.servers.find((x) => x.id === st.sel);
    if (mac) {
      if (macCanPlay(s) && !st.session) send({ cmd: 'mac_play', id: s.id });
      return;
    }
    if (!s || !alive(s) || waitForGame(s)) return;
    if (s.slots > 0 && s.players >= s.slots) {
      startQueue(s);
      return;
    }
    forceConnect(s);
  };
  // Refresh: the host asks every server again and answers with a new state; the button spins until then
  // (or 5 s, if no answer comes).
  const refresh = () => {
    if (st.refreshing) return;
    st.refreshing = setTimeout(doneRefresh, 5000);
    $('#btn-refresh').classList.add('busy');
    if (mac) bannersAsked.clear();
    send({ cmd: 'refresh' });
  };
  const doneRefresh = () => {
    clearTimeout(st.refreshing); st.refreshing = null;
    $('#btn-refresh').classList.remove('busy');
  };
  const toggleAdd = (on) => {
    const el = $('#addsrv'); el.hidden = on === undefined ? !el.hidden : !on;
    if (!el.hidden) $('#add-host').focus();
  };
  const addServer = () => {
    const host = $('#add-host').value.trim();
    if (!host) { $('#add-host').focus(); return; }
    send({ cmd: 'manual', host, port: $('#add-port').value.trim(), name: $('#add-name').value.trim() });
    st.added = host.includes(':') ? host : `${host}:${$('#add-port').value.trim() || 7788}`;
    st.gone.manual.delete(st.added);
    // Show it where it lands: Servers > Added.
    if (st.view !== 'all') showView('all');
    setSource('added');
    ['#add-host', '#add-port', '#add-name'].forEach((k) => { $(k).value = ''; });
    toggleAdd(false);
  };
  // A vimp:// link (vimp.app's Join button): show that server with its Connect button, never join by itself
  // (any page can open a link). Not listed (yet): wait for the Public list a little, then Direct connect.
  const findLink = () => {
    const l = st.link;
    if (!l) return;
    if (st.setup) { l.at = Date.now(); return; }
    const a = l.addr.toLowerCase();
    const s = st.servers.find((x) => [x.addr, x.id, x.manual].some((v) => (v || '').toLowerCase() === a));
    if (s) {
      st.q = ''; $('#search').value = ''; st.filter = 'all'; st.room = false; st.open = false;
      if (st.view !== 'all') showView('all');
      st.sel = s.id;
      setSource(s.public ? 'public' : s.manual ? 'added' : (s.local || s.lan) && s.from !== 'recent' ? 'local' : s.fav ? 'favorites' : 'recent');
      // A public server (the masterlist's: vimp.app's Join) that needs nothing from the player: join at once,
      // as its Connect button would. Its ping can come a moment after the list: wait for it (10 s at most).
      const auto = s.public && !s.locked && !s.otherVersion && !(st.join && st.join.active);
      if (auto && !alive(s) && Date.now() - l.at < 10000) return;
      st.link = null;
      if (auto && alive(s) && s.players < s.slots) return connect();
      window.vimp.notice({ kind: 'info', text: t('toast.link', { name: s.name }) });
      return;
    }
    if (st.view !== 'all') showView('all');
    if ((st.src || 'public') !== 'public') setSource('public');
    if (Date.now() - l.at < 10000) return;
    st.link = null;
    $('#direct').value = l.addr; toggleDirect(true);
    window.vimp.notice({ kind: 'info', text: t('toast.link.direct', { addr: l.addr }) });
  };
  const direct = () => {
    if (mac) return;
    const a = $('#direct').value.trim();
    if (!a || waitForGame(null)) return;
    toggleDirect(false);
    startJoin({ name: a, addr: a, resources: [] });
    send({ cmd: 'direct', launcherLanguage: pickLang(I18N.pref), addr: a, serverName: a });
  };

  document.addEventListener('input', (e) => {
    if (!st.setup) return;
    if (e.target.id === 'fr-name') { st.setup.name = e.target.value; setupCheckSoon(); }
    if (e.target.id === 'fr-vodka') { st.setup.larp = e.target.value; st.setup.scanning = false; setupCheckSoon(); }
  });
  document.addEventListener('click', (e) => {
    const tg = e.target;
    // The quick setup covers the window: only it and the window buttons answer.
    if (st.setup) {
      const w = tg.closest('[data-win]'); if (w) return send({ cmd: 'win', what: w.dataset.win });
      if (tg.closest('#first-run-modal') || tg.closest('#setup')) setupClick(tg);
      return;
    }
    if (tg.closest('#s-setup') || tg.closest('#f-setup')) return openSetup(true);
    if (tg.closest('#s-dlink')) { const act = tg.closest('#s-dlink').dataset.act; return act && send({ cmd: act }); }
    // A server's resources window: ✕ or a click outside it closes it.
    if (!$('#resbox').hidden) { if (tg.closest('[data-resclose]') || !tg.closest('.modal-card')) closeServerResources(); return; }
    // "+N" (or the heading) under a server's resources: all of them.
    if (tg.closest('[data-resall]')) {
      const s = tg.closest('#joinflow') ? st.join : st.servers.find((x) => x.id === st.sel);
      if (s) return openServerResources((s.resources || []).filter(Boolean), s.server || s.name || '');
    }
    // A failed join's panel: a click closes it (it stays a while so its message can be read).
    if (st.join && st.join.error && tg.closest('#joinflow')) { st.join = null; drawJoin(); return; }
    // A resource's window: ✕ or a click outside closes it, a thumbnail shows its picture; its buttons go on below.
    if (!$('#hubbox').hidden) {
      if (tg.closest('[data-hubclose]') || !tg.closest('.modal-card')) return closeHub();
      const sh = tg.closest('[data-hubshot]'); if (sh) { st.hubShot = Number(sh.dataset.hubshot); return drawHubBox(); }
    }
    // Direct connect's window: its two buttons, or a click outside the card closes it.
    if (!$('#directbox').hidden) {
      if (tg.closest('#direct-go')) return direct();
      if (tg.closest('#direct-cancel') || !tg.closest('.modal-card')) toggleDirect(false);
      return;
    }
    // The Mode column's menu: a mode picks it and closes the menu, a switch stays open; anywhere else closes it.
    if (tg.closest('[data-mode]')) { st.filter = tg.closest('[data-mode]').dataset.mode; toggleModes(false); drawList(); return; }
    if (tg.closest('[data-tog]')) { const k = tg.closest('[data-tog]').dataset.tog; st[k] = !st[k]; drawList(); return; }
    if (tg.closest('#modepick')) return toggleModes();
    if (!tg.closest('#modemenu')) toggleModes(false);
    const tr = tg.closest('tr[data-id]');
    if (tg.closest('[data-fav]') && tr) {
      const s = st.servers.find((x) => x.id === tr.dataset.id); s.fav = !s.fav; send({ cmd: 'fav', id: s.id, on: s.fav, name: s.name }); drawList(); return;
    }
    if (tg.closest('[data-play]') && tr) { st.sel = tr.dataset.id; drawList(); return connect(); }
    if (tg.closest('th[data-sort]')) return cycleSort(tg.closest('th[data-sort]').dataset.sort);
    if (tg.closest('[data-rm]') && tr) return removeOne(st.servers.find((x) => x.id === tr.dataset.id));
    if (tr) { st.sel = tr.dataset.id; drawList(); return; }
    if (tg.closest('[data-src]')) return setSource(tg.closest('[data-src]').dataset.src);
    if (tg.closest('[data-open]')) return send({ cmd: 'open', link: tg.closest('[data-open]').dataset.open });
    if (tg.closest('#btn-clear')) { st.confirm = st.confirm ? null : inRecent() ? 'recent' : 'added'; drawConfirm(); return; }
    if (tg.closest('#confirm-ok')) return clearAll();
    if (tg.closest('#confirm-no')) { st.confirm = null; return drawConfirm(); }
    if (tg.closest('#newsbar-close')) return markRead([tg.closest('#newsbar-close').dataset.newsid]);
    if (tg.closest('#newsbar-open')) return showView('news');
    const nav = tg.closest('#nav a');
    if (nav) return showView(nav.dataset.view);
    if (st.view === 'news') {
      if (tg.closest('#news-refresh')) { tg.closest('#news-refresh').classList.add('busy'); return send({ cmd: 'news', force: true }); }
      const more = tg.closest('[data-newsopen]'); if (more) return send({ cmd: 'news_open', id: more.dataset.newsopen });
    }
    if (st.view === 'resources') {
      const hk = tg.closest('[data-hubkind]'); if (hk) { st.hubKind = hk.dataset.hubkind; return drawResources(); }
      if (tg.closest('#hub-refresh')) { tg.closest('#hub-refresh').classList.add('busy'); return send({ cmd: 'hub', force: true }); }
      if (tg.closest('#hub-site')) return send({ cmd: 'hub_open' });
      const pg = tg.closest('[data-hubpage]'); if (pg) return send({ cmd: 'hub_open', name: pg.dataset.hubpage });
      const inst = tg.closest('[data-hubin]:not(.busy)');
      if (inst) { st.hubJob = { name: inst.dataset.hubin, text: t('hub.downloading') }; drawHubGrid(); return send({ cmd: 'hub_install', name: inst.dataset.hubin }); }
      const rm = tg.closest('[data-hubrm]:not(.busy)'); if (rm) return send({ cmd: 'hub_remove', name: rm.dataset.hubrm });
      if (tg.closest('.hub-act')) return;
      const op = tg.closest('[data-hubopen]'); if (op) return openHub(op.dataset.hubopen);
    }
    if (st.view === 'host') {
      const f = st.hf;
      if (tg.closest('#h-back')) return showView('all');
      if (tg.closest('#h-save')) return saveHost(false);
      if (tg.closest('#h-start')) return saveHost(true);
      if (tg.closest('#h-stop')) return send({ cmd: 'host_stop' });
      if (tg.closest('#h-play')) { const h = st.info.hosting; if (waitForGame(null)) return; return send({ cmd: 'play', launcherLanguage: pickLang(I18N.pref), id: `127.0.0.1:${h.port}`, password: f.password || '' }); }
      if (tg.closest('#h-showpw')) { const i = $('#h-password'); i.type = i.type === 'password' ? 'text' : 'password'; tg.closest('#h-showpw').textContent = t(i.type === 'password' ? 'host.password.show' : 'host.password.hide'); return; }
      if (tg.closest('#h-adv')) { readHost(); f.errors = {}; f.advOpen = st.advOpen = !f.advOpen; return drawHost(); }
      if (tg.closest('#h-advreset')) { const a = f.advanced || { tickHz: [10, 20, 30], range: [50, 300, 1000] }; $('#h-hz').value = a.tickHz[1]; $('#h-range').value = a.range[1]; return; }
      if (tg.closest('#h-spreset')) { (f.defaultSpawn || '').split(',').forEach((v, i) => { $(`#h-sp${i}`).value = v.trim(); }); return; }
      const lan = tg.closest('[data-lan]'); if (lan) { readHost(); f.errors = {}; f.lan = lan.dataset.lan === '1'; return drawHost(); }
      const add = tg.closest('[data-add]'); if (add) { f.ensure.push(add.dataset.add); return drawEnsure(); }
      const res = tg.closest('#h-ensure .res');
      if (res) {
        const i = Number(res.dataset.i);
        if (tg.closest('[data-rm]')) { f.ensure.splice(i, 1); return drawEnsure(); }
        const mv = tg.closest('[data-mv]');
        if (mv) { const j = i + Number(mv.dataset.mv); if (j >= 0 && j < f.ensure.length) [f.ensure[i], f.ensure[j]] = [f.ensure[j], f.ensure[i]]; return drawEnsure(); }
        return;
      }
      if (tg.closest('#h-addcv')) { syncConvars(); f.convars.push(['', '']); drawConvars(); const k = document.querySelectorAll('#h-convars .k'); k[k.length - 1].focus(); return; }
      if (tg.closest('[data-cvrm]')) { syncConvars(); f.convars.splice([...document.querySelectorAll('#h-convars .cv')].indexOf(tg.closest('.cv')), 1); return drawConvars(); }
      if (tg.closest('[data-browse="res"]')) return send({ cmd: 'browse', what: 'resources' });
    }
    if (tg.closest('#upd-check') || tg.closest('#upd-check2')) { st.updHidden = false; return send({ cmd: 'update_check' }); }
    if (tg.closest('#upd-restart') || tg.closest('#upd-restart2')) return send({ cmd: 'update_restart' });
    if (tg.closest('#upd-install') || tg.closest('#upd-install2')) { st.updHidden = false; return send({ cmd: 'update_install' }); }
    if (tg.closest('#upd-resume') || tg.closest('#ver-resume')) { st.updHidden = false; st.verPick = null; return send({ cmd: 'update_resume' }); }
    if (tg.closest('#upd-later')) { st.updHidden = true; return drawUpdate(); }
    if (tg.closest('[data-veropen]')) { if (st.view !== 'settings') showView('settings'); const r = $('#ver-row'); if (r) r.scrollIntoView({ block: 'center' }); return; }
    if (tg.closest('#ver-retry')) { st.versions = null; drawVersionRow(); return askVersions(true); }
    if (tg.closest('#ver-use')) {
      const p = ($('#s-version') || {}).value; if (!p) return;
      st.verPick = p;
      // Only the settings change (same version): no restart, nothing to confirm.
      if (sameVer(verOf(p), (st.versions || {}).current)) { st.verPick = null; return send({ cmd: 'version_use', to: p }); }
      st.verConfirm = { to: p, v: verOf(p), from: 'settings' }; return drawVersionRow();
    }
    if (tg.closest('#srv-ver')) { const v = tg.closest('#srv-ver').dataset.v; st.verConfirm = { to: pickFor(v), v, from: 'server' }; return drawDetail(); }
    if (tg.closest('#ver-yes')) { const c = st.verConfirm; st.verConfirm = null; st.verPick = null; drawVersionRow(); drawDetail(); if (c) send({ cmd: 'version_use', to: c.to }); return; }
    if (tg.closest('#ver-no')) { st.verConfirm = null; drawVersionRow(); return drawDetail(); }
    if (tg.closest('#s-save')) return saveSettings();
    if (tg.closest('#a-mic')) return micTest(!st.micOn);
    if (tg.closest('#a-play')) return send({ cmd: 'sound_test', output: ($('#g-voice_output_device') || {}).value || '' });
    if (tg.closest('#s-diag')) return send({ cmd: 'diag' });
    if (tg.closest('#s-logs')) { e.preventDefault(); return send({ cmd: 'logs_open' }); }
    const br = tg.closest('[data-browse]'); if (br) return send({ cmd: 'browse', what: br.dataset.browse });
    const pr = tg.closest('[data-profile]');
    if (pr) { send({ cmd: 'profile', name: pr.dataset.profile, remove: !!tg.closest('[data-remove]') }); $('#profiles').hidden = true; return; }
    if (tg.closest('#profiles')) return;
    if (tg.closest('#profile-btn') && !mac) { drawProfiles(); $('#profiles').hidden = !$('#profiles').hidden; if (!$('#profiles').hidden) $('#new-profile').focus(); return; }
    $('#profiles').hidden = true;
    const macCandidate = mac && tg.closest('[data-mac-server-update]');
    if (macCandidate) return send({ cmd: 'mac_server_update', id: macCandidate.dataset.macServerUpdate });
    if (mac && tg.closest('[data-mac-update]')) return send({ cmd: 'mac_client_update' });
    if (tg.closest('#connect')) return connect();
    if (tg.closest('#copy')) { const s = st.servers.find((x) => x.id === st.sel); if (s) send({ cmd: 'copy', text: s.addr }); return; }
    if (tg.closest('#copy-invite')) {
      const s = st.servers.find((x) => x.id === st.sel);
      if (s) {
        const link = 'vicem://connect/' + s.addr;
        if (webview || window.ipc) send({ cmd: 'copy', text: link });
        else {
          if (navigator.clipboard && navigator.clipboard.writeText) navigator.clipboard.writeText(link).catch(() => {});
          window.vimp.notice({ kind: 'ok', text: 'Invite link copied!' });
        }
      }
      return;
    }
    const thBtn = tg.closest('[data-theme-pick]');
    if (thBtn) {
      applyTheme(thBtn.dataset.themePick, true);
      const th = VICEM_THEMES.find((x) => x.id === thBtn.dataset.themePick);
      if (th) window.vimp.notice({ kind: 'ok', text: 'Theme switched to ' + th.name });
      return;
    }
    const vpBtn = tg.closest('[data-vpreset]');
    if (vpBtn) { applyVodkaPreset(vpBtn.dataset.vpreset); return; }
    if (tg.closest('#vodka-recheck')) { checkVodkaHealth(); return; }
    if (tg.closest('#vodka-mods-refresh')) { checkVodkaMods(); return; }
    if (tg.closest('#vodka-mods-open')) { send({ cmd: 'vodka_mods_open_folder' }); return; }
    const vmodBtn = tg.closest('[data-vmod-toggle]');
    if (vmodBtn) { toggleVodkaMod(vmodBtn.dataset.vmodToggle); return; }
    if (tg.closest('#s-discord-rpc-toggle')) { toggleDiscordRpc(); return; }
    const vpackBtn = tg.closest('[data-vpack-toggle]');
    if (vpackBtn) { toggleVicemPackItem(vpackBtn.dataset.vpackToggle); return; }
    if (tg.closest('#friends-btn')) { toggleFriendsDrawer(); return; }
    if (tg.closest('#friends-close') || tg.closest('#friends-backdrop')) { toggleFriendsDrawer(false); return; }
    if (tg.closest('#friend-add-btn')) { addFriendFromInput(); return; }
    const fJoin = tg.closest('[data-friend-join]');
    if (fJoin) { joinByAddr(fJoin.dataset.friendJoin); return; }
    const pCopy = tg.closest('[data-party-copy]');
    if (pCopy) { copyText('vicem://connect/' + pCopy.dataset.partyCopy, 'Party invite link copied!'); return; }
    const fParty = tg.closest('[data-friend-party]');
    if (fParty) {
      const sel = st.servers.find((x) => x.id === st.sel);
      if (sel && st.friends) {
        saveFriends(st.friends.map((f) => f.name === fParty.dataset.friendParty ? { ...f, partyAddr: sel.addr, partyName: sel.name } : f));
        window.vimp.notice({ kind: 'ok', text: `Set ${fParty.dataset.friendParty}'s party server to ${sel.name}.` });
      }
      return;
    }
    const fRm = tg.closest('[data-friend-rm]');
    if (fRm && st.friends) {
      saveFriends(st.friends.filter((f) => f.name !== fRm.dataset.friendRm));
      return;
    }
    if (tg.closest('#q-cancel')) { stopQueue(false); return; }
    if (tg.closest('#q-chime') && st.queue) { st.queue.chime = !st.queue.chime; drawQueue(); return; }
    if (tg.closest('#q-anyway') && st.queue) {
      const s = st.servers.find((x) => x.id === st.queue.id);
      stopQueue(true);
      if (s) forceConnect(s);
      return;
    }
    if (tg.closest('#btn-direct')) return toggleDirect(true);
    if (tg.closest('#btn-refresh')) return refresh();
    if (tg.closest('#btn-add')) return toggleAdd();
    if (tg.closest('#add-ok')) return addServer();
    if (tg.closest('#add-cancel')) return toggleAdd(false);
    if (tg.closest('#rm-one')) return removeOne(st.servers.find((x) => x.id === st.sel));
    const w = tg.closest('[data-win]'); if (w) send({ cmd: 'win', what: w.dataset.win });
  });
  document.addEventListener('dblclick', (e) => {
    if (st.setup && e.target.closest('#setup')) return;
    if (e.target.closest('tr[data-id]')) return connect();
    if (e.target.closest('.titlebar') && !e.target.closest('nav, .profile, .friends-btn, .win')) send({ cmd: 'win', what: 'max' });
  });
  // The title bar moves the window (the host has no frame of its own).
  document.addEventListener('mousedown', (e) => {
    if (e.button === 0 && e.detail === 1 && e.target.closest('.titlebar') && !e.target.closest('nav, .profile, .friends-btn, .win')) send({ cmd: 'win', what: 'drag' });
  });
  $('#search').addEventListener('input', (e) => { st.q = e.target.value; drawList(); });
  // The quick setup's fields: checked a moment after the typing stops.
  document.addEventListener('input', (e) => {
    const k = st.setup && { 'su-larp': 'larp', 'su-game': 'game', 'su-name': 'name' }[e.target.id];
    if (k) { st.setup[k] = e.target.value; setupCheckSoon(); }
  });
  // Another microphone or speakers, hearing yourself or the gain: the running test follows.
  document.addEventListener('change', (e) => {
    if (e.target && e.target.matches('[data-vg]')) {
      const h = $('#s-graphics_preset');
      if (h) h.value = 'custom';
      document.querySelectorAll('[data-vpreset]').forEach((b) => b.classList.remove('on'));
      const note = $('#vpreset-hint');
      if (note) note.textContent = 'Custom VODKA graphics settings — click Save to apply.';
    }
    if (mac && e.target.id === 's-language') { send({ cmd: 'settings', language: e.target.value }); return; }
    if (e.target.id === 's-version') { st.verPick = e.target.value; st.verConfirm = null; drawVersionRow(); return; }
    if (e.target.id === 'g-voice_mode') {
      const listen = e.target.value === 'listen';
      $('#a-mic')?.setAttribute('aria-disabled', String(listen));
      if (listen && st.micOn) micTest(false);
    }
    if (e.target.id === 'a-monitor') st.monitor = e.target.checked;
    if (st.micOn && (e.target.id === 'a-monitor' || e.target.matches('[data-dev]') || e.target.id === 'g-mic_gain')) micTest(true);
  });
  document.addEventListener('keydown', (e) => {
    if (st.setup) { if (e.key === 'Enter') { e.preventDefault(); suNext(); } return; }
    if ((mac ? e.metaKey : e.ctrlKey) && e.key.toLowerCase() === 'k') { e.preventDefault(); $('#search').focus(); return; }
    if (!$('#directbox').hidden) { if (e.key === 'Enter') direct(); if (e.key === 'Escape') toggleDirect(false); return; }
    if (!$('#resbox').hidden) { if (e.key === 'Escape') closeServerResources(); return; }
    if (!$('#hubbox').hidden) {
      const info = (st.hubInfo || {})[st.hubOpen] || {}, r = st.hub && st.hub.resources.find((x) => x.name === st.hubOpen);
      const n = [r && r.cover, ...(info.screenshots || [])].filter(Boolean).length;
      if (e.key === 'Escape') closeHub();
      else if (n > 1 && (e.key === 'ArrowRight' || e.key === 'ArrowLeft')) { st.hubShot = ((st.hubShot || 0) + (e.key === 'ArrowRight' ? 1 : -1) + n) % n; drawHubBox(); }
      return;
    }
    if (e.key === 'Escape' && !$('#modemenu').hidden) { toggleModes(false); return; }
    if (st.friendsOpen && e.key === 'Escape') { toggleFriendsDrawer(false); return; }
    if (e.target.id === 'friend-add-input') { if (e.key === 'Enter') addFriendFromInput(); return; }
    if (e.target.id === 'new-profile') {
      if (e.key === 'Enter' && e.target.value.trim()) { send({ cmd: 'profile', name: e.target.value.trim() }); $('#profiles').hidden = true; }
      if (e.key === 'Escape') $('#profiles').hidden = true;
      return;
    }
    if (e.target.id === 'h-addres' && e.key === 'Enter') {
      const n = e.target.value.trim();
      if (n && !st.hf.ensure.includes(n)) { st.hf.ensure.push(n); drawEnsure(); $('#h-addres').focus(); }
      return;
    }
    if (e.target.closest && e.target.closest('#addsrv')) { if (e.key === 'Enter') addServer(); if (e.key === 'Escape') toggleAdd(false); return; }
    if (e.target.id === 'join-pw') { if (e.key === 'Enter') connect(); return; }
    if (st.view === 'settings' || st.view === 'host') return;
    // Remove all waits for its button: Escape cancels, nothing else does anything meanwhile.
    if (st.confirm) { if (e.key === 'Escape') { st.confirm = null; drawConfirm(); } return; }
    if (e.key === 'Delete' && e.target.tagName !== 'INPUT') { const s = st.servers.find((x) => x.id === st.sel); if (s && removable(s)) removeOne(s); return; }
    if (e.key === 'Enter') return connect();
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      const v = visible(); const i = v.findIndex((s) => s.id === st.sel);
      const n = v[Math.min(v.length - 1, Math.max(0, i + (e.key === 'ArrowDown' ? 1 : -1)))];
      if (n) { st.sel = n.id; drawList(); e.preventDefault(); }
    }
  });

  document.addEventListener('change', (event) => {
    if (mac && event.target.id === 's-mac-display') {
      return send({ cmd: 'mac_display', value: event.target.value });
    }
    if (mac && event.target.id === 's-mac-fps') {
      return send({ cmd: 'mac_fps', value: event.target.value });
    }
    if (mac && event.target.id === 's-mac-client-source') {
      return send({ cmd: 'mac_client_source', source: event.target.value });
    }
    if (mac && event.target.id === 's-mac-upscale') {
      st.info.macMetalFX = event.target.value === 'metalfx';
      send({ cmd: 'mac_metal_fx', enabled: st.info.macMetalFX });
    }
    if (mac && event.target.id === 's-mac-base-save') {
      st.info.macBaseSave = event.target.value === 'base';
      send({ cmd: 'mac_base_save', enabled: st.info.macBaseSave });
    }
  });

  window.vimp = {
    state(e) {
      st.info = e; st.servers = hide(e.servers || []);
      if (mac) st.session = e.session || null;
      // Another language picked (Settings, or config.ini by hand): everything is drawn again in it.
      const lang = (e.settings || {}).language || '';
      if (lang !== I18N.pref) {
        try { localStorage.setItem('vimp.lang', lang); } catch (_) { /* no storage */ }
        loadLang(lang).then(() => { drawFooter(); drawUpdate(); if (st.setup) drawSetup(); showView(st.view); });
      }
      if (st.refreshing) doneRefresh();
      // News turned on or off in Settings: ask again (the host answers off, or fetches them).
      const newsSet = (e.settings || {}).news || 'on';
      if (st.newsSet && st.newsSet !== newsSet) send({ cmd: 'news', force: false });
      st.newsSet = newsSet;
      pickSource(); st.got = true;
      // A server just added: select it, so its details (and Remove) show.
      if (st.added) { const s = st.servers.find((x) => x.manual === st.added); if (s) { st.sel = s.id; st.added = null; } }
      drawFooter();
      // First run: the quick setup, once per window (Skip leaves it for good).
      if (e.setup && !st.setupSeen && !st.setup) openSetup(false);
      document.querySelector('#nav a[data-view="host"]').classList.toggle('live-on', !!(e.hosting && e.hosting.running));
      if (st.view === 'host' && st.hf) {
        // What the folder holds may have changed (saved, or resources added by hand).
        const h = e.host || {};
        if (($('#h-res') || {}).value === (h.resources || '')) { st.hf.available = h.available || []; st.hf.resdir = h.resdir; drawEnsure(); }
        st.hf.path = h.path;
        const btn = document.querySelector('#h-start span'); if (btn) btn.textContent = t(e.hosting && e.hosting.running ? 'host.restart' : 'host.start');
        drawHostStatus();
      } else if (st.view === 'settings' && mac) drawSettings();
      else if (st.view === 'settings') drawDiscordLink();
      else drawList();
      checkQueueProgress();
      updateFriendsBadge();
      if (st.friendsOpen) drawFriendsDrawer();
      findLink();
    },
    vodkaHealth(h) {
      st.vodkaHealth = h || { error: 'Health check unavailable' };
      drawVodkaHealth();
    },
    vodkaMods(m) {
      st.vodkaMods = m || { ok: false, error: 'Mod list unavailable', mods: [] };
      drawVodkaMods();
    },
    link(l) {
      send({ cmd: 'link_seen' });
      if (!l || !l.addr) return;
      st.link = { addr: String(l.addr), at: Date.now() };
      if (st.got) findLink();
      setTimeout(findLink, 10500);
    },
    audio(a) {
      st.audio = a;
      if (st.view !== 'settings' || !(st.info.settings || {}).ingame) return;
      // Fill the two lists in place: the rest of the form may hold changes not saved yet.
      const g = { ...st.info.settings.ingame };
      ['voice_input_device', 'voice_output_device'].forEach((k) => { const el = $(`#g-${k}`); if (el) g[k] = el.value; });
      const tmp = document.createElement('div');
      tmp.innerHTML = audioRows(g);
      ['voice_input_device', 'voice_output_device'].forEach((k) => { const el = $(`#g-${k}`), nu = tmp.querySelector(`#g-${k}`); if (el && nu) el.replaceWith(nu); });
    },
    level(x) {
      if (x < 0) { st.micOn = false; const b = $('#a-mic'); if (b) { b.textContent = t('audio.test'); b.classList.remove('on'); } return drawLevel(0); }
      drawLevel(x);
    },
    setupCheck(c) {
      const s = st.setup;
      if (!s || c.seq !== s.seq) return;
      s.check = c; s.pending = false;
      drawSetupLive();
    },
    setupFound(list) {
      const s = st.setup; if (!s) return;
      s.scanning = false;
      s.found = list || [];
      if (!s.larp.trim() && s.found.length) {
        s.larp = s.found[0].root;
        const v = $('#fr-vodka'); if (v) v.value = s.larp;
        setupCheck();
      }
      drawSetupLive();
    },
    picked(p) {
      if (st.setup && (p.what === 'larp' || p.what === 'game')) {
        st.setup[p.what] = p.path;
        st.setup.scanning = false;
        const i = p.what === 'larp' ? ($('#fr-vodka') || $('#su-larp')) : $('#su-game');
        if (i) i.value = p.path;
        setupCheck(); drawSetupLive(); return;
      }
      if (p.what === 'resources') { const i = $('#h-res'); if (i) { i.value = p.path; st.hf.resources = p.path; } return; }
      const i = $(`#s-${p.what}`); if (i) i.value = p.path;
    },
    // The game Connect started: { stage: starting|ingame|running, addr, name }, or null once it is gone.
    session(x) {
      st.session = x && x.stage ? x : null;
      drawDetail(); drawFooter();
    },
    join(j) {
      if (!st.join) return;
      if (j.active === false) return endJoin();
      // The host says how far it really is (the resources it downloads first): the made-up steps stop.
      clearInterval(st.joinTick);
      st.joinTick = null;
      if (j.step) { st.join.step = j.step; st.join.phase = null; }
      if (j.sub) st.join.sub = j.sub;
      if (j.progress != null) st.join.progress = j.progress;
      if (j.log && j.log.length) st.join.log = j.log.slice(-14);
      drawJoin();
    },
    notice(n) {
      // A notice with a key is worded by the page, in the player's language; the host's English text is the fallback.
      const worded = !!n.key && (mac || n.key in I18N.en);
      if (worded) n = { ...n, text: t(n.key, n.vars) };
      if (st.join) {
        if (n.kind === 'bad') return endJoin(n.text, worded && !mac);
        if (n.kind === 'ok' && /game|starting/i.test(n.text || '')) {
          st.join.progress = Math.max(st.join.progress || 0, 0.94);
          st.join.log = [...(st.join.log || []), n.text];
          drawJoin();
        }
      }
      const el = document.createElement('div');
      el.className = `toast ${n.kind || 'info'}`; el.textContent = n.text;
      $('#toasts').appendChild(el);
      setTimeout(() => { el.classList.add('gone'); setTimeout(() => el.remove(), 450); }, n.kind === 'bad' ? 9000 : 5000);
    },
    update(u) {
      const was = st.update && st.update.status;
      st.update = u;
      if (u.status === 'available' && was !== 'available' && was !== 'checking') st.updHidden = false;
      drawFooter(); drawUpdate();
      const n = $('#upd-note'); if (n) n.textContent = updNote();
      const h = $('#upd-health');
      if (h) { h.textContent = updateHealthNote(); h.hidden = !h.textContent; }
      // config.ini changed under the form (a version picked: channel, or auto -> notify for a pin): Settings
      // follows, so Save does not write the old values back. Only what changed there, not what is being edited.
      const had = st.updCfg; st.updCfg = { mode: u.mode, channel: u.channel };
      if (had) [['mode', 'auto_update'], ['channel', 'update_channel']].forEach(([k, id]) => {
        const el = $(`#s-${id}`);
        if (u[k] && had[k] !== u[k] && el) el.value = u[k];
        if (u[k] && st.info.settings) st.info.settings[id] = u[k];
      });
    },
    versions(v) {
      st.versions = v;
      drawVersionRow();
      if (st.view !== 'settings' && st.view !== 'host') drawDetail();
    },
    hub(d) {
      st.hub = d;
      if (!d.busy) st.hubJob = null;
      const r = $('#hub-refresh'); if (r) r.classList.remove('busy');
      if (st.view === 'resources') drawHubGrid();
      if (st.hubOpen) drawHubBox();
    },
    hubJob(j) { st.hubJob = j.busy ? j : null; if (st.view === 'resources') drawHubGrid(); if (st.hubOpen) drawHubBox(); },
    hubInfo(i) {
      st.hubInfo = st.hubInfo || {};
      st.hubInfo[i.name] = i;
      if (st.hubOpen === i.name) drawHubBox();
    },
    news(d) {
      st.news = d;
      const r = $('#news-refresh'); if (r) r.classList.remove('busy');
      if (d.off && st.view === 'news') return showView('all');
      // Open on the tab: what just came is new there, and read.
      if (st.view === 'news') { unread().forEach((i) => st.newsFresh.add(i.id)); markRead([...st.newsFresh]); drawNews(); }
      drawNewsBadge(); drawNewsBar();
    },
    server(s) { const i = st.servers.findIndex((x) => x.id === s.id); if (i < 0) st.servers.push(s); else Object.assign(st.servers[i], s); drawList(); },
  };

  // The texts first (the language last used: config.ini's arrives with the first state), then the host.
  let lastLang = null;
  try { lastLang = localStorage.getItem('vimp.lang'); } catch (_) { /* no storage */ }
  // Opened in a browser: ?lang=es shows the page in that language.
  if (!webview && !window.ipc) lastLang = new URLSearchParams(location.search).get('lang') || '';
  loadLang(lastLang).then(() => {
  if (webview) webview.addEventListener('message', (e) => { const m = e.data; if (m && window.vimp[m.fn]) window.vimp[m.fn](m.arg); });
  if (webview || mac) send({ cmd: 'ready' });
  else {
    // Sample data, and a pretend host that keeps it (opened in a browser, for design work).
    window.vimp.update({ status: 'available', current: '0.2.8-beta.5', latest: '0.2.8-beta.6', mode: 'auto', channel: 'beta', pin: null, beta: true,
      page: 'https://github.com/VI-MP/VI-MP/releases/tag/v0.2.8-beta.6',
      notes: "## What's new\n- Updates itself from GitHub\n- Voice: mic test in Settings\n- Fixes for the server list" });
    window.vimp.audio({ inputs: [{ id: 'mic-1', name: 'Headset Microphone (Arctis 7 Chat)', default: true }, { id: 'mic-2', name: 'Microphone (Realtek(R) Audio)' }],
      outputs: [{ id: 'spk-1', name: 'Speakers (Realtek(R) Audio)', default: true }, { id: 'spk-2', name: 'Headphones (Arctis 7 Game)' }] });
    sampleState();
    // ?sample=pinned: a version picked to stay on, with a newer one out.
    const qs = new URLSearchParams(location.search);
    if (qs.get('noupd') === '1') { st.updHidden = true; drawUpdate(); }
    const initView = qs.get('view');
    if (initView && ['all', 'host', 'resources', 'news', 'settings'].includes(initView) && !st._initViewDone) {
      st._initViewDone = true;
      showView(initView);
      if (qs.get('scroll') === 'graphics') {
        requestAnimationFrame(() => { const g = $('#s-graphics-card'); if (g) g.scrollIntoView({ block: 'start' }); });
      }
    }
    if (qs.get('setup') === '1') {
      st.setupSeen = true;
      st.setup = {
        step: 0, manual: false,
        larp: 'C:\\Games\\VODKA\\vodka-win64',
        game: '',
        name: 'Raul',
        check: {
          layer: { ok: true, root: 'C:\\Games\\VODKA\\vodka-win64', build: 'VODKA · vodka-win64', label: 'VODKA', text: 'VODKA · vodka-win64' },
          name: { ok: true, value: 'Raul' }
        },
        seq: 999, pending: false, scanning: false,
        found: [{ family: 'vodka', label: 'VODKA · vodka-win64', root: 'C:\\Games\\VODKA\\vodka-win64', exe: 'vodka.exe' }]
      };
      drawSetup();
    }
        if (new URLSearchParams(location.search).get('sample') === 'pinned') {
      st.sample.current = '0.2.6';
      window.vimp.update({ status: 'pinned', current: '0.2.6', latest: '0.2.7', mode: 'notify', channel: 'stable', pin: '0.2.6', beta: false, page: '', notes: '' });
      sampleState();
    }
  }
  // VI:MP's news: now, then every 30 minutes (the host keeps them 15).
  send({ cmd: 'news', force: false });
  setInterval(() => send({ cmd: 'news', force: false }), 30 * 60 * 1000);
  });

  // ---- sample data (no host) ----
  // ?sample=empty: nothing at all; ?sample=offline: the masterlist does not answer.
  function sampleData() {
    const kind = new URLSearchParams(location.search).get('sample') || '';
    const pub = (x) => ({ public: true, from: 'public', ...x });
    const servers = kind === 'empty' ? [] : [
      // (the sample's icons: drawn here; a real one is the server's PNG)
      { id: 'home', name: 'Home', addr: '192.168.1.10:7788', sub: '192.168.1.10:7788 · local network', mode: 'free', players: 3, slots: 32, ping: 2, fav: true, recent: true, lan: true, from: 'fav' },
      pub({ id: 'stable', official: true, featured: true, verified: true, region: 'US', icon: sampleIcon('#8b5cf6', 'VM'), version: '0.2.8-beta.5', name: 'ViceM Public Server #1 (Stable)', addr: '201.188.198.177:7788', sub: '201.188.198.177:7788 · internet', mode: 'free', players: 14, slots: 32, ping: 42, description: 'Official ViceM freeroam & RP showcase running the ViceM Starter Pack (Garage, Jobs, iPhone RP & Web Admin).', resources: ['vicem-loading', 'vicem-core', 'vicem-garage', 'vicem-jobs', 'vicem-phone', 'vicem-admin'], who: [{ name: 'Raul', ping: 19 }, { name: 'Kova', ping: 34 }] }),
      pub({ id: 'drift-full', verified: true, region: 'DE', icon: sampleIcon('#ec4899', 'VD'), version: '0.2.8-beta.5', name: 'Vice City Midnight Drift', addr: '198.51.100.42:7788', sub: '198.51.100.42:7788 · internet', mode: 'races', language: 'English', players: 32, slots: 32, ping: 29, description: 'Neon street circuits & touge battles across Ocean Drive. Full right now — use Smart Queue to auto-join!', resources: ['vicem-loading', 'vicem-jobs', 'speedometer'] }),
      pub({ id: 'leonida', region: 'GB', icon: sampleIcon('#27d3c3', 'LR'), banner: 'sample', photo: sampleBanner('#1b2a6b', '#ff4fa3'), version: '0.2.8-beta.5', name: 'Leonida Roleplay', addr: '203.0.113.7:7788', sub: '203.0.113.7:7788 · internet', mode: 'rp', language: 'English', players: 48, slots: 64, ping: 38, fav: true, recent: true, from: 'fav',
        description: 'Roleplay across all of Leonida. Proximity voice, radio and phone. Bring your character or make one when you arrive.',
        resources: ['pma-voice', 'chat', 'spawnmanager', 'economy', 'jobs', ...Array(18).fill('x')],
        who: [{ name: 'Lucia', ping: 12 }, { name: 'Mateo', ping: 44 }, { name: 'Sofia', ping: 31 }, { name: 'Tomas R.', ping: 58 }, { name: 'Vale', ping: 27 }] }),
      { id: 'friend', name: "Lucia's server", addr: 'play.example.com:7788', sub: 'play.example.com:7788 · internet', mode: 'free', players: 2, slots: 32, ping: 74, manual: 'play.example.com:7788', from: 'manual' },
      { id: 'm2', name: '198.51.100.40:7788', addr: '198.51.100.40:7788', sub: '198.51.100.40:7788 · internet', mode: 'free', players: 0, slots: 0, ping: null, manual: '198.51.100.40:7788', from: 'manual' },
      { id: 'm3', name: 'Garage (Nico)', addr: '198.51.100.77:7790', sub: '198.51.100.77:7790 · internet', mode: 'free', players: 0, slots: 0, ping: null, manual: '198.51.100.77:7790', from: 'manual', fav: true },
      pub({ id: 'ocean', region: 'BR', banner: 'sample', photo: sampleBanner('#0f5f6b', '#ffb36b'), version: '0.2.7', name: 'Ocean Beach Freeroam', addr: '203.0.113.9:7788', sub: 'no police · free cars · events every hour', mode: 'free', players: 31, slots: 48, ping: 61, manual: '203.0.113.9:7788' }),
      pub({ id: 'drag', region: 'DE', banner: 'sample', photo: sampleBanner('#3a1450', '#ff9a4d'), icon: sampleIcon('#ff9a4d', 'DC'), name: 'Port Gellhorn Drag Club', addr: '203.0.113.3:7788', sub: 'quarter-mile races · leaderboard', mode: 'races', players: 16, slots: 16, ping: 112, locked: true }),
      pub({ id: 'grass', icon: sampleIcon('#7a5cff', 'GS'), version: '0.2.8-beta.7', name: 'Grassrivers Survival', addr: '198.51.100.2:7788', sub: 'swamp · survival', mode: 'Survival', players: 22, slots: 40, ping: 148 }),
      pub({ id: 'nights', name: 'Vice City Nights', addr: '198.51.100.1:7788', sub: 'serious roleplay · waiting list', mode: 'rp', players: 20, slots: 64, ping: 203 }),
      { id: 'local', name: 'Test server', addr: '127.0.0.1:7799', sub: '127.0.0.1:7799 · this PC', mode: 'free', players: 3, slots: 8, ping: 0, recent: true, local: true, from: 'scan' },
      pub({ id: 'keys', name: 'Keys Cruisers', addr: '198.51.100.22:7788', sub: 'no answer since yesterday', mode: 'free', players: 0, slots: 32, ping: null, fav: true, from: 'fav' }),
      { id: 'old', name: '198.51.100.90:7788', addr: '198.51.100.90:7788', sub: '198.51.100.90:7788 · internet', mode: 'free', players: 0, slots: 0, ping: null, recent: true, from: 'recent' },
    ];
    const publicList = kind === 'offline' ? { open: true, tried: true, count: 0, error: 'Could not resolve host: vicem-masterlist.onrender.com' } : { open: true, tried: true, count: servers.filter((x) => x.public).length, error: null };
    if (kind === 'offline') servers.forEach((x) => { x.public = false; });
    return { servers, publicList, current: '0.2.8-beta.5' };
  }
  function sampleState() {
    if (!st.sample) st.sample = sampleData();
    const d = st.sample;
    // ?setup: a first run, with the quick setup.
    if (st.sampleSetup == null) st.sampleSetup = new URLSearchParams(location.search).has('setup');
    window.vimp.state({ profile: 'Alex', setup: st.sampleSetup, settings: { language: st.sampleLang ?? I18N.pref, name: 'Alex', update_channel: (st.update || {}).channel || 'stable', graphics_preset: 'balanced', vodka_resolution: '1920x1080', vodka_vsync: 'off', vodka_allow_tearing: 'on', vodka_mfg_unlocker: '', vodka_upscaler: '', vodka_show_console: 'off', ingame: { debug: '0', tag_range: '150', ui_scale: '1', voice: '1', voice_mode: 'ptt', voice_volume: '1', mic_gain: '1', voice_input_device: 'mic-2', voice_output_device: '', trace: '', trace_level: 'info', trace_snapshot_hz: '', trace_legacy_log: '1', trace_csv: '', car_copies_max: '96', stand_heading_deg: '6', jump_turn_pause_ms: '300', order_budget: '16', jump_vz_air: '1.2', duck_drop_m: '0.28', chat_lines: '7', chat_lines_typing: '12', chat_key: 'Enter', players_key: 'F3', voice_key: 'N', menu_key: 'F2', console_key: 'F8', debug_key: 'F11', scoreboard_key: 'F4', map_key: 'DOWN', big_map_key: 'none', weapon_pickup_key: 'E', weapon_drop_key: 'none', passenger_key: 'G', point_key: 'K'} },
      // ?client=missing (or other, changed, absent): the footer's word for the client.
      ...((c) => (c ? { game: 'vodka · vodka-release', client: `vimp.asi ${c === 'missing' ? 'missing, installs on Connect' : c}`, vicehook: c === 'missing' ? 'missing, installs on Connect' : 'ready', clientParts: [{ name: 'ViceHook', state: c === 'missing' ? 'missing' : 'ready' }, { name: 'vimp.asi', state: c }] }
        : { game: 'larp 1.3.0 · GTA VI 1.0.2.1', client: 'vimp.asi ready', vicehook: 'ready', clientParts: [{ name: 'ViceHook', state: 'ready' }, { name: 'vimp.asi', state: 'ready' }] }))(new URLSearchParams(location.search).get('client')),
      host: { name: "Alex's server", port: 7788, lan: false, max: 32, password: '', spawn: '-2283.9,-5936.5,2.9,0', defaultSpawn: '-2283.9,-5936.5,2.9,0', resources: '',
        ensure: ['chat', 'hello'], convars: [['game_mode', 'freeroam']], path: 'C:\\Users\\alex\\AppData\\Roaming\\ViMP\\server\\server.cfg', saved: true,
        resdir: 'C:\\Users\\alex\\AppData\\Roaming\\ViMP\\server\\resources', available: ['chat', 'hello', 'pma-voice', 'spawnmanager'],
        tickHz: 20, range: 300, advanced: { tickHz: [10, 20, 30], range: [50, 300, 1000] } },
      hosting: null, publicList: d.publicList, clientVersion: d.current,
      servers: d.servers.map((x) => ({ ...x, otherVersion: !!x.version && !sameVer(x.version, d.current) })).filter((x) => x.fav || x.manual || x.public || x.recent || x.local || x.lan) });
  }
  // GitHub's releases, as the host would list them (?sample=noversions: GitHub does not answer).
  function sampleVersions() {
    const d = st.sample, u = st.update || {};
    const head = { current: d.current, channel: u.channel || 'stable', pin: u.pin || null, dev: false };
    if (new URLSearchParams(location.search).get('sample') === 'noversions') return { ...head, list: [], error: 'GitHub said too many checks from this network; try again in an hour' };
    const list = [6, 5, 4, 3, 2, 1].map((n) => ({ v: `0.2.8-beta.${n}`, beta: true, date: '2026-12-12' }))
      .concat([{ v: '0.2.7', beta: false, date: '2026-12-12' }], [10, 9, 8, 7].map((n) => ({ v: `0.2.7-beta.${n}`, beta: true, date: '2026-12-12' })),
        [{ v: '0.2.6', beta: false, date: '2026-12-11' }, { v: '0.2.5', beta: false, date: '2026-12-11' }, { v: '0.2.4', beta: false, date: '2026-12-10' }]);
    return { ...head, stable: '0.2.7', staging: '0.2.8-beta.6', list };
  }
  // A pretend switch: download, restart, and the new version's state.
  function sampleSwitch(to) {
    const d = st.sample, v = verOf(to) || to, u = st.update || {};
    const channel = to === 'staging' ? 'beta' : to === 'stable' ? 'stable' : u.channel, pin = to === 'stable' || to === 'staging' ? null : v;
    const done = () => {
      d.current = v;
      window.vimp.update({ status: 'current', current: v, mode: pin ? 'notify' : 'auto', channel, pin });
      window.vimp.versions(sampleVersions()); sampleState();
    };
    if (sameVer(v, d.current)) { window.vimp.notice({ kind: 'ok', text: `You have ViceM ${v} already.` }); return setTimeout(done, 100); }
    window.vimp.notice({ kind: 'info', text: `Switching to ViceM ${v}...` });
    let p = 0;
    const tick = () => {
      p = Math.min(1, p + 0.25);
      window.vimp.update({ ...u, status: p < 1 ? 'downloading' : 'restarting', latest: v, progress: p, beta: /-/.test(v) });
      if (p < 1) setTimeout(tick, 300); else setTimeout(done, 700);
    };
    tick();
  }
  // The quick setup on sample data: a folder is the build its name says (larp, vodka, raptor, victory, darner);
  // VODKA knows the game, the others need it picked.
  function sampleSetup(m) {
    const later = (f) => setTimeout(f, 180);
    if (m.cmd === 'setup_scan') {
      later(() => window.vimp.setupFound([{ family: 'larp', build: 'VODKA', label: 'VODKA · VODKA', root: 'C:\\Games\\VODKA', exe: 'C:\\Games\\VODKA\\vodka.exe' }]));
    } else if (m.cmd === 'browse' && (m.what === 'larp' || m.what === 'game')) {
      const path = m.what === 'game' ? 'D:\\XboxGames\\GTA VI\\Content\\game_scarlett_master.exe'
        : 'C:\\Larp';
      later(() => window.vimp.picked({ what: m.what, path }));
    } else if (m.cmd === 'setup_check') {
      const p = m.larp.trim(), names = { larp: 'larp', victory: 'VIctory', darner: 'Darner' };
      const fam = /vodka|larp|minixs/i.test(p) ? 'larp' : /raptor|victory/i.test(p) ? 'victory' : /darner/i.test(p) ? 'darner' : null;
      let layer;
      if (!p) layer = { ok: false, text: 'No folder yet.', other: null };
      else if (!fam) layer = { ok: false, text: `${p} is not a game folder ViceM knows: no bin\\larp.exe, vodka.exe, bin\\darner.exe or victory.exe`, other: null };
      else {
        const exe = fam === 'victory' ? 'victory.exe' : fam === 'darner' ? 'bin\\darner.exe' : /vodka/i.test(p) ? 'vodka.exe' : 'bin\\larp.exe';
        const build = /vodka/i.test(p) ? 'VODKA' : /raptor/i.test(p) ? 'VIctory Raptor' : names[fam];
        layer = { ok: true, text: `${build} found: ${p}\\${exe}`, family: fam, build, label: `${build} · ${p.split('\\').pop()}`, root: p, mods: `${p}\\mods` };
      }
      const first = { ok: false, text: 'Pick the game folder first.' };
      const game = !layer.ok ? first : m.game.trim() ? (/\.exe$/i.test(m.game) ? { ok: true, text: 'game_scarlett_master.exe picked.', path: m.game.trim(), auto: false } : { ok: false, text: `${m.game} is not a file.` })
        : /vodka/i.test(p) ? { ok: true, text: 'Found by itself: D:\\XboxGames\\GTA VI\\Content\\game_scarlett_master.exe', path: 'D:\\XboxGames\\GTA VI\\Content\\game_scarlett_master.exe', auto: true }
        : { ok: false, text: `${names[fam]} does not say where the game is: pick game_scarlett_master.exe.` };
      const client = layer.ok ? { ok: true, text: `ViceHook.dll, vimp.asi: ViceM puts them in ${layer.mods} when you connect.` } : first;
      const n = m.name.replace(/[=[\];#"]/g, '').trim().slice(0, 24);
      const name = !n ? { ok: false, text: 'Type a name: up to 24 letters and numbers.' } : { ok: true, text: `The others see ${n} over your head and in the player list.`, value: n };
      later(() => window.vimp.setupCheck({ seq: m.seq, layer, game, client, name }));
    } else if (m.cmd === 'setup_done' || (m.cmd === 'settings' && m.setup)) {
      st.sampleSetup = false;
      if (m.setup) later(() => window.vimp.notice({ kind: 'ok', text: 'All set. Pick a server and press Connect.' }));
    } else return false;
    return true;
  }
  // Resources, on sample data: a pretend hub.
  function sampleHub(m) {
    if (!m.cmd.startsWith('hub')) return false;
    if (!st.sampleHub) {
      const r = (x) => ({ personal: false, official: false, downloads: 0, tags: [], dependencies: [], minVimp: '', installed: null, own: false, ensured: false, size: 120000, ...x });
      st.sampleHub = { base: 'https://resources.vimp.app', tried: true, error: null, busy: false, current: '0.2.9-beta.6', resdir: 'C:\\Users\\you\\AppData\\Roaming\\ViMP\\server\\resources', personal: 'C:\\Users\\you\\AppData\\Roaming\\ViMP\\personal', resources: [
        r({ name: 'vimp-speedometer', title: 'Speedometer', kind: 'server', summary: 'A sports car speedometer: speed, revs, gear and the car\'s health, bottom right.', official: true, downloads: 412, tags: ['hud'], version: '1.0.5', installed: '1.0.2', ensured: true, cover: '/media/vimp-speedometer/1.0.5/cover.webp' }),
        r({ name: 'oxmysql', title: 'oxmysql', kind: 'server', summary: 'oxmysql\'s API over VI:MP\'s built-in database: ESX and QBCore resources save without a MySQL server.', official: true, downloads: 380, tags: ['database'], version: '2.0.0-vimp', installed: '2.0.0-vimp', ensured: true }),
        r({ name: 'vimp-trainer', title: 'Trainer', kind: 'server', summary: 'Spawn cars, change the weather and the time, teleport: for your own test server.', official: true, downloads: 290, version: '1.1.0' }),
        r({ name: 'car-dealer', title: 'Car Dealer', kind: 'server', summary: 'Buy and sell cars at Vice City\'s dealerships, saved in the database.', downloads: 57, tags: ['economy'], version: '0.4.1', dependencies: ['oxmysql'] }),
        r({ name: 'neon-hud', title: 'Neon HUD', kind: 'page', personal: true, summary: 'A neon pink overlay for your speed and health. Only you see it.', downloads: 33, tags: ['hud'], version: '0.1.0' }),
        r({ name: 'sunset-theme', title: 'Sunset', kind: 'theme', personal: true, summary: 'Warm orange colours for VI:MP\'s chat and lists.', downloads: 12, version: '1.0.0', minVimp: '0.3.0' }),
        r({ name: 'chat', title: 'Chat', kind: 'server', summary: 'The classic chat with commands.', downloads: 5, version: '1.0.0', own: true }),
      ] };
    }
    const h = st.sampleHub;
    const find = (n) => h.resources.find((x) => x.name === n);
    if (m.cmd === 'hub') setTimeout(() => window.vimp.hub(h), 300);
    else if (m.cmd === 'hub_info') {
      const x = find(m.name) || {};
      setTimeout(() => window.vimp.hubInfo({ name: m.name, error: null, cover: x.cover || '', homepage: '',
        screenshots: m.name === 'vimp-speedometer' ? ['/media/vimp-speedometer/1.0.5/shot-1.webp'] : [],
        readme: `# ${x.title}\n\n[English](#english) · [Español](#español)\n\n## English\n\n${x.summary}\n\n**Install**\n\n\`\`\`cfg\nensure ${m.name}\n\`\`\`\n\n- Works with \`oxmysql\`\n- Set it in *server.cfg*\n\n## Español\n\nEn español: ${x.summary}\n\n- Funciona con \`oxmysql\`\n\n## License\n\nMIT` }), 400);
    }
    else if (m.cmd === 'hub_install') {
      const x = find(m.name); if (!x) return true;
      h.busy = true; window.vimp.hubJob({ name: m.name, text: `Installing ${x.title} ${x.version}…`, busy: true });
      setTimeout(() => {
        (x.dependencies || []).forEach((n) => { const dep = find(n); if (dep && !dep.installed) { dep.installed = dep.version; dep.ensured = true; } });
        x.installed = x.version; if (!x.personal) x.ensured = true; h.busy = false;
        window.vimp.notice({ kind: 'ok', text: `Installed ${x.name} ${x.version}.${x.personal ? ' Only you see it.' : ' Added to your server\'s start list (Host server).'}` });
        window.vimp.hub(h);
      }, 1200);
    } else if (m.cmd === 'hub_remove') { const x = find(m.name); if (x) { x.installed = null; x.ensured = false; } window.vimp.notice({ kind: 'ok', text: `${m.name} taken away. It is kept in hub-backups.` }); window.vimp.hub(h); }
    else if (m.cmd === 'hub_open') window.open(`${h.base}${m.name ? `/#/r/${m.name}` : ''}`, '_blank', 'noopener');
    return true;
  }
  // ?sample=nonews: no items; ?sample=newsoff: turned off in Settings.
  function sampleNews(m) {
    if (!m.cmd.startsWith('news')) return false;
    const q = new URLSearchParams(location.search).get('sample');
    const items = q === 'nonews' ? [] : [
      { id: 'maintenance-12-20', date: '2026-12-15', until: '2099-01-01', kind: 'maintenance', pinned: true, link: true,
        title: { en: 'Official servers down on Saturday from 10:00 to 12:00 (UTC)', es: 'Servidores oficiales caídos el sábado de 10:00 a 12:00 (UTC)' },
        text: { en: 'We are moving them to a new machine. Your progress is kept.', es: 'Los pasamos a una máquina nueva. Tu progreso se mantiene.' } },
      { id: 'launcher-news', date: '2026-12-14', kind: 'release', pinned: false, link: true,
        title: { en: 'ViceM 0.3.1: news in the launcher', es: 'ViceM 0.3.1: novedades en el launcher' },
        text: { en: 'This tab shows what is new: releases, events and maintenance.\nTurn it off in Settings > Updates.', es: 'Esta pestaña muestra lo nuevo: versiones, eventos y mantenimientos.\nApágala en Ajustes > Actualizaciones.' } },
      { id: 'race-night', date: '2026-12-10', kind: 'event', pinned: false, link: false,
        title: { en: 'Race night on the official server', es: 'Noche de carreras en el servidor oficial' },
        text: { en: 'Friday 21:00 UTC, Port Gellhorn. Bring a fast car.', es: 'Viernes 21:00 UTC, Port Gellhorn. Trae un auto rápido.' } },
      { id: 'welcome', date: '2026-12-01', kind: 'info', pinned: false, link: false, title: { en: 'Welcome to ViceM' }, text: { en: 'Community multiplayer for GTA VI.' } },
    ];
    if (m.cmd === 'news') setTimeout(() => window.vimp.news(q === 'newsoff' ? { off: true, tried: false, error: null, items: [] } : { off: false, tried: true, error: null, items }), 300);
    else if (m.cmd === 'news_open') window.open('https://vimp.app', '_blank', 'noopener');
    return true;
  }
  // What the host would do with a message, on the sample data.
  function sample(m) {
    // Connect in the browser: the join panel, then a game that "starts" for three seconds (the .exe opening) and is "in" until 22.6 s.
    if (m.cmd === 'play' || m.cmd === 'direct') {
      const x = st.sample && st.sample.servers.find((v) => v.id === m.id);
      const sess = { addr: x ? x.addr : m.addr || m.id, name: m.serverName || (x && x.name) || m.addr };
      setTimeout(() => { window.vimp.join({ active: false }); window.vimp.session({ ...sess, stage: 'starting' }); }, 2600);
      setTimeout(() => { window.vimp.session({ ...sess, stage: 'ingame' }); }, 5600);
      setTimeout(() => window.vimp.session(null), 22600);
      return;
    }
    console.log('to host:', m);
    if (m.cmd === 'open') { const l = LINKS.find((x) => x[0] === m.link); if (l) window.open(`https://${l[2]}`, '_blank', 'noopener'); return; }
    if (sampleSetup(m)) return;
    if (sampleHub(m)) return;
    if (sampleNews(m)) return;
    const d = st.sample; if (!d) return;
    if (m.cmd === 'settings' && m.language != null) { st.sampleLang = m.language; sampleState(); }
    if (m.cmd === 'vodka_health') {
      setTimeout(() => window.vimp.vodkaHealth({
        ok: true, root: 'C:\\Games\\VODKA', vodka_exe: true, exe_path: 'C:\\Games\\VODKA\\vodka.exe',
        mods_dir: true, mods_count: 3, vodka_data: true, data_path: '%APPDATA%\\app.skuza.vodka\\data',
        launcher_config: true, local_version: 'v0.9.4', latest_version: 'v0.9.4', update_available: false, error: null,
      }), 220);
      return;
    }
    if (m.cmd === 'vodka_mods_list') {
      if (!st.sampleMods) {
        st.sampleMods = [
          { name: 'ViceCity-EngineSounds.asi', kind: 'file', enabled: true, size_bytes: 4404019 },
          { name: 'Miami-ReShade-Spatial', kind: 'folder', enabled: true, size_bytes: 19503513 },
          { name: 'HD-Roads-4K', kind: 'folder', enabled: false, size_bytes: 67108864 },
        ];
      }
      setTimeout(() => window.vimp.vodkaMods({ ok: true, mods_dir: 'C:\\Games\\VODKA\\mods', mods: st.sampleMods.map((x) => ({ ...x })), error: null }), 160);
      return;
    }
    if (m.cmd === 'vodka_mods_toggle') {
      if (st.sampleMods) {
        const hit = st.sampleMods.find((x) => x.name === m.name);
        if (hit) hit.enabled = !hit.enabled;
        window.vimp.vodkaMods({ ok: true, mods_dir: 'C:\\Games\\VODKA\\mods', mods: st.sampleMods.map((x) => ({ ...x })), error: null });
      }
      return;
    }
    if (m.cmd === 'vodka_mods_open_folder') {
      window.vimp.notice({ kind: 'info', text: 'Opens C:\\Games\\VODKA\\mods in Explorer on Windows.' });
      return;
    }
    if (m.cmd === 'versions') { setTimeout(() => window.vimp.versions(sampleVersions()), 500); return; }
    if (m.cmd === 'version_use') return sampleSwitch(m.to);
    // Resume updates: the pin goes, and with auto the newest of the channel installs.
    if (m.cmd === 'update_resume') {
      window.vimp.notice({ kind: 'ok', text: `ViceM ${d.current} is no longer pinned: updates are back on.` });
      window.vimp.update({ ...st.update, pin: null, mode: 'auto', status: 'available' });
      return sampleSwitch((st.update || {}).channel === 'beta' ? 'staging' : 'stable');
    }
    const by = (a) => d.servers.find((x) => x.addr === a || x.manual === a);
    if (m.cmd === 'manual' && m.on === false) { const x = by(m.addr); if (x) x.manual = null; }
    else if (m.cmd === 'manual') {
      const a = m.host.includes(':') ? m.host : `${m.host}:${m.port || 7788}`;
      const x = by(a);
      if (x) x.manual = a; else d.servers.push({ id: a, name: m.name || a, addr: a, sub: `${a} · internet`, mode: 'free', players: 0, slots: 0, ping: null, manual: a, from: 'manual' });
    } else if (m.cmd === 'manual_clear') d.servers.forEach((x) => { x.manual = null; });
    else if (m.cmd === 'recent_remove') d.servers.forEach((x) => { if (m.all || x.addr === m.addr) x.recent = false; });
    else if (m.cmd === 'fav') { const x = by(m.id); if (x) x.fav = m.on; }
    else if (m.cmd !== 'refresh') return;
    setTimeout(sampleState, 150);
  }
})();
