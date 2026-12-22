(() => {
  const RELEASE_API = "https://api.github.com/repos/wwhosraul7-hue/ViceM/releases/latest";
  const FALLBACK_DOWNLOAD_URL = "https://github.com/wwhosraul7-hue/ViceM/actions/workflows/build-windows.yml";
  const MASTERLIST_URL = "https://vicem-masterlist.onrender.com/servers";

  let allServers = [];
  let toastTimer = null;

  const $ = (sel) => document.querySelector(sel);
  const $$ = (sel) => Array.from(document.querySelectorAll(sel));

  function esc(str) {
    return String(str ?? "")
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function showToast(message) {
    const el = $("#toast");
    if (!el) return;
    el.textContent = message;
    el.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => {
      el.hidden = true;
    }, 2600);
  }

  /* ------------------------------------------------------------------------
     1. Dynamic GitHub Releases Download Resolver
     ------------------------------------------------------------------------ */
  async function resolveLatestDownload() {
    const ctas = $$("[data-download-cta]");
    const metaChip = $("#release-meta-chip");
    const heroLabel = $("#hero-download-label");

    try {
      const res = await fetch(RELEASE_API, {
        headers: { Accept: "application/vnd.github+json" },
      });
      if (!res.ok) throw new Error("No published release yet");

      const release = await res.json();
      const assets = Array.isArray(release.assets) ? release.assets : [];
      const installer =
        assets.find((a) => /vicem-setup.exe$/i.test(a.name || "")) ||
        assets.find((a) => /setup.*.exe$/i.test(a.name || "")) ||
        assets.find((a) => /.exe$/i.test(a.name || ""));

      if (installer && installer.browser_download_url) {
        const tag = release.tag_name || "Latest";
        const mb = installer.size ? ` · ${(installer.size / (1024 * 1024)).toFixed(1)} MB` : "";
        ctas.forEach((el) => {
          el.href = installer.browser_download_url;
          el.removeAttribute("target");
        });
        if (heroLabel) heroLabel.textContent = `Download ViceM Setup (${tag})`;
        if (metaChip) metaChip.textContent = `Windows 10/11 (x64) · ${tag}${mb}`;
        return;
      }
    } catch {
      // Fall back cleanly to GitHub Actions workflow page
    }

    ctas.forEach((el) => {
      el.href = FALLBACK_DOWNLOAD_URL;
      el.setAttribute("target", "_blank");
      el.setAttribute("rel", "noopener noreferrer");
    });
  }

  /* ------------------------------------------------------------------------
     2. Live Server Browser (Render Masterlist)
     ------------------------------------------------------------------------ */
  function normalizeServer(raw) {
    const ip = raw.ip || raw.host || (raw.address ? String(raw.address).split(":")[0] : "");
    const port = raw.port || (raw.address && String(raw.address).includes(":") ? String(raw.address).split(":")[1] : 7788);
    const addr = raw.address || (ip ? `${ip}:${port}` : "");
    const players = Number(raw.players ?? 0) || 0;
    const maxPlayers = Number(raw.max_players ?? raw.maxPlayers ?? raw.slots ?? 32) || 32;
    const mode = raw.mode || raw.gamemode || "Freeroam";
    const region = raw.region || raw.country || "";
    const ping = typeof raw.ping === "number" ? `${raw.ping} ms` : "";
    const version = raw.version || "";

    return {
      name: (raw.name && String(raw.name).trim()) || addr || "Unnamed ViceM Server",
      ip,
      port,
      addr,
      players,
      maxPlayers,
      mode,
      region,
      ping,
      version,
      featured: Boolean(raw.featured),
      verified: Boolean(raw.verified),
      official: Boolean(raw.official),
      locked: Boolean(raw.locked),
    };
  }

  function renderServerCards(list) {
    const grid = $("#server-grid");
    const state = $("#server-state");
    const toolbar = $("#server-toolbar");
    if (!grid || !state) return;

    if (!list.length) {
      grid.hidden = true;
      state.hidden = false;
      const query = ($("#server-search")?.value || "").trim();
      if (query && allServers.length > 0) {
        state.innerHTML = `
          <div class="empty-icon" aria-hidden="true">
            <svg width="22" height="22" viewBox="0 0 20 20" fill="none">
              <circle cx="9" cy="9" r="5.5" stroke="currentColor" stroke-width="1.7"/>
              <path d="M13.5 13.5L17 17" stroke="currentColor" stroke-width="1.7" stroke-linecap="round"/>
            </svg>
          </div>
          <h3>No servers match "${esc(query)}"</h3>
          <p>Try clearing your filter or refreshing the masterlist.</p>
        `;
      } else {
        if (toolbar) toolbar.hidden = true;
        state.innerHTML = `
          <div class="empty-icon" aria-hidden="true">
            <svg width="24" height="24" viewBox="0 0 24 24" fill="none">
              <circle cx="12" cy="12" r="8" stroke="currentColor" stroke-width="1.8"/>
              <path d="M4.5 12h15M12 4a11 11 0 010 16M12 4a11 11 0 000 16" stroke="currentColor" stroke-width="1.6"/>
            </svg>
          </div>
          <h3>No public servers online right now</h3>
          <p>The masterlist is live and ready. Launch <strong>ViceM</strong> and open <strong>Host Server</strong> with <code>sv_master 1</code> to put your server on the map.</p>
        `;
      }
      return;
    }

    if (toolbar) toolbar.hidden = false;
    state.hidden = true;
    grid.hidden = false;

    const sorted = [...list].sort(
      (a, b) =>
        Number(b.featured) - Number(a.featured) ||
        Number(b.official) - Number(a.official) ||
        Number(b.verified) - Number(a.verified) ||
        b.players - a.players
    );

    grid.innerHTML = sorted
      .map((s) => {
        const pct = Math.min(100, Math.round((s.players / Math.max(1, s.maxPlayers)) * 100));
        const connectUrl = `vicem://connect/${encodeURIComponent(s.ip)}:${encodeURIComponent(s.port)}`;
        const badges = [
          s.featured ? '<span class="badge badge-featured">★ Featured</span>' : "",
          s.official ? '<span class="badge badge-official">Official</span>' : "",
          s.verified ? '<span class="badge badge-verified">✓ Verified</span>' : "",
          s.locked ? '<span class="badge badge-locked">🔒 Locked</span>' : "",
        ]
          .filter(Boolean)
          .join("");

        const metaParts = [
          `<span>🎮 ${esc(s.mode)}</span>`,
          s.region ? `<span>🌍 ${esc(s.region)}</span>` : "",
          s.ping ? `<span>⚡ ${esc(s.ping)}</span>` : "",
          !s.ping && s.version ? `<span>v${esc(s.version)}</span>` : "",
        ]
          .filter(Boolean)
          .join("");

        return `
          <article class="server-card ${s.featured ? "is-featured" : ""}">
            <div class="server-card-top">
              <div class="server-name-wrap">
                <h3 class="server-name" title="${esc(s.name)}">${esc(s.name)}</h3>
                ${badges ? `<div class="server-badges">${badges}</div>` : ""}
              </div>
              <div class="server-players">${s.players} / ${s.maxPlayers}</div>
            </div>

            <div class="capacity-bar" aria-hidden="true">
              <div class="capacity-fill" style="width: ${pct}%"></div>
            </div>

            <div class="server-meta-row">
              ${metaParts}
              <span title="Server Address"><code>${esc(s.addr)}</code></span>
            </div>

            <div class="server-actions">
              <a href="${connectUrl}" class="btn btn-sm btn-primary">Join via ViceM</a>
              <button type="button" class="btn btn-sm btn-glass" data-copy-ip="${esc(s.addr)}">Copy IP</button>
            </div>
          </article>
        `;
      })
      .join("");
  }

  async function loadServers() {
    const refreshBtn = $("#refresh-servers-btn");
    const refreshIcon = refreshBtn?.querySelector(".refresh-icon");
    const dot = $("#masterlist-dot");
    const statsText = $("#masterlist-stats-text");
    const state = $("#server-state");
    const grid = $("#server-grid");

    if (refreshBtn) refreshBtn.disabled = true;
    if (refreshIcon) refreshIcon.classList.add("is-spinning");
    if (dot) {
      dot.classList.remove("is-error");
      dot.classList.add("is-waking");
    }
    if (statsText) statsText.textContent = "Syncing masterlist…";

    let wakeTimer = setTimeout(() => {
      if (state && !state.hidden) {
        const title = $("#server-state-title");
        const desc = $("#server-state-desc");
        if (title) title.textContent = "Waking up ViceM Masterlist…";
        if (desc) desc.textContent = "Render free tier spins up in ~15 seconds after idle. Hang tight!";
      }
    }, 2500);

    const controller = new AbortController();
    const abortTimer = setTimeout(() => controller.abort(), 20000);

    try {
      const res = await fetch(MASTERLIST_URL, {
        signal: controller.signal,
        cache: "no-store",
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const data = await res.json();
      const rawList = Array.isArray(data) ? data : Array.isArray(data.servers) ? data.servers : [];
      allServers = rawList.map(normalizeServer);

      const totalPlayers = allServers.reduce((sum, s) => sum + s.players, 0);
      if (dot) dot.classList.remove("is-waking", "is-error");
      if (statsText) {
        statsText.textContent =
          allServers.length === 0
            ? "Masterlist Online · 0 Servers"
            : `${allServers.length} ${allServers.length === 1 ? "Server" : "Servers"} · ${totalPlayers} Online`;
      }

      const q = ($("#server-search")?.value || "").trim().toLowerCase();
      const filtered = q
        ? allServers.filter(
            (s) =>
              s.name.toLowerCase().includes(q) ||
              s.mode.toLowerCase().includes(q) ||
              s.addr.toLowerCase().includes(q)
          )
        : allServers;

      renderServerCards(filtered);
    } catch {
      if (dot) {
        dot.classList.remove("is-waking");
        dot.classList.add("is-error");
      }
      if (statsText) statsText.textContent = "Masterlist Waking Up";
      if (grid) grid.hidden = true;
      if (state) {
        state.hidden = false;
        state.innerHTML = `
          <div class="empty-icon" aria-hidden="true">
            <svg width="22" height="22" viewBox="0 0 24 24" fill="none">
              <path d="M12 8v4m0 4h.01M10.3 3.86L1.82 18a2 2 0 001.71 3h16.94a2 2 0 001.71-3L13.71 3.86a2 2 0 00-3.42 0z" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>
            </svg>
          </div>
          <h3>Masterlist is still waking up</h3>
          <p>Render free instances sleep after inactivity and take ~15 seconds to boot. Click <strong>Refresh</strong> in a moment.</p>
        `;
      }
    } finally {
      clearTimeout(wakeTimer);
      clearTimeout(abortTimer);
      if (refreshBtn) refreshBtn.disabled = false;
      if (refreshIcon) refreshIcon.classList.remove("is-spinning");
    }
  }

  /* ------------------------------------------------------------------------
     3. Interactive Copy IP, Search Filter & Theme Swatch Preview
     ------------------------------------------------------------------------ */
  function bindEvents() {
    $("#refresh-servers-btn")?.addEventListener("click", loadServers);

    $("#server-search")?.addEventListener("input", (e) => {
      const q = (e.target.value || "").trim().toLowerCase();
      const filtered = q
        ? allServers.filter(
            (s) =>
              s.name.toLowerCase().includes(q) ||
              s.mode.toLowerCase().includes(q) ||
              s.addr.toLowerCase().includes(q)
          )
        : allServers;
      renderServerCards(filtered);
    });

    $("#server-grid")?.addEventListener("click", async (e) => {
      const btn = e.target.closest("[data-copy-ip]");
      if (!btn) return;
      const addr = btn.getAttribute("data-copy-ip");
      if (!addr) return;
      try {
        await navigator.clipboard.writeText(addr);
        showToast(`Copied ${addr}`);
      } catch {
        showToast(`Server IP: ${addr}`);
      }
    });

    const themeGlows = {
      sunset: "radial-gradient(circle at 80% 15%, rgba(236, 72, 153, 0.22), transparent 60%)",
      cyan: "radial-gradient(circle at 80% 15%, rgba(56, 189, 248, 0.24), transparent 60%)",
      obsidian: "radial-gradient(circle at 80% 15%, rgba(148, 163, 184, 0.16), transparent 60%)",
      gold: "radial-gradient(circle at 80% 15%, rgba(251, 191, 36, 0.22), transparent 60%)",
    };

    $$("[data-theme-preview]").forEach((btn) => {
      btn.addEventListener("click", () => {
        $$("[data-theme-preview]").forEach((b) => b.classList.remove("is-active"));
        btn.classList.add("is-active");
        const key = btn.getAttribute("data-theme-preview");
        const card = $("#themes-card");
        if (card && themeGlows[key]) {
          card.style.backgroundImage = `${themeGlows[key]}, linear-gradient(180deg, rgba(32, 27, 54, 0.62) 0%, rgba(16, 14, 28, 0.64) 100%)`;
        }
      });
    });
  }

  /* ------------------------------------------------------------------------
     4. Smooth Scroll-Reveal
     ------------------------------------------------------------------------ */
  function initReveal() {
    if (!("IntersectionObserver" in window)) return;
    document.documentElement.classList.add("js-reveal");
    const observer = new IntersectionObserver(
      (entries) => {
        entries.forEach((entry) => {
          if (entry.isIntersecting) {
            entry.target.classList.add("is-visible");
            observer.unobserve(entry.target);
          }
        });
      },
      { threshold: 0.08 }
    );
    $$(".reveal").forEach((el) => observer.observe(el));
  }

  document.addEventListener("DOMContentLoaded", () => {
    initReveal();
    bindEvents();
    resolveLatestDownload();
    loadServers();
  });
})();
