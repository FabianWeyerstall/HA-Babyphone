// Babyphone: Mithör-Seite (babyphone-panel) und Karte (babyphone-card)

const RATE = 16000;
const LEAD = 1.5; // Sekunden Vorrat gegen Aussetzer im WLAN, wächst nach jeder Lücke
const MAX_LEAD = 3;
const SILENCE = 2500; // ms ohne Ton, ab dann ist es nicht mehr "Live"
const RETRY = 8000; // ms ohne jede Nachricht, dann neu anmelden
const GAIN_KEY = "babyphone-gain";
const SUSPEND_KEY = "babyphone-suspend"; // steht da, solange Home Assistant den Tab offen halten soll
const PHONE_KEY = "babyphone-phone"; // zuletzt gewählt

const ADPCM_BLOCK = 256;
const ADPCM_MOVE = [-1, -1, -1, -1, 2, 4, 6, 8];
const ADPCM_STEPS = [
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
  130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
  1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
  7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
];

/** Entpackt Blöcke einer WAV-Datei mit IMA-ADPCM (mono): Startwert, Startindex, dann 4 Bit je Abtastwert */
function decodeAdpcm(bytes) {
  const out = new Int16Array((bytes.length / ADPCM_BLOCK) * ((ADPCM_BLOCK - 4) * 2 + 1));
  const view = new DataView(bytes.buffer);
  let at = 0;
  for (let start = 0; start < bytes.length; start += ADPCM_BLOCK) {
    let value = (out[at++] = view.getInt16(start, true));
    let index = Math.min(bytes[start + 2], 88);
    for (let i = start + 4; i < start + ADPCM_BLOCK; i++) {
      for (const code of [bytes[i] & 15, bytes[i] >> 4]) {
        const step = ADPCM_STEPS[index];
        const diff = (step >> 3) + (code & 4 ? step : 0) + (code & 2 ? step >> 1 : 0) + (code & 1 ? step >> 2 : 0);
        value = Math.max(-32768, Math.min(32767, value + (code & 8 ? -diff : diff)));
        index = Math.max(0, Math.min(88, index + ADPCM_MOVE[code & 7]));
        out[at++] = value;
      }
    }
  }
  return out;
}

/** Einstellung "Verbindung automatisch schließen" im Profil von Home Assistant */
function suspendWhenHidden(suspend) {
  document.querySelector("home-assistant")?.dispatchEvent(new CustomEvent("hass-suspend-when-hidden", { detail: { suspend } }));
}

/** Spielt den Ton, den Home Assistant vom Babyphone weiterreicht. Einer für alle Karten der Seite. */
class Player extends EventTarget {
  entryId = null; // hört gerade dieses Babyphone
  status = "";
  views = new Set(); // sichtbare Ansichten
  gain = Number(localStorage.getItem(GAIN_KEY) ?? 12); // dB, wie anfangs in der Babyphone-App

  _set(status) {
    if (status === this.status) return;
    this.status = status;
    this.dispatchEvent(new Event("change"));
  }

  async start(hass, entryId) {
    const held = localStorage.getItem(SUSPEND_KEY); // Wechsel von einem Babyphone zum anderen
    this.stop();
    this.entryId = entryId;
    // Sonst schließt Home Assistant einen verborgenen Tab nach 5 Minuten, und der Ton endet unbemerkt
    if (held || hass.suspendWhenHidden !== false) {
      localStorage.setItem(SUSPEND_KEY, "1");
      suspendWhenHidden(false);
    }
    this._set("Verbinde …");
    // Sonst bleibt das iPhone stumm, wenn der Stummschalter an ist
    if (navigator.audioSession) navigator.audioSession.type = "playback";
    const ctx = (this._ctx = new AudioContext());
    this._amp = ctx.createGain();
    const limiter = ctx.createDynamicsCompressor();
    limiter.threshold.value = -3;
    limiter.ratio.value = 20;
    limiter.attack.value = 0.003;
    this._amp.connect(limiter).connect(ctx.destination);
    this.setGain(this.gain);
    this._next = 0;
    this._lead = LEAD;
    this._rate = 100;
    // Ohne Tippen spielt der Browser nichts ab, etwa wenn die Seite über eine Mitteilung aufging
    ctx.onstatechange = () => this._ctx === ctx && this._data && this._set(this._playing());
    ctx.resume();
    this._connection = hass.connection;
    this._subscribe();
    this._watch = setInterval(() => {
      const quiet = Date.now() - this._heard;
      if (quiet > SILENCE && this._data) {
        this._data = false;
        this._set("Der Ton kommt nicht an.");
      }
      if (quiet > RETRY) this._subscribe();
    }, 500);
  }

  /** Meldet sich an, auch erneut, wenn Home Assistant weg war oder das Babyphone neu geladen wurde */
  async _subscribe() {
    const ctx = this._ctx;
    const attempt = (this._attempt = {});
    const current = () => this._ctx === ctx && this._attempt === attempt;
    this._heard = Date.now();
    this._unsubscribe?.();
    this._unsubscribe = null;
    try {
      const unsubscribe = await this._connection.subscribeMessage((m) => current() && this._receive(m), {
        type: "babyphone/listen",
        entry_id: this.entryId,
        adpcm: true,
      });
      // Die alte Anmeldung kann mit der Verbindung verschwunden sein
      const quietly = () => Promise.resolve(unsubscribe()).catch(() => {});
      if (current()) this._unsubscribe = quietly;
      else quietly();
    } catch (err) {
      if (!current()) return;
      this._heard = Date.now() - RETRY + 2000;
      this._set(err.message || "Der Ton kommt nicht an.");
    }
  }

  stop() {
    clearInterval(this._watch);
    this.restore();
    this._unsubscribe?.();
    this._ctx?.close();
    this._unsubscribe = this._ctx = this._attempt = this.entryId = null;
    this._data = false;
    this._set("");
  }

  /** Stellt die Einstellung wieder her, auch wenn der Tab beim letzten Mithören einfach geschlossen wurde */
  restore() {
    if (!localStorage.getItem(SUSPEND_KEY)) return;
    localStorage.removeItem(SUSPEND_KEY);
    suspendWhenHidden(true);
  }

  /** Hört auf, wenn die Ansicht verschwindet. Startet Home Assistant gerade neu, kommt sie gleich wieder. */
  release(view, tries = 60) {
    this.views.delete(view);
    if (view.entryId !== this.entryId || [...this.views].some((v) => v.entryId === this.entryId)) return;
    const hass = document.querySelector("home-assistant")?.hass;
    const restarting = hass && (!hass.connected || hass.config?.state !== "RUNNING" || !hass.panels?.babyphone);
    if (restarting && tries > 0) setTimeout(() => this.release(view, tries - 1), 2000);
    else this.stop();
  }

  resume() {
    this._ctx?.resume();
  }

  get blocked() {
    return this._ctx?.state !== "running";
  }

  setGain(db) {
    this.gain = db;
    localStorage.setItem(GAIN_KEY, db);
    if (this._amp) this._amp.gain.value = 10 ** (db / 20);
  }

  _playing() {
    if (this.blocked) return "Zum Hören tippen";
    if (this._rate < 95) return `Live, aber nur ${this._rate} % des Tons kommen an. Das WLAN am Babyphone ist zu langsam.`;
    return "Live";
  }

  _receive({ pcm, adpcm, problem, ended, rate }) {
    this._heard = Date.now() - (ended ? RETRY - 1000 : 0); // neu geladen: gleich wieder anmelden
    if (problem) {
      this._data = false;
      this._rate = 100;
      this._next = 0; // Neuanfang, keine Lücke im WLAN
      this._set(problem);
      return;
    }
    if (rate !== undefined) {
      this._rate = rate;
      if (this._data) this._set(this._playing());
      return;
    }
    this._data = true;
    this._set(this._playing());
    if (this.blocked) return;
    const bytes = Uint8Array.from(atob(pcm ?? adpcm), (c) => c.charCodeAt(0));
    const samples = pcm ? new Int16Array(bytes.buffer) : decodeAdpcm(bytes);
    const buffer = this._ctx.createBuffer(1, samples.length, RATE);
    const out = buffer.getChannelData(0);
    for (let i = 0; i < samples.length; i++) out[i] = samples[i] / 32768;
    const now = this._ctx.currentTime;
    // Nach einer Lücke Vorrat neu aufbauen; ist zu viel aufgelaufen, dieses Stück auslassen
    if (this._next < now) {
      if (this._next) this._lead = Math.min(this._lead * 1.5, MAX_LEAD);
      this._next = now + this._lead;
    }
    if (this._next > now + this._lead + 1.5) return;
    const source = this._ctx.createBufferSource();
    source.buffer = buffer;
    source.connect(this._amp);
    source.start(this._next);
    this._next += buffer.duration;
  }
}

const player = new Player();

// Farben, Schrift und Berge wie in der Babyphone-App (Theme.swift, MonitorView.swift)
const C = {
  night: "#161b45", hill: "#3a45a0", farHill: "#2a3377", butter: "#ffe094", ink: "#14183a", alarm: "#ff9a3c", online: "#1f9d48",
  alarmHill: "#e5761a", danger: "#be222c", dangerFar: "#a31a23", dangerHill: "#8a121b",
};
const LOOKS = {
  night: { sky: C.night, ink: "#fff", moon: C.butter, back: C.farHill, front: C.hill, button: C.butter, buttonInk: C.ink },
  day: { sky: C.butter, ink: C.ink, moon: "#fff", back: "#8e9beb", front: C.hill, button: C.butter, buttonInk: C.ink },
  sound: { sky: C.alarm, ink: C.ink, moon: C.butter, back: C.alarmHill, front: C.ink, button: C.butter, buttonInk: C.ink },
  listening: { sky: C.hill, ink: "#fff", moon: C.butter, back: "#2f3987", front: C.night, button: "#fff", buttonInk: C.ink },
  lost: { sky: C.danger, ink: "#fff", moon: "none", back: C.dangerFar, front: C.dangerHill, button: "#fff", buttonInk: C.dangerHill },
};
const TITLES = { calm: "Alles ruhig", sound: "Geräusch", listening: "Du hörst mit", lost: "Keine Verbindung", mic: "Mikrofon ohne Ton", off: "Überwachung aus" };
const LEVELS = { "Jeder Laut": 50, "Quengeln und Weinen": 60, "Nur lautes Weinen": 70 };
const OWN = "Eigener Wert"; // ergibt sich aus dem Regler
const TRAIL = 131; // so viele Sekunden zeigt der vordere Berg
const JUST = 10000; // so lange gilt eine Meldung als "gerade eben"
const DAY = 864e5;

for (const [file, weight] of [["Medium", "500"], ["Bold", "700"]]) {
  const font = new FontFace("Gabarito", `url(/babyphone_files/fonts/Gabarito-${file}.woff2)`, { weight, display: "swap" });
  document.fonts.add(font);
}

const icon = (paths) =>
  `<svg width="22" height="22" viewBox="0 0 22 22" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${paths}</svg>`;

const STYLE = `
  :host { display: block; }
  :host([hidden]), [hidden] { display: none !important; }
  .page { font-family: Gabarito, ui-rounded, system-ui, sans-serif; font-weight: 500; font-size: 18px; line-height: 1.3;
    color: #fff; background: var(--front); transition: background .35s; -webkit-font-smoothing: antialiased; }
  .full { min-height: 100%; }
  .scene { position: relative; display: flex; flex-direction: column; overflow: hidden; background: var(--sky); color: var(--ink);
    transition: background .35s, color .35s; }
  .full .scene { height: calc(100vh - 28px); height: calc(100dvh - 28px); min-height: 540px; max-height: 860px; box-sizing: border-box; }
  .full .scene { padding: var(--inset-top) var(--inset-right) 0 var(--inset-left); }
  .small .scene { height: 366px; }
  .art { position: absolute; inset: 0; width: 100%; height: 100%; }
  .art path, .art circle { transition: fill .35s; }
  .top, .head, .controls { position: relative; }
  .top { display: flex; align-items: center; gap: 8px; padding: 6px 20px 0 24px; min-height: 44px; font-weight: 700; }
  .top .name { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .top.menu { padding-left: 12px; }
  .round { width: 44px; height: 44px; flex: none; display: grid; place-items: center; padding: 0; border-radius: 22px;
    background: color-mix(in srgb, currentColor 14%, transparent); }
  .toggle { background: none; }
  .phones { position: relative; display: flex; flex-wrap: wrap; gap: 8px; padding: 10px 24px 0; }
  .phones button { display: flex; align-items: center; gap: 8px; min-height: 52px; padding: 6px 18px 6px 16px; border-radius: 26px; font-size: 16px; line-height: 1.15; font-weight: 700; text-align: left;
    background: color-mix(in srgb, currentColor 14%, transparent); }
  .phones button[aria-pressed=true] { background: var(--ink); color: var(--sky); }
  .phones small { display: block; margin-top: 2px; font-size: 13px; font-weight: 500; }
  .phones i { flex: none; width: 14px; height: 14px; box-sizing: border-box; border-radius: 7px; border: 2px solid currentColor; }
  .phones .online i { border-color: #fff; background: ${C.online}; }
  .phones .online.sound i { background: ${C.alarm}; }
  .head { padding: 18px 24px 0; }
  .title { margin: 0; font-size: clamp(44px, 14vw, 58px); line-height: .95; font-weight: 700; letter-spacing: -.02em; }
  .sub { margin: 12px 0 0; font-size: 19px; max-width: 24em; }
  .hint { margin: 14px 0 0; font-weight: 700; max-width: 24em; }
  .small .head { padding: 0 20px; max-width: 72%; }
  .small .top { padding: 8px 20px 0; font-size: 16px; }
  .small .title { font-size: 34px; }
  .small .sub { font-size: 16px; margin-top: 6px; }
  .small .hint { font-size: 16px; margin-top: 4px; }
  .small .scene { border-radius: var(--ha-card-border-radius, 12px); }
  .small.page { background: none; }
  .small .db { background: var(--sky); font-size: 18px; transition: background .35s; }
  .label { position: absolute; left: 16px; padding: 2px 8px; border-radius: 12px; background: var(--sky); font-size: 15px; transition: background .35s; }
  .db { position: absolute; right: 10px; padding: 0 4px; border-radius: 12px; font-size: 22px; font-weight: 700; font-variant-numeric: tabular-nums; }
  .controls { margin-top: auto; padding: 8px 20px 12px; color: #fff; }
  .small .controls { padding: 4px 16px 16px; }
  button { font: inherit; color: inherit; border: 0; background: none; cursor: pointer; -webkit-tap-highlight-color: transparent; }
  button:active { opacity: .75; }
  button[disabled], input[disabled] { opacity: .45; cursor: default; }
  .stale { opacity: .55; }
  .stale :is(button, input) { opacity: 1; cursor: default; }
  .stale .choice, .stale .choice input, .stale summary { cursor: default; }
  .stale .choice input { opacity: 0; }
  .away { margin-top: 14px; padding: 14px 20px; border-radius: 24px; background: #fff; color: ${C.ink}; font-size: 16px; }
  .away b { display: block; font-size: 18px; }
  :focus-visible { outline: 3px solid currentColor; outline-offset: 3px; }
  .main { display: block; width: 100%; min-height: 64px; padding: 0 20px; border-radius: 32px; font-size: 20px; font-weight: 700;
    background: var(--button); color: var(--button-ink); transition: background .35s; }
  .small .main { min-height: 52px; font-size: 18px; }
  .main:focus-visible { outline-color: #fff; }
  .notify { display: flex; align-items: center; justify-content: space-between; gap: 14px; width: 100%; min-height: 60px; margin-top: 10px; padding: 8px 14px 8px 20px;
    box-sizing: border-box; border-radius: 30px; font-size: 18px; line-height: 1.2; font-weight: 700; text-align: left; background: rgba(255,255,255,.16); }
  .notify small { display: block; margin-top: 2px; font-size: 14px; font-weight: 500; }
  .notify[aria-checked=false] { background: #fff; color: ${C.ink}; }
  .knob { flex: none; width: 56px; height: 34px; border-radius: 17px; background: ${C.butter}; position: relative; transition: background .2s; }
  .knob::after { content: ""; position: absolute; left: 3px; top: 3px; width: 28px; height: 28px; border-radius: 14px; background: ${C.ink}; transform: translateX(22px); transition: transform .2s; }
  .notify[aria-checked=false] .knob { background: rgba(20,24,58,.35); }
  .notify[aria-checked=false] .knob::after { background: #fff; transform: none; }
  .notify:focus-visible { outline-color: #fff; }
  .volume { display: flex; align-items: center; gap: 14px; padding: 0 6px 6px; min-height: 44px; font-size: 16px; font-weight: 700; }

  .ground { display: grid; gap: 44px; max-width: 1080px; margin: 0 auto; padding: 36px 24px calc(48px + var(--inset-bottom)); box-sizing: border-box; }
  section { min-width: 0; scroll-margin-top: 24px; }
  h2 { margin: 0 0 6px; font-size: 34px; line-height: 1.05; font-weight: 700; letter-spacing: -.02em; }
  h3 { margin: 28px 0 8px; font-size: 20px; font-weight: 700; }
  p { margin: 0; }
  .note { font-size: 16px; min-height: 1.3em; margin-top: 10px; }
  .choices { display: grid; gap: 10px; margin: 18px 0 0; border: 0; padding: 0; min-width: 0; }
  .choice { display: flex; align-items: center; justify-content: space-between; gap: 12px; min-height: 60px; box-sizing: border-box; padding: 8px 20px;
    border-radius: 30px; background: rgba(255,255,255,.16); cursor: pointer; font-size: 20px; font-weight: 700; position: relative; }
  .choice small { font-size: 16px; font-weight: 500; white-space: nowrap; }
  .choice:has(:checked) { background: ${C.butter}; color: ${C.ink}; }
  .choice:has(:focus-visible) { outline: 3px solid #fff; outline-offset: 3px; }
  .choice input { position: absolute; opacity: 0; inset: 0; margin: 0; cursor: pointer; }
  .row { display: flex; align-items: center; justify-content: space-between; gap: 16px; min-height: 60px; padding: 8px 0; box-sizing: border-box; }
  .row small { display: block; font-size: 15px; font-weight: 500; }
  .line { border-top: 1px solid rgba(255,255,255,.18); }
  .fine { display: block; margin-top: 18px; font-weight: 700; }
  .buttons { display: flex; flex-wrap: wrap; gap: 10px; margin-top: 10px; }
  .pill { flex: 1 1 auto; min-height: 50px; padding: 0 18px; border-radius: 25px; background: rgba(255,255,255,.16); font-size: 17px; font-weight: 700; }
  .slim { flex: none; min-height: 44px; }
  .more { margin-top: 10px; }
  input[type=range] { -webkit-appearance: none; appearance: none; width: 100%; min-width: 0; height: 44px; margin: 0; background: none; cursor: pointer; }
  input[type=range]::-webkit-slider-runnable-track { height: 6px; border-radius: 3px;
    background: linear-gradient(${C.butter} 0 0) 0 / var(--fill, 0%) 100% no-repeat rgba(255,255,255,.28); }
  input[type=range]::-moz-range-track { height: 6px; border-radius: 3px; background: rgba(255,255,255,.28); }
  input[type=range]::-moz-range-progress { height: 6px; border-radius: 3px; background: ${C.butter}; }
  input[type=range]::-webkit-slider-thumb { -webkit-appearance: none; width: 28px; height: 28px; margin-top: -11px; border-radius: 14px; background: #fff; }
  input[type=range]::-moz-range-thumb { width: 28px; height: 28px; border: 0; border-radius: 14px; background: #fff; }
  .switch { -webkit-appearance: none; appearance: none; flex: none; width: 56px; height: 34px; margin: 0; border-radius: 17px; background: rgba(255,255,255,.28);
    position: relative; cursor: pointer; transition: background .2s; }
  .switch::after { content: ""; position: absolute; left: 3px; top: 3px; width: 28px; height: 28px; border-radius: 14px; background: #fff; transition: transform .2s; }
  .switch:checked { background: ${C.butter}; }
  .switch:checked::after { transform: translateX(22px); background: ${C.ink}; }
  .chart { display: block; width: 100%; height: 130px; margin-top: 18px; overflow: visible; }
  .axis { display: flex; justify-content: space-between; font-size: 15px; margin: 6px 0 10px; }
  .log { display: flex; align-items: baseline; gap: 16px; padding: 15px 0; border-top: 1px solid rgba(255,255,255,.18); font-variant-numeric: tabular-nums; }
  .log b { font-size: 24px; font-weight: 700; line-height: 1; }
  .log span { flex: 1; }
  .log strong { color: ${C.butter}; font-weight: 700; }
  summary { display: flex; align-items: center; min-height: 60px; cursor: pointer; font-weight: 700; list-style: none; }
  summary::-webkit-details-marker { display: none; }
  summary::before { content: "+"; font-size: 26px; line-height: 1; margin-right: 10px; }
  details[open] summary::before { content: "–"; }
  form { display: grid; gap: 10px; }
  form input { font: inherit; color: ${C.ink}; background: #fff; border: 0; border-radius: 25px; min-height: 50px; padding: 0 20px; box-sizing: border-box; width: 100%; }
  form input::placeholder { color: #5a5f86; opacity: 1; }
  @media (min-width: 900px) {
    .full .scene { height: 72vh; min-height: 580px; }
    .full .title { font-size: 76px; }
    .full .sub { font-size: 22px; }
    .full .top, .full .phones, .full .head { padding-left: max(32px, calc(50% - 540px)); padding-right: max(32px, calc(50% - 540px)); }
    .full .label { left: max(24px, calc(50% - 548px)); }
    .full .controls { width: 460px; align-self: center; }
    .ground { grid-template-columns: 1fr 1fr; gap: 56px 72px; max-width: none;
      padding: 48px max(32px, calc(50% - 540px)) 64px; }
    .ground .history-section { grid-row: span 2; }
  }
  @media (prefers-reduced-motion: reduce) { *, *::after { transition: none !important; scroll-behavior: auto !important; } }
`;

const SCENE = `
  <div class="scene">
    <svg class="art" aria-hidden="true"></svg>
    <div class="top"></div>
    <nav class="phones" aria-label="Babyphone wählen" hidden></nav>
    <div class="head">
      <div role="status"><h1 class="title"></h1></div><p class="sub"></p><p class="hint" hidden></p>
    </div>
    <div class="label" hidden></div><div class="db" hidden></div>
    <div class="controls">
      <label class="volume" hidden><span>Lautstärke</span><input type="range" min="0" max="30" step="1" class="gain"></label>
      <button class="main listen"></button>
      <button class="notify" role="switch" hidden><span>Überwachung<small></small></span><i class="knob"></i></button>
    </div>
  </div>`;

const GROUND = `
  <div class="ground">
    <section class="history-section">
      <h2 class="count"></h2><p>in den letzten 24 Stunden</p>
      <svg class="chart" aria-hidden="true" preserveAspectRatio="none"></svg>
      <div class="axis" aria-hidden="true"><span>Gestern, <span class="from"></span></span><span>Jetzt</span></div>
      <div class="history"></div>
      <button class="pill slim more" hidden>Alle zeigen</button>
    </section>
    <section class="settings-section">
      <h2>Wann soll es sich melden?</h2>
      <p class="away" hidden><b>Nicht verbunden</b><span></span></p>
      <fieldset class="choices" data-role="sensitivity" aria-label="Empfindlichkeit"></fieldset>
      <label class="fine" data-role="threshold">Genauer: ab <span class="value"></span><input type="range"></label>
      <div class="buttons">
        <button class="pill" data-role="tune">An das Zimmer anpassen</button><button class="pill" data-role="test">Probealarm</button>
      </div>
      <p class="note action" role="status"></p>
      <label class="row line" data-role="gate"><span>Rauschen ausblenden<small>beim Mithören, solange es still ist</small></span><input type="checkbox" class="switch" role="switch"></label>
    </section>
    <section class="connection">
      <h2>Verbindung</h2>
      <label class="row" data-role="bluetooth"><span>Bluetooth<small>nur für die Babyphone-App und die Elternstation</small></span><input type="checkbox" class="switch" role="switch"></label>
      <div class="row line" data-role="wifi"><span class="wifi-label">Verbunden mit</span><strong class="value"></strong></div>
      <div class="networks"></div>
      <details class="add line"><summary>WLAN hinzufügen</summary>
        <form>
          <input type="text" name="ssid" placeholder="Name" aria-label="Name des WLANs" autocapitalize="off" autocomplete="off" required maxlength="32">
          <input type="password" name="password" placeholder="Passwort" aria-label="Passwort des WLANs" autocomplete="off" minlength="8" maxlength="64">
          <button class="pill">Speichern</button>
        </form>
      </details>
      <p class="note wifi-note" role="status"></p>
    </section>
  </div>`;

/** Weicher Bergrücken aus Höhen in px von oben, von links nach rechts */
function ridge(ys, width, bottom) {
  const step = width / (ys.length - 1);
  const p = (x, y) => `${x.toFixed(1)} ${y.toFixed(1)}`;
  let d = `M0 ${bottom}L${p(0, ys[0])}`;
  for (let i = 0; i + 1 < ys.length; i++) d += `Q${p(i * step, ys[i])} ${p((i + 0.5) * step, (ys[i] + ys[i + 1]) / 2)}`;
  return `${d}L${p(width, ys.at(-1))}L${width} ${bottom}Z`;
}

function moonPath(x, y, r) {
  const at = (a, b) => `${(x + a * r).toFixed(1)} ${(y + b * r).toFixed(1)}`;
  return `M${at(0.34, -0.94)}A${r} ${r} 0 1 0 ${at(0.94, 0.34)}A${r * 0.78} ${r * 0.78} 0 0 1 ${at(0.34, -0.94)}Z`;
}

const clock = (time) => new Date(time).toLocaleTimeString("de", { hour: "2-digit", minute: "2-digit" });

/** "seit 1 Stunde 40 Minuten" */
function since(time) {
  const minutes = Math.floor((Date.now() - time) / 60000);
  if (minutes < 1) return "seit eben";
  const hours = Math.floor(minutes / 60);
  const rest = minutes % 60;
  const h = hours === 1 ? "1 Stunde" : `${hours} Stunden`;
  const m = rest === 1 ? "1 Minute" : `${rest} Minuten`;
  return `seit ${!hours ? m : !rest || hours > 9 ? h : `${h} ${m}`}`;
}

const NUMBERS = ["Kein", "Ein", "Zwei", "Drei", "Vier", "Fünf", "Sechs", "Sieben", "Acht", "Neun", "Zehn", "Elf", "Zwölf"];
const make = (tag, props, ...children) => {
  const el = Object.assign(document.createElement(tag), props);
  el.append(...children);
  return el;
};

/** Ein Babyphone: Zustand und Mithören, mit `full` auch Verlauf und alle Einstellungen */
class BabyphoneView extends HTMLElement {
  constructor() {
    super();
    this.attachShadow({ mode: "open" });
    this._held = new Set(); // Regler, die gerade jemand bedient
    this._trail = [];
    this._update = () => this._hass && this._render();
  }

  setup(phone, full) {
    this._phone = phone;
    this._full = full;
    this.shadowRoot.innerHTML = `<style>${STYLE}</style><div class="page ${full ? "full" : "small"}">${SCENE}${full ? GROUND : ""}</div>`;
    this._page = this.$(".page");
    const top = this.$(".top");
    if (full) {
      const jump = (label, paths, target) => {
        const button = make("button", { className: "round", innerHTML: icon(paths), onclick: () => this.$(target).scrollIntoView({ behavior: "smooth" }) });
        button.setAttribute("aria-label", label);
        return button;
      };
      const menu = make("button", { className: "round toggle", innerHTML: icon('<path d="M3 6h16M3 11h16M3 16h16"/>'), hidden: true });
      menu.setAttribute("aria-label", "Menü");
      menu.onclick = () => this.dispatchEvent(new Event("hass-toggle-menu", { bubbles: true, composed: true }));
      top.append(
        menu,
        make("span", { className: "name", textContent: phone.name }),
        jump("Verlauf", '<path d="M2 17l5-7 3.5 4L15 5l5 12"/>', ".history-section"),
        jump("Einstellungen", '<path d="M3 7h8M17 7h2M3 15h2M11 15h8"/><circle cx="14" cy="7" r="2.6"/><circle cx="8" cy="15" r="2.6"/>', ".settings-section"),
      );
    } else top.append(make("span", { className: "name", textContent: phone.name }));
    this.$(".listen").onclick = () => {
      if (player.entryId !== phone.entry_id) player.start(this._hass, phone.entry_id);
      else if (player.blocked) player.resume();
      else player.stop();
    };
    this.$(".notify").onclick = () => {
      const { notify } = phone.entities;
      this._call("switch", this._state("notify")?.state === "off" ? "turn_on" : "turn_off", { entity_id: notify }).catch(() => {});
    };
    const gain = this.$(".gain");
    gain.value = player.gain;
    fill(gain);
    gain.oninput = () => {
      fill(gain);
      player.setGain(Number(gain.value));
    };
    if (full) this._bindSettings();
  }

  set hass(hass) {
    const old = this._hass;
    this._hass = hass;
    // Home Assistant meldet jede Änderung im ganzen Haus
    const ids = Object.values(this._phone?.entities ?? {});
    if (old && old.connected === hass.connected && old.themes === hass.themes && ids.every((id) => old.states[id] === hass.states[id])) return;
    this._render();
  }

  /** So viele Handys bekommen gerade keine Mitteilung */
  set silent(count) {
    if (this._phone.silent === count) return;
    this._phone.silent = count;
    this._update();
  }

  /** Alle Babyphones der Seite, zum Umschalten */
  set phones({ views, choose, menu }) {
    this.$(".toggle").hidden = !menu;
    this.$(".top").classList.toggle("menu", menu);
    this._views = views;
    this._choose = choose;
    this._update();
  }

  connectedCallback() {
    player.addEventListener("change", this._update);
    player.views.add(this);
    this._tick();
    this._timer = setInterval(() => this._tick(), 1000);
    this._size = new ResizeObserver(() => this._paint());
    this._size.observe(this.$(".scene"));
    this._loadTrail();
  }

  disconnectedCallback() {
    player.removeEventListener("change", this._update);
    clearInterval(this._timer);
    this._size?.disconnect();
    player.release(this);
  }

  get entryId() {
    return this._phone?.entry_id;
  }

  $(selector) {
    return this.shadowRoot.querySelector(selector);
  }

  _state(role) {
    const state = this._hass.states[this._phone.entities[role]];
    return state && !["unavailable", "unknown"].includes(state.state) ? state : null;
  }

  /** Das Babyphone ist da und Home Assistant erreichbar */
  get online() {
    return this._hass.connected !== false && Boolean(this._state("noise"));
  }

  /** Der Zustand jetzt oder, solange das Babyphone weg ist, der letzte bekannte */
  _known(role) {
    return this._state(role)?.state ?? this._last?.[role];
  }

  /** Die letzten Einstellungen aus dem Verlauf von Home Assistant */
  async _loadLast() {
    this._last = {};
    const roles = ["sensitivity", "threshold", "gate", "bluetooth", "wifi", "wifi_saved"].filter((role) => this._phone.entities[role]);
    try {
      const history = await this._hass.callWS({
        type: "history/history_during_period",
        start_time: new Date(Date.now() - 10 * DAY).toISOString(), // so lange hebt Home Assistant den Verlauf auf
        entity_ids: roles.map((role) => this._phone.entities[role]),
        minimal_response: true,
        no_attributes: true,
      });
      for (const role of roles)
        this._last[role] = history[this._phone.entities[role]]?.filter((x) => !["unavailable", "unknown"].includes(x.s)).pop()?.s;
    } catch {
      /* ohne Verlauf bleiben die Werte unbekannt */
    }
    this._historyAt = undefined; // die Schwelle gehört auch ins Bild vom Verlauf
    this._update();
  }

  _call(domain, service, data) {
    return this._hass.callService(domain, service, data, undefined, false);
  }

  _bindSettings() {
    const id = this._phone.entities;
    const on = (role, event, run) => {
      const row = this.$(`[data-role=${role}]`);
      row.hidden = !id[role];
      const el = row.querySelector("input");
      if (event) (el ?? row)[event] = async (e) => {
        this._held.add(role);
        const ok = await this._try(".action", () => run(e.target));
        // Der neue Wert kommt kurz nach der Antwort. Nach einem Fehler gilt sofort wieder der alte.
        setTimeout(() => this._held.delete(role) && this._update(), ok ? 1500 : 0);
      };
      // Beim Ziehen nicht dazwischenfunken
      if (el?.type === "range") el.oninput = () => {
        this._held.add(role);
        fill(el);
        row.querySelector(".value").textContent = `${Number(el.value)} dB`;
      };
      // Zurück auf den alten Wert gezogen: Dann kommt kein "change"
      if (el?.type === "range") el.onpointerup = el.onblur = () =>
        setTimeout(() => Number(el.value) === Number(this._state(role)?.state) && this._held.delete(role) && this._update());
    };
    on("sensitivity");
    on("threshold", "onchange", (el) => this._call("number", "set_value", { entity_id: id.threshold, value: Number(el.value) }));
    for (const role of ["gate", "bluetooth"])
      on(role, "onchange", (el) => this._call("switch", el.checked ? "turn_on" : "turn_off", { entity_id: id[role] }));
    on("tune", "onclick", async () => {
      await this._call("button", "press", { entity_id: id.tune });
      return "Misst 10 Sekunden lang. Bitte im Zimmer leise sein.";
    });
    on("test", "onclick", async () => {
      await this._call("button", "press", { entity_id: id.test });
      return "Probealarm ausgelöst.";
    });
    on("wifi");
    const actions = this._phone.actions;
    this.$("form").onsubmit = (e) => {
      e.preventDefault();
      const form = e.target;
      const { ssid, password } = form;
      this._try(".wifi-note", async () => {
        await this._call("esphome", actions.wlan_hinzufuegen, { ssid: ssid.value, passwort: password.value });
        form.reset();
        return "Gespeichert. Ob das Passwort stimmt, zeigt sich erst dort.";
      });
    };
    this.$(".connection").hidden = !id.bluetooth && !id.wifi && !actions.wlan_hinzufuegen;
    this.$(".more").onclick = () => {
      this._all = true;
      this._loadHistory();
    };
  }

  async _try(note, run) {
    const el = this.$(note);
    try {
      el.textContent = (await run()) ?? "";
      return true;
    } catch (err) {
      el.textContent = err.message || "Das hat nicht geklappt.";
      return false;
    }
  }

  get _mine() {
    return player.entryId === this._phone.entry_id;
  }

  get mood() {
    const noise = this._state("noise");
    if (this._hass.connected === false) return "lost";
    if (this._mine && noise) return "listening";
    if (this._off && (!noise || this._state("mic_fault")?.state === "on")) return "off"; // ausgesteckt ist dann keine Störung
    if (!noise) return "lost";
    const last = this._state("reported");
    if (last && Date.now() - Date.parse(last.state) < JUST) return "sound";
    if (this._state("mic_fault")?.state === "on") return "mic";
    return noise.state === "on" ? "sound" : this._off ? "off" : "calm";
  }

  /** Überwachung ausgeschaltet */
  get _off() {
    return this._phone.phones > 0 && this._state("notify")?.state === "off";
  }

  _text(mood) {
    const noise = this._hass.states[this._phone.entities.noise];
    const last = this._state("reported");
    switch (mood) {
      case "calm":
        return since(Math.max(Date.parse(noise.last_changed), last ? Date.parse(last.state) : 0));
      case "sound":
        return last && Date.now() - Date.parse(last.state) < JUST ? "Gerade eben" : "Gerade ist es laut";
      case "listening":
        if (player.status.startsWith("Verbinde")) return "Der Ton kommt gleich.";
        return player.status === "Live" ? "Live aus dem Zimmer" : player.status === "Zum Hören tippen" ? "Der Browser spielt den Ton erst nach einem Tipp ab." : player.status;
      case "off":
        return this._state("noise") ? "Das Babyphone ist verbunden." : "Das Babyphone ist nicht verbunden.";
      case "mic":
        return "Das Babyphone ist da, hört aber nichts. Steck es einmal neu ein.";
      default:
        if (this._hass.connected === false) return "Home Assistant ist gerade nicht erreichbar.";
        return noise ? `Seit ${clock(noise.last_changed)} Uhr kommt nichts an. Home Assistant sucht weiter.` : "Home Assistant sucht das Babyphone.";
    }
  }

  _render() {
    if (!this._phone) return;
    const mood = this.mood;
    const day = this._hass.themes?.darkMode === false;
    const look = (this._look = LOOKS[mood === "calm" || mood === "off" ? (day ? "day" : "night") : mood === "mic" ? "lost" : mood]);
    for (const [name, key] of [["sky", "sky"], ["ink", "ink"], ["front", "front"], ["button", "button"], ["button-ink", "buttonInk"]])
      this._page.style.setProperty(`--${name}`, look[key]);
    // Nur bei Änderung schreiben, sonst liest der Screenreader es jedes Mal vor
    const set = (selector, text) => {
      const el = this.$(selector);
      if (el.textContent !== text) el.textContent = text;
    };
    const heard = mood !== "listening" || player.status.startsWith("Live");
    set(".title", heard ? TITLES[mood] : player.status.startsWith("Verbinde") ? "Verbinde …" : "Noch kein Ton");
    set(".sub", this._text(mood));
    const mic = mood === "listening" && this._state("mic_fault")?.state === "on";
    const silent = !this._phone.phones
      ? `Kein Handy ausgewählt.${this._full ? " Du bekommst keine Mitteilungen." : ""}`
      : this._off
        ? "Du wirst nicht gewarnt, wenn dein Kind weint."
        : this._phone.silent && (this._phone.phones === 1 ? "Mitteilungen kommen auf dem Handy nicht an." : "Mitteilungen kommen nicht auf allen Handys an.");
    const hint = silent ||
      (mic ? "Mikrofon ohne Ton. Du hörst deshalb nichts aus dem Zimmer." : mood === "lost" ? "Steckt das Babyphone noch im Strom? Ist das WLAN zu Hause an?" : "");
    set(".hint", hint);
    this.$(".hint").hidden = !hint || (!this._full && !silent);

    const button = this.$(".listen");
    set(".listen", !this._mine ? "Mithören" : player.status === "Zum Hören tippen" ? player.status : "Mithören beenden");
    button.disabled = !this._mine && !this.online;
    const notify = this.$(".notify");
    const on = this._state("notify")?.state === "on";
    notify.hidden = !this._state("notify") || !this._phone.phones;
    if (notify.getAttribute("aria-checked") !== String(on)) {
      notify.setAttribute("aria-checked", on);
      this.$(".notify small").textContent = on ? "An, meldet Geräusche und Ausfälle" : "Aus, nur eine Info beim Anschließen";
    }
    this.$(".volume").hidden = !this._mine;
    this._renderPhones();
    this._paint();
    if (this._full) this._renderSettings(this._state("reported"));
  }

  _renderPhones() {
    if (!this._views || this._views.length < 2 || this.hidden) return;
    const moods = this._views.map((view) => view.mood);
    const online = this._views.map((view) => view.online);
    const key = [moods, online, this._views.map((view) => view._phone.name)].join();
    const nav = this.$(".phones");
    nav.hidden = false;
    if (key === this._moods) return;
    this._moods = key;
    // Knöpfe behalten, sonst verliert die Tastatur den Fokus
    if (nav.children.length !== this._views.length)
      nav.replaceChildren(...this._views.map((view) => make("button", {}, make("i", {}), make("span", {}, make("span", {}), make("small", {})))));
    this._views.forEach((view, i) => {
      const button = nav.children[i];
      const text = !online[i] ? "Nicht verbunden" : { sound: "Geräusch", listening: "Du hörst mit", mic: TITLES.mic }[moods[i]] ?? "Verbunden";
      button.className = `${moods[i]} ${online[i] ? "online" : ""}`;
      button.onclick = () => this._choose(view);
      button.querySelector("span span").textContent = view._phone.name;
      button.querySelector("small").textContent = text;
      button.setAttribute("aria-pressed", view === this);
      button.setAttribute("aria-label", `${view._phone.name}, ${text}`);
    });
  }

  /** Jede Sekunde ein Wert für den vorderen Berg, auch wenn der Browser zwischendurch schlief */
  _tick() {
    if (!this._hass || !this._phone) return;
    const now = Date.now();
    const missed = Math.min(TRAIL, Math.max(1, Math.round((now - (this._ticked ?? now)) / 1000)));
    this._ticked = now;
    const level = Number(this._state("level")?.state ?? 30);
    for (let i = 0; i < missed; i++) this._trail.push(level);
    this._trail.splice(0, this._trail.length - TRAIL);
    if (!this.hidden) this._render();
  }

  /** Die zwei Minuten vor dem Öffnen aus Home Assistant */
  async _loadTrail() {
    const id = this._phone?.entities.level;
    if (!id || !this._hass) return;
    const start = Date.now() - TRAIL * 1000;
    try {
      const { [id]: states = [] } = await this._hass.callWS({
        type: "history/history_during_period", start_time: new Date(start).toISOString(), entity_ids: [id], minimal_response: true, no_attributes: true,
      });
      const old = [];
      let at = 0;
      let level = 34;
      for (let i = 0; i < TRAIL; i++) {
        while (at < states.length && (states[at].lc ?? states[at].lu) * 1000 <= start + i * 1000) level = Number(states[at++].s) || level;
        old.push(level);
      }
      this._trail = [...old, ...this._trail].slice(-TRAIL);
      this._paint();
    } catch {
      /* ohne Verlauf beginnt der Berg flach */
    }
  }

  /** Himmel, Mond und Berge. Der vordere Berg ist die Lautstärke der letzten zwei Minuten. */
  _paint() {
    const look = this._look;
    const { clientWidth: w, clientHeight: h } = this.$(".scene");
    if (!look || !w || !h) return;
    const mood = this.mood;
    const small = !this._full;
    const flat = mood === "lost" || mood === "mic" || !this._state("noise");
    const clamp = (db) => Math.max(30, Math.min(90, db));
    // 30 dB liegen unten, je dB geht es ein Stück hinauf
    const base = small ? (mood === "listening" ? 0.5 : 0.61) : 0.72; // in der Karte ist unten weniger Platz
    const y = (db) => h * (base - (clamp(db) - 30) * (small ? 0.005 : 0.006));
    const points = Math.max(31, Math.round(w / 13));
    const far = Array.from({ length: points }, (_, i) => h * (base - 0.05 - 0.02 * Math.sin(i / 3.1) - 0.012 * Math.sin(i / 1.3 + 1)));
    const trail = [...Array(TRAIL - this._trail.length).fill(34), ...this._trail];
    const now = trail.at(-1);
    // Rechts bleibt der letzte Wert bis zum Rand stehen
    const front = flat ? Array.from({ length: points }, (_, i) => h * (base + 0.01 - 0.006 * Math.sin(i / 4))) : [...trail.slice(13), ...Array(13).fill(now)].map(y);

    const r = small ? (w < 380 ? 34 : 44) : mood === "sound" ? 66 : w > 700 ? 96 : 84;
    const mx = small ? w - ({ listening: 2 * r + 24, sound: 96 + r }[mood] ?? r + 34) : w * (w <= 700 ? 0.41 : mood === "off" || mood === "mic" ? 0.8 : 0.68); // neben langen Titeln
    const head = this.$(".head");
    const free = head.offsetTop + head.offsetHeight + r + 12; // unter der Schrift, sonst ist sie auf dem Mond nicht lesbar
    const my = small ? 82 : Math.max(h * (flat ? 0.56 : w > 700 ? 0.34 : 0.45), w > 900 ? 0 : free);
    let art = "";
    if (mood === "listening" && (!small || w >= 330))
      for (const k of [1.31, 1.64, 1.98]) {
        const R = r * k;
        art += `<path d="M${mx + R * 0.81} ${my - R * 0.59}A${R} ${R} 0 0 1 ${mx + R * 0.81} ${my + R * 0.59}" fill="none" stroke="${look.moon}" stroke-width="${small ? 4 : 7}" stroke-linecap="round"/>`;
      }
    if (!small || (!flat && w >= 330)) {
      if (flat) art += `<path d="${moonPath(mx, my, r)}" fill="none" stroke="#fff" stroke-opacity=".8" stroke-width="3" stroke-linecap="round" stroke-dasharray="2 9"/>`;
      else if (look === LOOKS.day) art += `<circle cx="${mx}" cy="${my}" r="${r}" fill="${look.moon}"/>`;
      else art += `<path d="${moonPath(mx, my, r)}" fill="${look.moon}"/>`;
    }
    art += `<path d="${ridge(far, w, h)}" fill="${look.back}"/><path d="${ridge(front, w, h)}" fill="${look.front}"/>`;

    const threshold = Number(this._state("threshold")?.state);
    const scale = !flat && mood !== "listening";
    const label = this.$(".label");
    const db = this.$(".db");
    label.hidden = !scale || small || !threshold;
    db.hidden = !scale;
    if (scale) {
      if (threshold) {
        art += `<path d="M0 ${y(threshold)}H${w}" stroke="${look.ink}" stroke-width="2" stroke-linecap="round" stroke-dasharray="1 7"/>`;
        label.textContent = `Meldet ab ${threshold} dB`;
        label.style.top = `${y(threshold) + 5}px`;
      }
      art += `<circle cx="${w - 38}" cy="${y(now)}" r="7" fill="${look.ink}" stroke="${look.sky}" stroke-width="2"/>`;
      db.textContent = `${Math.round(now)} dB`;
      // Über dem lautesten Wert darunter, damit der Berg die Zahl nicht verdeckt
      const peak = Math.max(...trail.slice(-(13 + Math.ceil((110 / w) * TRAIL))));
      db.style.top = `${Math.min(y(now), y(peak)) - 42}px`;
    }
    this.$(".art").innerHTML = art;
  }

  _renderSettings(last) {
    const online = this.online;
    if (!online && !this._last && this._hass.connected !== false) this._loadLast();
    if (online) this._last = null; // beim nächsten Ausfall neu holen
    const away = this.$(".away");
    away.hidden = online;
    const known = this._known("sensitivity") !== undefined || this._known("threshold") !== undefined;
    const text = `${known ? "Du siehst die letzten bekannten Einstellungen. " : ""}Ändern kannst du sie, sobald das Babyphone wieder da ist.`;
    if (away.lastChild.textContent !== text) away.lastChild.textContent = text;
    // Alles bleibt stehen, was gerade nicht geht, ist blass und gesperrt
    const each = (role, set) => {
      const row = this.$(`[data-role=${role}]`);
      // Ein Knopf, den noch nie jemand gedrückt hat, ist "unknown" und geht trotzdem
      const usable = online && (this._hass.states[this._phone.entities[role]]?.state ?? "unavailable") !== "unavailable";
      const el = row.querySelector("input");
      row.classList.toggle("stale", !usable);
      if (row.matches("fieldset, button")) row.disabled = !usable;
      else if (el) el.disabled = !usable;
      if (!this._held.has(role)) set?.(row, this._known(role), el, this._hass.states[this._phone.entities[role]]?.attributes ?? {});
    };
    each("tune");
    each("test");
    each("sensitivity", (row, value, _el, attributes) => {
      const options = (attributes.options ?? Object.keys(LEVELS)).filter((o) => o !== OWN);
      if (row.children.length !== options.length)
        row.replaceChildren(
          ...options.map((option) => {
            const input = make("input", { type: "radio", name: "sensitivity", value: option });
            input.onchange = async () => {
              this._held.add("sensitivity");
              const ok = await this._try(".action", () =>
                this._call("select", "select_option", { entity_id: this._phone.entities.sensitivity, option }),
              );
              setTimeout(() => this._held.delete("sensitivity") && this._update(), ok ? 1500 : 0);
            };
            return make("label", { className: "choice" }, input, make("span", { textContent: option }), make("small", { textContent: LEVELS[option] ? `ab ${LEVELS[option]} dB` : "" }));
          }),
        );
      for (const input of row.querySelectorAll("input")) input.checked = input.value === value;
    });
    each("threshold", (row, value, el, { min, max, step }) => {
      if (min !== undefined) Object.assign(el, { min, max, step });
      if (value !== undefined) el.value = value;
      fill(el);
      row.querySelector(".value").textContent = value === undefined ? "unbekannt" : `${Number(value)} dB`;
    });
    for (const role of ["gate", "bluetooth"]) each(role, (_row, value, el) => (el.checked = value === "on"));
    each("wifi", (row, value) => {
      row.querySelector(".wifi-label").textContent = online ? "Verbunden mit" : "Zuletzt verbunden mit";
      row.querySelector(".value").textContent = value ?? "unbekannt";
    });
    const add = this.$(".add");
    add.classList.toggle("stale", !online);
    add.inert = !online;
    add.hidden = online && !this._phone.actions.wlan_hinzufuegen; // nach einem Neustart kennt Home Assistant die Aktion erst wieder, wenn es verbunden ist

    const saved = this._known("wifi_saved") ?? "";
    const current = this._known("wifi");
    const networks = [saved, current, online].join();
    if (networks !== this._networks) {
      this._networks = networks;
      this.$(".networks").replaceChildren(
        ...saved
          .split(", ")
          .filter((ssid) => ssid && ssid !== current)
          .map((ssid) => {
            const remove = make("button", { className: "pill slim", textContent: "Entfernen" });
            remove.setAttribute("aria-label", `${ssid} entfernen`);
            remove.hidden = !this._phone.actions.wlan_entfernen;
            remove.disabled = !online;
            remove.onclick = () =>
              this._try(".wifi-note", async () => {
                await this._call("esphome", this._phone.actions.wlan_entfernen, { ssid });
                return `${ssid} entfernt.`;
              });
            return make("div", { className: `row line ${online ? "" : "stale"}` }, make("span", { textContent: ssid }), remove);
          }),
      );
    }
    if (last?.state !== this._shownLast || !(Date.now() - this._historyAt < 3e5)) {
      this._shownLast = last?.state;
      this._loadHistory();
    }
  }

  async _loadHistory() {
    this._historyAt = Date.now();
    const { reported, reported_level: level } = this._phone.entities;
    const last = this._state("reported")?.state;
    const lastLevel = this._state("reported_level")?.state;
    let history = {};
    try {
      history = await this._hass.callWS({
        type: "history/history_during_period",
        start_time: new Date(Date.now() - DAY).toISOString(),
        entity_ids: [reported, level].filter(Boolean),
        minimal_response: true,
        no_attributes: true,
      });
    } catch {
      /* ohne Verlauf in Home Assistant bleibt die Liste leer */
    }
    const levels = (history[level] ?? []).filter((x) => !isNaN(x.s));
    const seen = new Set();
    // Das neueste Geräusch steht erst nach ein paar Sekunden in der Datenbank
    const sounds = [...(history[reported] ?? []).map((x) => x.s), last ?? ""]
      .filter((s) => Date.now() - Date.parse(s) < DAY && !seen.has(s) && seen.add(s))
      .reverse()
      .map((s) => {
        const time = Date.parse(s);
        const db = s === last ? lastLevel : levels.filter((x) => (x.lc ?? x.lu) <= time / 1000 + 1).pop()?.s;
        return { time, db: db === undefined || isNaN(db) ? null : Math.round(db) };
      });
    const n = sounds.length;
    this.$(".count").textContent = `${NUMBERS[n] ?? n} ${n < 2 ? "Geräusch" : "Geräusche"}`;
    this.$(".from").textContent = `${clock(Date.now() - DAY)} Uhr`;
    this._chart(sounds);
    const today = new Date().toDateString();
    const shown = this._all ? sounds : sounds.slice(0, 6);
    this.$(".more").hidden = shown.length === n;
    this.$(".history").replaceChildren(
      ...shown.map(({ time, db }) =>
        make(
          "div",
          { className: "log" },
          make("b", { textContent: clock(time) }),
          make("span", { textContent: new Date(time).toDateString() === today ? "Geräusch" : "Geräusch, gestern" }),
          make("strong", { textContent: db === null ? "" : `${db} dB` }),
        ),
      ),
    );
  }

  /** Jede Meldung ein Punkt über dem Tag, darunter ein Hügel so hoch, wie es laut war */
  _chart(sounds) {
    const svg = this.$(".chart");
    const w = svg.clientWidth || 340;
    const h = 130;
    svg.setAttribute("viewBox", `0 0 ${w} ${h}`);
    const start = Date.now() - DAY;
    const x = (time) => ((time - start) / DAY) * w;
    const y = (db) => h * (1 - (Math.min(90, Math.max(30, db)) - 24) / 68);
    const heights = Array.from({ length: 91 }, (_, i) =>
      y(sounds.reduce((top, s) => Math.max(top, 32 + ((s.db ?? 60) - 32) * Math.exp(-(((x(s.time) / w) * 90 - i) ** 2) / 3)), 32)),
    );
    const threshold = Number(this._known("threshold"));
    svg.innerHTML =
      `<path d="${ridge(heights, w, h)}" fill="#fff" fill-opacity=".2"/>` +
      (threshold ? `<path d="M0 ${y(threshold)}H${w}" stroke="#fff" stroke-width="2" stroke-linecap="round" stroke-dasharray="1 7"/>` : "") +
      sounds.map((s) => `<circle cx="${Math.min(w - 8, Math.max(8, x(s.time)))}" cy="${y(s.db ?? 60)}" r="6" fill="${C.alarm}"/>`).join("");
  }
}

/** Füllt den Regler links vom Knopf */
function fill(range) {
  range.style.setProperty("--fill", `${((range.value - range.min) / (range.max - range.min)) * 100}%`);
}

/** Lädt die Babyphones und zeigt sie an, sobald Home Assistant bereit ist */
class BabyphoneBase extends HTMLElement {
  _views = [];

  connectedCallback() {
    // Holt nach, was beim Öffnen noch nicht da war, und bemerkt neue Babyphones und Entitäten
    this._timer = setInterval(() => this._hass && this._load(), 10000);
  }

  disconnectedCallback() {
    clearInterval(this._timer);
  }

  set hass(hass) {
    this._hass = hass;
    if (!this._loaded) {
      this._loaded = true;
      if (!player.entryId) player.restore();
      this._load();
    }
    for (const view of this._views) view.hass = hass;
  }

  async _load() {
    let phones = [];
    try {
      phones = await this._hass.callWS({ type: "babyphone/list" });
    } catch {
      if (this._views.length) return; // Home Assistant ist kurz weg, die Anzeige bleibt
    }
    const wanted = this._pick(phones);
    // Ob Mitteilungen ankommen, ändert sich im Betrieb. Dafür wird nichts umgebaut.
    const key = JSON.stringify(wanted, (name, value) => (name === "silent" ? undefined : value));
    if (key === this._shown) wanted.forEach((phone, i) => (this._views[i].silent = phone.silent));
    // Während jemand zuhört, nichts umbauen
    if (key === this._shown || (this._views.length && player.entryId)) return;
    this._shown = key;
    this._views = wanted.map((phone) => {
      const view = document.createElement("babyphone-view");
      view.setup(phone, this._full);
      view.hass = this._hass;
      return view;
    });
    const empty = Object.assign(document.createElement("p"), { textContent: "Kein Babyphone eingerichtet." });
    this._root().replaceChildren(...(wanted.length ? this._views : [empty]));
    this._ready?.(wanted);
  }
}

class BabyphoneCard extends BabyphoneBase {
  _full = false;
  setConfig(config) {
    this._config = config;
  }
  _pick(phones) {
    const { name } = this._config;
    if (!name) return phones.slice(0, 1);
    // Wurde das Babyphone umbenannt, gilt das, das zuletzt so hieß
    const key = `babyphone-card-${name}`;
    const phone = phones.find((p) => p.name === name) ?? phones.find((p) => p.entry_id === localStorage.getItem(key));
    if (phone) localStorage.setItem(key, phone.entry_id);
    return phone ? [phone] : [];
  }
  _root() {
    return this;
  }
  getCardSize() {
    return 6;
  }
  static getStubConfig() {
    return {};
  }
}

class BabyphonePanel extends BabyphoneBase {
  _full = true;
  constructor() {
    super();
    this.attachShadow({ mode: "open" }).innerHTML = `<style>:host { display: block; min-height: 100%; background: ${C.night}; color: #fff; }</style><main></main>`;
  }
  set narrow(narrow) {
    this._narrow = narrow;
    this._show();
  }
  set hass(hass) {
    super.hass = hass;
    if (this._docked !== hass.dockedSidebar) {
      this._docked = hass.dockedSidebar;
      this._show();
    }
  }
  _pick(phones) {
    return phones;
  }
  _root() {
    return this.shadowRoot.querySelector("main");
  }
  /** Home Assistant hält Statusleiste und Ränder frei. Der Himmel soll trotzdem bis zum Rand reichen. */
  _fit() {
    const frame = this.parentElement && getComputedStyle(this.parentElement);
    for (const side of ["top", "right", "bottom", "left"]) {
      this.style.setProperty(`margin-${side}`, `-${frame?.getPropertyValue(`padding-${side}`) || "0px"}`);
      this.style.setProperty(`--inset-${side}`, `var(--safe-area-inset-${side}, env(safe-area-inset-${side}, 0px))`);
    }
  }

  /** Zeigt eins, die anderen laufen verborgen weiter und stehen oben zur Auswahl */
  _show(entryId = this._entryId ?? localStorage.getItem(PHONE_KEY)) {
    const views = this._views;
    if (!views.length) return;
    this._entryId = entryId;
    const wanted = views.find((view) => view.entryId === entryId) ?? views[0];
    const choose = (view) => {
      localStorage.setItem(PHONE_KEY, view.entryId);
      this._show(view.entryId);
    };
    for (const view of views) {
      view.hidden = view !== wanted;
      view.phones = { views, choose, menu: Boolean(this._narrow) || this._docked === "always_hidden" };
    }
  }
  connectedCallback() {
    super.connectedCallback();
    this._fit();
    this._refit = setInterval(() => this._fit(), 1000); // die Ränder ändern sich beim Drehen und nach dem Öffnen
    this._open = () => this._ready(this._views.map((view) => view._phone));
    window.addEventListener("location-changed", this._open);
  }
  disconnectedCallback() {
    super.disconnectedCallback();
    window.removeEventListener("location-changed", this._open);
    clearInterval(this._refit);
  }
  /** Aus der Mitteilung geöffnet: gleich mit dem Babyphone verbinden, das sich gemeldet hat */
  _ready(phones) {
    this._show();
    const wanted = new URLSearchParams(location.search).get("hoeren");
    if (!wanted || !phones.length || location.pathname !== "/babyphone") return;
    const phone = phones.find((p) => p.entry_id === wanted);
    // Adresse aufräumen, damit die nächste Mitteilung wieder wirkt
    history.replaceState(history.state, "", location.pathname);
    if (phone) this._show(phone.entry_id);
    if (phone && player.entryId !== phone.entry_id) player.start(this._hass, phone.entry_id);
  }
}

// Die Datei wird für die Karte und für die Seite geladen
if (!customElements.get("babyphone-view")) {
  customElements.define("babyphone-view", BabyphoneView);
  customElements.define("babyphone-card", BabyphoneCard);
  customElements.define("babyphone-panel", BabyphonePanel);
  (window.customCards ??= []).push({
    type: "babyphone-card",
    name: "Babyphone",
    description: "Zeigt, ob es im Kinderzimmer laut ist, und lässt dich mithören.",
  });
}
