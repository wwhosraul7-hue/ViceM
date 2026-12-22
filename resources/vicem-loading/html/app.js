(() => {
  const fill = document.getElementById('progressFill');
  const pct = document.getElementById('percentText');
  const stage = document.getElementById('stageText');
  const tip = document.getElementById('tipText');
  const serverNameEl = document.getElementById('serverName');
  const audioBtn = document.getElementById('audioToggle');
  const audioLabel = document.getElementById('audioLabel');

  const tips = [
    'Tip: Press M anytime in-game to open your iOS-style ViceM RP Phone.',
    'Tip: Visit any ViceM Garage and press E (or type /garage) to spawn or park your vehicles.',
    'Tip: Start earning right away with /job courier, /job taxi, or /job race.',
    'Tip: Admins can type /savepos <name> to capture exact GTA VI coordinates to saved_positions.json.',
  ];

  const stages = [
    { at: 15, text: 'Connecting to ViceM session…' },
    { at: 38, text: 'Loading Vice City world & streaming assets…' },
    { at: 65, text: 'Mounting RP resources (core, garage, jobs, phone)…' },
    { at: 88, text: 'Syncing player wallet & garage vehicles…' },
    { at: 100, text: 'Welcome to Vice City!' },
  ];

  let progress = 68;
  let tipIndex = 0;

  function setProgress(val, label) {
    progress = Math.max(0, Math.min(100, Math.round(val)));
    fill.style.width = progress + '%';
    pct.textContent = progress + '%';
    if (label) {
      stage.textContent = label;
    } else {
      const s = [...stages].reverse().find((item) => progress >= item.at);
      if (s) stage.textContent = s.text;
    }
  }

  // Rotate tips gently
  setInterval(() => {
    tipIndex = (tipIndex + 1) % tips.length;
    tip.textContent = tips[tipIndex];
  }, 5500);

  // Listen to FiveM/VI:MP native loadscreen progress events & custom NUI messages
  window.addEventListener('message', (e) => {
    const d = e.data || {};
    if (d.eventName === 'loadProgress' && typeof d.loadFraction === 'number') {
      setProgress(d.loadFraction * 100);
    } else if (d.type === 'loading:init' && d.serverName) {
      serverNameEl.textContent = d.serverName;
    } else if (d.type === 'loading:done') {
      setProgress(100, 'Entering Vice City…');
      document.body.style.transition = 'opacity 0.5s ease';
      document.body.style.opacity = '0';
    }
  });

  // Zero-dependency Web Audio Vice City ambient synth pad
  let audioCtx = null;
  let masterGain = null;
  let playing = false;

  function startSynth() {
    const Ctx = window.AudioContext || window.webkitAudioContext;
    if (!Ctx) return;
    if (!audioCtx) {
      audioCtx = new Ctx();
      masterGain = audioCtx.createGain();
      masterGain.gain.value = 0.06;
      masterGain.connect(audioCtx.destination);

      const filter = audioCtx.createBiquadFilter();
      filter.type = 'lowpass';
      filter.frequency.value = 620;
      filter.connect(masterGain);

      // Warm Fmaj9 Vice City synth chord
      const freqs = [174.61, 220.0, 261.63, 329.63, 392.0];
      freqs.forEach((f, idx) => {
        const osc = audioCtx.createOscillator();
        osc.type = idx % 2 === 0 ? 'sawtooth' : 'triangle';
        osc.frequency.value = f;
        osc.detune.value = (idx - 2) * 5;
        const g = audioCtx.createGain();
        g.gain.value = 0.16;
        osc.connect(g);
        g.connect(filter);
        osc.start();
      });
    }
    if (audioCtx.state === 'suspended') audioCtx.resume();
    masterGain.gain.setTargetAtTime(0.06, audioCtx.currentTime, 0.4);
    playing = true;
    audioBtn.classList.add('active');
    audioLabel.textContent = 'Ambient Synth: On';
  }

  function stopSynth() {
    if (audioCtx && masterGain) {
      masterGain.gain.setTargetAtTime(0.0001, audioCtx.currentTime, 0.3);
    }
    playing = false;
    audioBtn.classList.remove('active');
    audioLabel.textContent = 'Ambient Synth: Off';
  }

  audioBtn.addEventListener('click', () => {
    if (playing) stopSynth();
    else startSynth();
  });

  if (typeof GetParentResourceName === 'function') {
    fetch(`https://${GetParentResourceName()}/loading:ready`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: '{}',
    }).catch(() => {});
  }
})();
