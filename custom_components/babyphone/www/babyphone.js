// Babyphone: Mithör-Seite (babyphone-panel) und Karte (babyphone-card)

const RATE = 16000;
const LEAD = 1.5; // Sekunden Vorrat gegen Aussetzer im WLAN, wächst nach jeder Lücke und schrumpft, wenn er nicht gebraucht wird
const MAX_LEAD = 3;
const MIN_LEAD = 0.4;
const CALM = 60; // Sekunden ohne Lücke, dann aufholen. Verdoppelt sich nach jeder Lücke.
const MAX_CALM = 300;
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

/** Sonst schließt Home Assistant einen verborgenen Tab nach 5 Minuten, und der Ton endet unbemerkt */
function stayConnected(hass, held) {
  if (held || hass.suspendWhenHidden !== false) {
    localStorage.setItem(SUSPEND_KEY, "1");
    suspendWhenHidden(false);
  }
  // Sonst bleibt das iPhone stumm, wenn der Stummschalter an ist
  if (navigator.audioSession) navigator.audioSession.type = "playback";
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

  /** `shared` ist der freigeschaltete Ausgang der Elternstation. Sie spielt mehrere Babyphones zugleich. */
  async start(hass, entryId, shared) {
    const held = localStorage.getItem(SUSPEND_KEY); // Wechsel von einem Babyphone zum anderen
    this.stop();
    this.entryId = entryId;
    this._shared = shared;
    if (!shared) stayConnected(hass, held);
    this._set("Verbinde …");
    const ctx = (this._ctx = shared ?? new AudioContext());
    this._amp = ctx.createGain();
    const limiter = ctx.createDynamicsCompressor();
    limiter.threshold.value = -3;
    limiter.ratio.value = 20;
    limiter.attack.value = 0.003;
    this._amp.connect(limiter).connect(ctx.destination);
    this.setGain(this.gain);
    this._next = 0;
    this._lead = LEAD;
    this._skip = 0;
    this._least = Infinity;
    this._calmFrom = 0;
    this._calm = CALM;
    this._rate = 100;
    // Ohne Tippen spielt der Browser nichts ab, etwa wenn die Seite über eine Mitteilung aufging
    if (!shared) {
      ctx.onstatechange = () => this._ctx === ctx && this._data && this._set(this._playing());
      ctx.resume();
    }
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
    this._unsubscribe?.();
    if (this._shared) this._amp?.disconnect(); // was noch im Vorrat liegt, soll verstummen
    else {
      this._ctx?.close();
      this.restore();
    }
    this._unsubscribe = this._ctx = this._attempt = this.entryId = null;
    this._data = false;
    this._set("");
  }

  /** Stellt die Einstellung wieder her, auch wenn der Tab beim letzten Mithören einfach geschlossen wurde */
  restore() {
    if (station.running || !localStorage.getItem(SUSPEND_KEY)) return;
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
    if (!this._shared) localStorage.setItem(GAIN_KEY, db);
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
    let samples = pcm ? new Int16Array(bytes.buffer) : decodeAdpcm(bytes);
    const now = this._ctx.currentTime;
    // Nach einer Lücke Vorrat neu aufbauen; ist zu viel aufgelaufen, dieses Stück auslassen
    if (this._next < now) {
      if (this._next) {
        // Geschrumpft war zu knapp: gleich wieder der volle Vorrat, und länger warten bis zum nächsten Versuch
        this._lead = Math.min(Math.max(this._lead * 1.5, LEAD), MAX_LEAD);
        this._calm = Math.min(this._calm * 2, MAX_CALM);
      }
      this._next = now + this._lead;
      this._least = Infinity;
      this._calmFrom = now;
      this._skip = 0;
    }
    if (this._next > now + this._lead + 1.5) return;
    this._catchUp(now);
    if (this._skip) {
      const drop = Math.min(this._skip, samples.length);
      this._skip -= drop;
      samples = samples.subarray(drop);
      if (!samples.length) return;
    }
    const buffer = this._ctx.createBuffer(1, samples.length, RATE);
    const out = buffer.getChannelData(0);
    for (let i = 0; i < samples.length; i++) out[i] = samples[i] / 32768;
    const source = this._ctx.createBufferSource();
    source.buffer = buffer;
    source.connect(this._amp);
    source.start(this._next);
    this._next += buffer.duration;
  }

  /** Vorrat, der eine Weile nur herumlag, kostet Verzögerung. Die Hälfte davon auslassen, der Rest bleibt als Sicherheit. */
  _catchUp(now) {
    this._least = Math.min(this._least, this._next - now);
    if (now - this._calmFrom < this._calm) return;
    const spare = this._least / 2;
    this._least = Infinity;
    this._calmFrom = now;
    if (spare < 0.2) return;
    this._lead = Math.max(MIN_LEAD, this._lead - spare);
    this._skip = Math.round(spare * RATE);
  }
}

const player = new Player();

const STATION_KEY = "babyphone-station"; // Kennung, Name und ob dieses Gerät gerade Elternstation ist
const STATION_GAIN_KEY = "babyphone-station-gain";
const TAB = Math.random().toString(36).slice(2);
const TAB_KEY = "babyphone-tab"; // bleibt beim Neuladen, aber nicht in einem zweiten Tab
const BEAT = 15000; // ms zwischen zwei Lebenszeichen an Home Assistant
const HOLD = 20000; // ms, so lange läuft der Ton nach einem Geräusch weiter
const RESUME = 12 * 3600e3; // ms, danach startet eine vergessene nicht mehr von selbst
const SETTLE = 45000; // ms, so lange brauchen die Babyphones nach einem Neustart von Home Assistant
const MUTE = 8000; // ms, so lange darf bei einem Geräusch der Ton fehlen
const BEEP = 20000; // ms zwischen zwei Warntönen

/** Dieses Gerät als Elternstation: Es spielt den Ton von selbst ab, sobald ein Babyphone etwas hört. */
class Station extends EventTarget {
  running = false;
  all = []; // alle, die Home Assistant kennt
  note = "";
  gain = Number(localStorage.getItem(STATION_GAIN_KEY) ?? 12);
  players = new Map(); // je Babyphone einer, damit zwei zugleich zu hören sind
  _saved = JSON.parse(localStorage.getItem(STATION_KEY) ?? "{}");

  constructor() {
    super();
    // crypto.randomUUID gibt es nur über https
    this._saved.id ??= [...crypto.getRandomValues(new Uint8Array(16))].map((b) => b.toString(16).padStart(2, "0")).join("");
  }

  get name() {
    if (this._saved.name) return this._saved.name;
    const agent = navigator.userAgent;
    if (/iPad/.test(agent) || (/Macintosh/.test(agent) && navigator.maxTouchPoints > 1)) return "iPad";
    if (/iPhone/.test(agent)) return "iPhone";
    return /Android/.test(agent) ? (/Mobile/.test(agent) ? "Handy" : "Tablet") : "Computer";
  }

  get others() {
    return this.all.filter((s) => s.id !== this._saved.id);
  }

  get blocked() {
    return this._ctx?.state !== "running";
  }

  _changed() {
    this.dispatchEvent(new Event("change"));
  }

  _save() {
    localStorage.setItem(STATION_KEY, JSON.stringify({ ...this._saved, running: this.running, at: Date.now(), tab: TAB }));
    if (this.running) sessionStorage.setItem(TAB_KEY, TAB);
  }

  /** Eine Zeile für alle anderen Geräte */
  elsewhere() {
    const gone = this.others.filter((s) => s.missing).map((s) => s.name);
    const here = this.others.filter((s) => !s.missing).map((s) => s.name);
    return [here.length && `Elternstation läuft auf: ${list(here)}`, gone.length && `Elternstation meldet sich nicht: ${list(gone)}`].filter(Boolean).join(". ");
  }

  async _ask(hass, action, more = {}) {
    const { running, stations } = await hass.callWS({ type: "babyphone/station", action, station: this._saved.id, name: this.name, ...more });
    const changed = JSON.stringify(stations) !== JSON.stringify(this.all);
    this.all = stations;
    if (changed) this._changed();
    return running;
  }

  /** Alle paar Sekunden: Wo läuft eine? Und lief hier eine, bevor die Seite neu geladen wurde? */
  async refresh(hass) {
    if (!this.running) {
      const saved = JSON.parse(localStorage.getItem(STATION_KEY) ?? "{}");
      const mine = saved.tab && saved.tab === sessionStorage.getItem(TAB_KEY);
      const age = Date.now() - saved.at;
      if (saved.running && age < RESUME && (mine || age > 2 * BEAT)) this._run(hass);
    }
    await this._ask(hass, "list").catch(() => {});
  }

  /** Muss beim Tippen aufgerufen werden, sonst bleibt der Ton gesperrt */
  unlock() {
    this._ctx ??= new AudioContext();
    this._ctx.onstatechange = () => this._changed();
    this._ctx.resume();
  }

  async begin(hass, name, replace) {
    this._saved.name = name;
    this.unlock();
    player.stop();
    this._run(hass, Date.now());
    try {
      await this._ask(hass, "start", { replace });
      this.chime();
    } catch (err) {
      this._halt();
      throw err;
    }
  }

  _run(hass, beaten = 0) {
    this.running = true;
    this.note = "";
    this._ctx ??= new AudioContext(); // ohne Tippen noch gesperrt
    this._ctx.onstatechange = () => this._changed();
    this._beaten = beaten; // beim Starten meldet es sich gleich selbst an
    stayConnected(hass, localStorage.getItem(SUSPEND_KEY));
    this._save();
    this._changed();
  }

  _halt() {
    this.running = false;
    this.silence();
    this._ctx?.close();
    this._ctx = null;
    player.restore();
    this._save();
    this._changed();
  }

  async end(hass, id = this._saved.id) {
    if (id === this._saved.id) this._halt();
    await this._ask(hass, "end", { station: id });
  }

  /** Lebenszeichen. Nur wenn hier wirklich Ton kommen kann, sonst soll Home Assistant die Handys warnen. */
  async beat(hass) {
    if (this.blocked || hass.connected === false || Date.now() - (this._beaten ?? 0) < BEAT) return;
    this._beaten = Date.now();
    this._save();
    try {
      if ((await this._ask(hass, "alive")) || !this.running) return;
      this.note = "Die Elternstation auf diesem Gerät wurde an einem anderen Gerät beendet.";
      this._halt();
    } catch {
      this._beaten = 0;
    }
  }

  play(hass, entryId) {
    if (this.players.has(entryId) || this.blocked) return;
    const one = new Player();
    one.addEventListener("change", () => this._changed());
    one.gain = this.gain;
    this.players.set(entryId, one);
    one.start(hass, entryId, this._ctx);
  }

  quiet(entryId) {
    this.players.get(entryId)?.stop();
    this.players.delete(entryId);
  }

  silence() {
    for (const entryId of [...this.players.keys()]) this.quiet(entryId);
  }

  setGain(db) {
    this.gain = db;
    localStorage.setItem(STATION_GAIN_KEY, db);
    for (const one of this.players.values()) one.setGain(db);
  }

  _tones(tones, type, loud) {
    if (this.blocked) return;
    for (const [frequency, start, length] of tones) {
      const oscillator = this._ctx.createOscillator();
      const gain = this._ctx.createGain();
      const at = this._ctx.currentTime + 0.05 + start;
      Object.assign(oscillator, { type });
      oscillator.frequency.value = frequency;
      gain.gain.setValueAtTime(0, at);
      gain.gain.linearRampToValueAtTime(loud, at + 0.02);
      gain.gain.setValueAtTime(loud, at + length - 0.08);
      gain.gain.linearRampToValueAtTime(0, at + length);
      oscillator.connect(gain).connect(this._ctx.destination);
      oscillator.start(at);
      oscillator.stop(at + length);
    }
  }

  chime() {
    this._tones([[523, 0, 0.35], [659, 0.3, 0.35], [784, 0.6, 0.7]], "sine", 0.35);
  }

  alarm() {
    this._tones([[880, 0, 0.25], [880, 0.4, 0.25], [880, 0.8, 0.25]], "square", 0.25);
  }
}

const station = new Station();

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
  gone: { sky: "#3c4150", ink: "#fff", moon: "none", back: "#4a4f60", front: "#5b6172", button: C.butter, buttonInk: C.ink },
  lost: { sky: C.danger, ink: "#fff", moon: "none", back: C.dangerFar, front: C.dangerHill, button: "#fff", buttonInk: C.dangerHill },
};
const TITLES = { calm: "Alles ruhig", sound: "Geräusch erkannt", listening: "Du hörst live mit", lost: "Keine Verbindung", mic: "Mikrofon ohne Ton", off: "Überwachung aus", gone: "Überwachung aus", parent: "Elternstation" };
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
  .full .scene { min-height: clamp(540px, calc(100vh - 28px), 860px); min-height: clamp(540px, calc(100dvh - 28px), 860px); box-sizing: border-box; }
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
  .phones { position: relative; display: flex; flex: none; gap: 8px; padding: 10px 24px 4px; overflow-x: auto; scrollbar-width: none; scroll-padding: 0 24px; }
  .phones::-webkit-scrollbar { display: none; }
  .phones button { display: flex; flex: none; align-items: center; gap: 8px; max-width: 68vw; min-height: 52px; padding: 6px 18px 6px 16px; border-radius: 26px; font-size: 16px; line-height: 1.15; font-weight: 700; text-align: left;
    background: color-mix(in srgb, currentColor 14%, transparent); }
  .phones button[aria-pressed=true] { background: var(--ink); color: var(--sky); }
  .phones span span { display: block; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .phones button > span { min-width: 0; }
  .phones small { display: block; margin-top: 2px; font-size: 13px; font-weight: 500; }
  .phones i { flex: none; width: 14px; height: 14px; box-sizing: border-box; border-radius: 7px; border: 2px solid currentColor; }
  .avatar { flex: none; width: 36px; height: 36px; border-radius: 50%; object-fit: cover; }
  .phones .avatar { width: 42px; height: 42px; margin: 0 0 0 -10px; }
  .phones .avatar:not([hidden]) + i { align-self: flex-end; width: 16px; height: 16px; margin: 0 -2px -2px -20px; border-radius: 8px; border-color: #fff; }
  .phones button:not(.online) .avatar + i { background: #5a5f86; }
  .phones .online i { border-color: #fff; background: ${C.online}; }
  .phones .online.sound i { background: ${C.alarm}; }
  .head { padding: 18px 24px 0; }
  .full .head { margin-bottom: 150px; } /* der Platz für Berge und Mond */
  .title { margin: 0; font-size: clamp(34px, 10.6vw, 58px); line-height: .95; font-weight: 700; letter-spacing: -.02em; }
  .sub { margin: 12px 0 0; font-size: 19px; max-width: 24em; }
  .stat { display: inline-flex; align-items: center; gap: 9px; margin: 14px 0 0; padding: 7px 16px 7px 12px; border-radius: 20px; font-size: 16px; line-height: 1.2; font-weight: 700;
    background: #fff; color: ${C.ink}; }
  .stat i { flex: none; width: 13px; height: 13px; box-sizing: border-box; border-radius: 7px; border: 2px solid currentColor; }
  .stat.online { background: ${C.online}; color: #fff; }
  .stat.online i { background: #fff; }
  .small .stat { margin: 0; padding: 4px 12px 4px 9px; font-size: 14px; }
  .stations { margin: 12px 0 0; font-size: 16px; font-weight: 700; }
  .batteries { list-style: none; margin: 12px 0 0; padding: 0; font-size: 16px; }
  .batteries li { display: flex; align-items: center; gap: 9px; min-height: 26px; }
  .batteries svg { flex: none; width: 34px; height: 17px; }
  .batteries .bad { font-weight: 700; }
  .small .batteries { margin-top: 4px; font-size: 15px; font-weight: 700; }
  .hint { margin: 14px 0 0; font-weight: 700; max-width: 24em; }
  .small .head { padding: 0 20px; max-width: 72%; }
  .small .top { padding: 8px 20px 0; font-size: 16px; }
  .small .title { font-size: 31px; }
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
  .pill small { display: block; font-size: 14px; font-weight: 500; }
  .pill:has(small) { padding: 8px 18px; }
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
  .station-form { margin-top: 18px; }
  .station-form label span { display: block; margin: 0 0 6px; font-size: 16px; font-weight: 700; }
  form input { font: inherit; color: ${C.ink}; background: #fff; border: 0; border-radius: 25px; min-height: 50px; padding: 0 20px; box-sizing: border-box; width: 100%; }
  form textarea { font: 500 16px/1.4 ui-monospace, Menlo, monospace; color: ${C.ink}; background: #fff; border: 0; border-radius: 25px; padding: 14px 20px; box-sizing: border-box; width: 100%; resize: vertical; }
  .access form { margin-top: 14px; }
  .file { position: relative; display: grid; place-items: center; cursor: pointer; }
  .file input { position: absolute; inset: 0; min-height: 0; height: 100%; opacity: 0; cursor: pointer; }
  .file:has(:focus-visible) { outline: 3px solid #fff; outline-offset: 3px; }
  .crop { position: relative; width: min(100%, 300px); aspect-ratio: 1; margin: 18px 0 10px; border-radius: 50%; overflow: hidden; background: #000; }
  .crop canvas { display: block; width: 100%; height: 100%; border-radius: 50%; touch-action: none; cursor: grab; }
  .crop canvas:focus-visible { outline: 3px solid #fff; outline-offset: -5px; }
  .crop svg { position: absolute; inset: 0; pointer-events: none; }
  .current { display: block; width: 120px; height: 120px; margin-top: 18px; border-radius: 50%; }
  .samples { margin-top: 10px; }
  .samples h3 { margin: 6px 0 10px; font-size: 16px; font-weight: 700; }
  .sample-row { display: grid; grid-template-columns: repeat(auto-fill, minmax(92px, 1fr)); gap: 12px 8px; margin-bottom: 14px; }
  .sample-row button { display: grid; justify-items: center; align-content: start; gap: 6px; padding: 4px 0; border: 0; border-radius: 16px; background: none; color: inherit; font: inherit; font-size: 14px; line-height: 1.2; cursor: pointer; }
  .sample-row button:focus-visible { outline: 3px solid #fff; }
  .sample-row img { width: 84px; height: 84px; border-radius: 50%; }
  form input::placeholder, form textarea::placeholder { color: #5a5f86; opacity: 1; }
  @media (min-width: 900px) {
    .full .scene { min-height: max(72vh, 580px); }
    .full .phones { flex-wrap: wrap; }
    .full .title { font-size: 76px; }
    .full .sub { font-size: 22px; }
    .full .top, .full .phones, .full .head { padding-left: max(32px, calc(50% - 540px)); padding-right: max(32px, calc(50% - 540px)); }
    .full .label { left: max(24px, calc(50% - 548px)); }
    .full .controls { width: 460px; align-self: center; }
    .ground { grid-template-columns: 1fr 1fr; gap: 56px 72px; max-width: none;
      padding: 48px max(32px, calc(50% - 540px)) 64px; }
    .ground .history-section { grid-row: span 5; }
  }
  @media (prefers-reduced-motion: reduce) { *, *::after { transition: none !important; scroll-behavior: auto !important; } }
`;

/** Beispielbilder in www/bilder, dieselben wie in der iPhone-App (Samples.swift) */
const SAMPLES = {
  Kinderzimmer: { kinderzimmer: "Fenster mit Mond", mobile: "Mobile", teddy: "Teddy im Bett" },
  Tiere: { fuchs: "Fuchs", eule: "Eule", hase: "Hase", elefant: "Elefant" },
  Wald: { waldnacht: "Wald bei Nacht", waldtag: "Wald am Morgen", reh: "Reh im Wald" },
};
const sampleUrl = (name) => new URL(`bilder/${name}.jpg`, import.meta.url).pathname;

const BATTERY_LOW = 20; // wie in der Firmware und in battery.py
const BATTERY_KINDS = { quer: "Elternstation (T-Display)", rund: "Elternstation (rundes Display)" };

/** Entität "Akkus": die Akkus der Displays an diesem Babyphone, "own" ist sein eigener */
function batteries(text) {
  try {
    const list = JSON.parse(text);
    return Array.isArray(list) ? list.map(({ id, kind, pct, pw }) => {
      const percent = pct < 0 ? "" : `${Number(pct)} %`;
      return {
        id,
        pct: Number(pct), charging: pw === "charging", missing: pw === "missing",
        bad: pw === "missing" || (pw === "battery" && pct >= 0 && pct <= BATTERY_LOW),
        name: id === "own" ? "Babyphone" : BATTERY_KINDS[kind] ?? "Elternstation",
        text: pw === "missing" ? "Akku fehlt oder ist defekt" : pw === "charging" ? (percent ? `lädt, ${percent}` : "lädt") : percent || "Akkustand unbekannt",
      };
    }) : [];
  } catch {
    return [];
  }
}

function batterySvg({ pct, charging, missing }) {
  const bolt = '<path d="M17 2l-6 8h5l-2 6 7-8h-5z" fill="currentColor" stroke="var(--sky)" stroke-width="1.5" paint-order="stroke"/>';
  return `<svg viewBox="0 0 34 18" aria-hidden="true"><rect x="1" y="2" width="28" height="14" rx="4" fill="none" stroke="currentColor" stroke-width="2"/><path d="M31.5 7v4" stroke="currentColor" stroke-width="3" stroke-linecap="round"/>${
    missing ? '<path d="M3 17L27 1" stroke="currentColor" stroke-width="2.5" stroke-linecap="round"/>'
      : `<rect x="4" y="5" width="${(22 * Math.max(charging ? 0 : 6, Math.min(100, pct))) / 100}" height="8" rx="1.5" fill="currentColor"${charging ? ' opacity=".5"' : ""}/>${charging ? bolt : ""}`
  }</svg>`;
}

const SCENE = `
  <div class="scene">
    <svg class="art" aria-hidden="true"></svg>
    <div class="top"></div>
    <nav class="phones" aria-label="Babyphone wählen" hidden></nav>
    <div class="head">
      <div role="status"><h1 class="title"></h1></div><div class="stat"><i></i><span></span></div><p class="sub"></p><p class="hint" hidden></p>
      <p class="stations" hidden></p>
      <ul class="batteries" aria-label="Akkus" hidden></ul>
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
      <label class="fine" data-role="threshold">Genau einstellen: ab <span class="value"></span><input type="range"></label>
      <p class="note whose" hidden></p>
      <p class="note">Je kleiner der Wert, desto leisere Geräusche werden gemeldet.</p>
      <div class="buttons">
        <button class="pill" data-role="tune">An das Zimmer anpassen<small>misst kurz, wie laut die Ruhe ist</small></button>
        <button class="pill" data-role="test">Probealarm<small>testet die Meldung, im Zimmer bleibt es still</small></button>
      </div>
      <p class="note action" role="status"></p>
      <label class="row line" data-role="gate"><span>Rauschen ausblenden<small>beim Live-Mithören, solange es still ist</small></span><input type="checkbox" class="switch" role="switch"></label>
    </section>
    <section class="station-section">
      <h2>Elternstation</h2>
      <p>Stell ein Tablet neben dich und lass diese Seite darauf offen. Wird es bei deinem Kind laut, spielt es den Ton von selbst ab und zeigt, welches Babyphone es ist. Die Mitteilungen auf dem Handy kommen weiter.</p>
      <div class="station-list"></div>
      <form class="station-form">
        <label><span>Name dieses Geräts</span><input type="text" name="device" autocomplete="off" required maxlength="40"></label>
        <button class="pill">Elternstation auf diesem Gerät starten</button>
      </form>
      <div class="station-choice" hidden>
        <p class="note"></p>
        <div class="buttons"><button class="pill replace">Hierher übernehmen</button><button class="pill both">Zusätzlich starten</button></div>
      </div>
      <p class="note station-note" role="status"></p>
    </section>
    <section class="picture-section">
      <h2>Bild</h2>
      <p>Daran erkennst du dieses Babyphone auf einen Blick, zum Beispiel mit einem Foto deines Kindes. Es erscheint hier, auf der Karte im Dashboard, auf der Elternstation und als Hintergrund auf dem runden Display.</p>
      <img class="current" alt="Bild dieses Babyphones" hidden>
      <div class="editor" hidden>
        <div class="crop">
          <canvas width="466" height="466" tabindex="0" role="img" aria-label="Ausschnitt. Mit den Pfeiltasten verschieben, mit Plus und Minus vergrößern."></canvas>
          <svg viewBox="0 0 466 466" aria-hidden="true">
            <defs><linearGradient id="shade" x1="0" y1="0" x2="0" y2="1"><stop offset=".13" stop-color="#000" stop-opacity=".62"/><stop offset=".22" stop-color="#000" stop-opacity=".25"/><stop offset=".36" stop-color="#000" stop-opacity=".25"/><stop offset=".46" stop-color="#000" stop-opacity=".66"/></linearGradient></defs>
            <rect width="466" height="466" fill="url(#shade)"/>
            <g fill="#fff" text-anchor="middle" font-weight="700"><text x="233" y="258" font-size="52">Alles ruhig</text><text x="233" y="300" font-size="26">34 dB</text></g>
          </svg>
        </div>
        <label class="fine">Größe<input type="range" class="zoom" min="0" max="100" step="1"></label>
        <p class="note">Verschieb das Bild mit dem Finger oder der Maus. So ähnlich sieht es auf dem runden Display aus, hinter der Schrift wird es dort zusätzlich unscharf.</p>
        <div class="buttons"><button class="pill save">Speichern</button><button class="pill cancel">Abbrechen</button></div>
      </div>
      <div class="buttons choose"><label class="pill file"><span></span><input type="file" accept="image/*"></label><button class="pill remove" hidden></button></div>
      <details class="samples">
        <summary>Beispielbilder</summary>
        ${Object.entries(SAMPLES).map(([group, all]) => `<h3>${group}</h3><div class="sample-row">${Object.entries(all).map(([name, label]) => `<button data-sample="${name}"><img alt="" width="84" height="84" loading="lazy" src="${sampleUrl(name)}"><span>${label}</span></button>`).join("")}</div>`).join("")}
      </details>
      <p class="note picture-note" role="status"></p>
    </section>
    <section class="connection">
      <h2>Verbindung</h2>
      <label class="row" data-role="bluetooth"><span>Bluetooth<small>nur für die Babyphone-App und die Elternstation mit eigenem Display</small></span><input type="checkbox" class="switch" role="switch"></label>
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
    <section class="vpn">
      <h2>Von unterwegs</h2>
      <p>Mit WireGuard erreicht das Babyphone Home Assistant auch aus einem fremden WLAN, zum Beispiel bei den Großeltern.</p>
      <label class="row" data-role="wireguard"><span>WireGuard<small>Lass es unterwegs an, sonst verliert Home Assistant das Babyphone. Wieder einschalten geht dann nur in der Babyphone-App oder mit 5 Sekunden OK (BOOT) am Gerät.</small></span><input type="checkbox" class="switch" role="switch"></label>
      <div class="row line" data-role="tunnel"><span>Tunnel<small></small></span><strong class="value"></strong></div>
      <label class="row" data-role="vpn_home"><span>Tunnel in diesem WLAN<small></small></span><input type="checkbox" class="switch" role="switch"></label>
      <details class="access line"><summary>Zugang eintragen</summary>
        <p class="note">Lege in deinem WireGuard-Server, zum Beispiel in UniFi, einen neuen Client nur für dieses Babyphone an und lade die Konfigurationsdatei herunter. Wähle sie hier aus oder füge ihren Text ein.</p>
        <form>
          <label class="pill file">Datei auswählen<input type="file"></label>
          <textarea name="config" rows="7" placeholder="[Interface]&#10;PrivateKey = …" aria-label="Text der WireGuard-Konfiguration" autocapitalize="off" autocomplete="off" autocorrect="off" spellcheck="false" required></textarea>
          <button class="pill">Speichern und einschalten</button>
        </form>
        <button class="pill slim more forget">Zugang vom Babyphone löschen</button>
      </details>
      <p class="note vpn-note" role="status"></p>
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

/** Statt des Mondes, damit man auf einen Blick sieht, was fehlt: durchgestrichenes WLAN oder Mikrofon */
function crossed(kind, x, y, r, sky) {
  const line = (d, width = 0.15, color = "#fff") => `<path d="${d}" fill="none" stroke="${color}" stroke-width="${width}" stroke-linecap="round" stroke-linejoin="round"/>`;
  const shape =
    kind === "wifi"
      ? line("M-.92 -.2A1.3 1.3 0 0 1 .92 -.2M-.58 .16A.82 .82 0 0 1 .58 .16") + '<circle cx="0" cy=".58" r=".14" fill="#fff"/>'
      : '<rect x="-.29" y="-.9" width=".58" height="1.08" rx=".29" fill="#fff"/>' + line("M-.58 -.12A.58 .58 0 0 0 .58 -.12M0 .48V.86M-.3 .86H.3");
  return `<g transform="translate(${x} ${y}) scale(${r})">${shape}${line("M-.74 -.86L.82 .8", 0.42, sky)}${line("M-.8 -.8L.8 .8")}</g>`;
}

const clock = (time) => new Date(time).toLocaleTimeString("de", { hour: "2-digit", minute: "2-digit" });

/** "01:12 Uhr", "gestern, 01:12 Uhr" oder "24.12., 01:12 Uhr" */
function moment(time) {
  const day = (t) => new Date(t).toDateString();
  const date = day(time) === day(Date.now()) ? "" : day(time) === day(Date.now() - DAY) ? "gestern, " : `${new Date(time).toLocaleDateString("de", { day: "2-digit", month: "2-digit" })}, `;
  return `${date}${clock(time)} Uhr`;
}

/** Ohne das "Babyphone" davor, das sagt neben den anderen nichts und braucht Platz */
function short(name) {
  const rest = name.replace(/^babyphone[\s:_-]+/i, "");
  return /\p{L}/u.test(rest) ? rest : name;
}

/** "Mia", "Mia und Emma", "Mia, Emma und Lina" */
const list = (names) => names.join(", ").replace(/, ([^,]*)$/, " und $1");

/** "1 Stunde 40 Minuten" */
function duration(ms) {
  const minutes = Math.floor(ms / 60000);
  const hours = Math.floor(minutes / 60);
  const rest = minutes % 60;
  const h = hours === 1 ? "1 Stunde" : `${hours} Stunden`;
  const m = rest === 1 ? "1 Minute" : `${rest} Minuten`;
  return !hours ? m : !rest || hours > 9 ? h : `${h} ${m}`;
}

const since = (time) => (Date.now() - time < 60000 ? "seit eben" : `seit ${duration(Date.now() - time)}`);

const NUMBERS = ["Kein", "Ein", "Zwei", "Drei", "Vier", "Fünf", "Sechs", "Sieben", "Acht", "Neun", "Zehn", "Elf", "Zwölf"];
const make = (tag, props, ...children) => {
  const el = Object.assign(document.createElement(tag), props);
  el.append(...children);
  return el;
};

const PICTURE = 466; // Punkte, so groß ist das runde Display
const PICTURE_BYTES = 96 * 1024;

/** Der Ausschnitt eines Bildes: verschieben, vergrößern und als kleines JPEG ausgeben */
class Crop {
  constructor(canvas, zoom) {
    this._canvas = canvas;
    this._zoom = zoom;
    this._fingers = new Map();
    zoom.oninput = () => this._scaleTo(this._min * 6 ** (zoom.value / 100));
    canvas.onpointerdown = (e) => {
      canvas.setPointerCapture(e.pointerId);
      this._fingers.set(e.pointerId, e);
    };
    canvas.onpointerup = canvas.onpointercancel = (e) => this._fingers.delete(e.pointerId);
    canvas.onpointermove = (e) => this._drag(e);
    canvas.onwheel = (e) => {
      e.preventDefault();
      this._scaleTo(this._scale * Math.exp(-e.deltaY / 400), ...this._at(e));
    };
    canvas.onkeydown = (e) => {
      const [x, y] = { ArrowLeft: [12, 0], ArrowRight: [-12, 0], ArrowUp: [0, 12], ArrowDown: [0, -12] }[e.key] ?? [];
      const factor = { "+": 1.1, "-": 1 / 1.1 }[e.key];
      if (x === undefined && !factor) return;
      e.preventDefault();
      if (factor) return this._scaleTo(this._scale * factor);
      this._x += x;
      this._y += y;
      this._draw();
    };
  }

  async open(file) {
    const image = new Image();
    const url = URL.createObjectURL(file);
    try {
      image.src = url;
      await image.decode();
      if (!image.naturalWidth || !image.naturalHeight) throw new Error();
    } catch {
      throw new Error("Dieses Bild lässt sich hier nicht öffnen. Nimm ein JPEG oder PNG.");
    } finally {
      URL.revokeObjectURL(url);
    }
    this._image = image;
    this._scale = this._min = PICTURE / Math.min(image.naturalWidth, image.naturalHeight); // immer ohne Rand
    this._x = (PICTURE - image.naturalWidth * this._scale) / 2;
    this._y = (PICTURE - image.naturalHeight * this._scale) / 2;
    this._draw();
  }

  close() {
    this._image = null;
    this._fingers.clear();
  }

  /** Base64. Das Display hat wenig Platz, notfalls wird die Qualität geringer. */
  async jpeg() {
    for (let quality = 0.85; quality > 0.1; quality -= 0.1) {
      const blob = await new Promise((done) => this._canvas.toBlob(done, "image/jpeg", quality));
      if (blob?.type !== "image/jpeg") break;
      if (blob.size <= PICTURE_BYTES) return new Promise((done, failed) => {
        const reader = new FileReader();
        reader.onload = () => done(reader.result.split(",")[1]);
        reader.onerror = failed;
        reader.readAsDataURL(blob);
      });
    }
    throw new Error("Aus diesem Bild lässt sich kein passendes machen. Nimm bitte ein anderes.");
  }

  _at(e) {
    const box = this._canvas.getBoundingClientRect();
    return [((e.clientX - box.left) / box.width) * PICTURE, ((e.clientY - box.top) / box.height) * PICTURE];
  }

  _drag(e) {
    const last = this._fingers.get(e.pointerId);
    if (!last || !this._image) return;
    const others = [...this._fingers.values()].filter((f) => f.pointerId !== e.pointerId);
    this._fingers.set(e.pointerId, e);
    const [ax, ay] = this._at(last);
    const [bx, by] = this._at(e);
    if (others.length) {
      // Zwei Finger: um den anderen herum vergrößern
      const [ox, oy] = this._at(others[0]);
      const before = Math.hypot(ax - ox, ay - oy);
      if (before > 10) this._scaleTo((this._scale * Math.hypot(bx - ox, by - oy)) / before, ox, oy);
      return;
    }
    this._x += bx - ax;
    this._y += by - ay;
    this._draw();
  }

  _scaleTo(scale, x = PICTURE / 2, y = PICTURE / 2) {
    if (!this._image) return;
    scale = Math.max(this._min, Math.min(this._min * 6, scale));
    this._x = x - ((x - this._x) * scale) / this._scale;
    this._y = y - ((y - this._y) * scale) / this._scale;
    this._scale = scale;
    this._draw();
  }

  _draw() {
    if (!this._image) return;
    const w = this._image.naturalWidth * this._scale;
    const h = this._image.naturalHeight * this._scale;
    this._x = Math.min(0, Math.max(PICTURE - w, this._x));
    this._y = Math.min(0, Math.max(PICTURE - h, this._y));
    const pen = this._canvas.getContext("2d");
    pen.fillStyle = "#000"; // hinter durchsichtigen Bildern
    pen.fillRect(0, 0, PICTURE, PICTURE);
    pen.imageSmoothingQuality = "high";
    pen.drawImage(this._image, this._x, this._y, w, h);
    this._zoom.value = (Math.log(this._scale / this._min) / Math.log(6)) * 100;
    fill(this._zoom);
  }
}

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
        make("img", { className: "avatar", alt: "", hidden: true }),
        make("span", { className: "name", textContent: phone.name }),
        jump("Verlauf", '<path d="M2 17l5-7 3.5 4L15 5l5 12"/>', ".history-section"),
        jump("Einstellungen", '<path d="M3 7h8M17 7h2M3 15h2M11 15h8"/><circle cx="14" cy="7" r="2.6"/><circle cx="8" cy="15" r="2.6"/>', ".settings-section"),
      );
    } else top.append(make("img", { className: "avatar", alt: "", hidden: true }), make("span", { className: "name", textContent: phone.name }), this.$(".stat"));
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
    const ids = [...Object.values(this._phone?.entities ?? {}), ...this._others.map((view) => view._phone.entities.batteries)];
    if (old && old.connected === hass.connected && old.themes === hass.themes && ids.every((id) => old.states[id] === hass.states[id])) return;
    this._render();
  }

  /** So viele Handys bekommen gerade keine Mitteilung */
  set silent(count) {
    if (this._phone.silent === count) return;
    this._phone.silent = count;
    this._update();
  }

  /** War zuletzt Elternstation, falls es gerade weg ist */
  set wasParent(value) {
    if (this._phone.parent === value) return;
    this._phone.parent = value;
    this._update();
  }

  /** Hat Strom, denn Home Assistant empfängt es noch über Bluetooth */
  set nearby(value) {
    if (this._phone.nearby === value) return;
    this._phone.nearby = value;
    this._update();
  }

  /** Kennung des Bildes, leer ohne. Das Bild selbst wird nur geholt, wenn sie sich ändert. */
  set picture(version = "") {
    if (this._wantedPicture === version) return;
    this._wantedPicture = version;
    if (!version) return this._setPicture("");
    this._hass.callWS({ type: "babyphone/picture", entry_id: this.entryId }).then(
      ({ data }) => this._wantedPicture === version && this._setPicture(data),
      () => (this._wantedPicture = undefined), // beim nächsten Mal wieder
    );
  }

  _setPicture(base64) {
    this.pictureUrl = base64 && `data:image/jpeg;base64,${base64}`;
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
    station.addEventListener("change", this._update);
    player.views.add(this);
    this._tick();
    this._timer = setInterval(() => this._tick(), 1000);
    this._size = new ResizeObserver(() => this._paint());
    this._size.observe(this.$(".scene"));
    this._loadTrail();
  }

  disconnectedCallback() {
    player.removeEventListener("change", this._update);
    station.removeEventListener("change", this._update);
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

  /** Weg seit, solange es weg ist */
  get awaySince() {
    const time = Date.parse(this._hass.states[this._phone.entities.noise]?.last_changed);
    return this.online || isNaN(time) ? null : time;
  }

  /** Der Zustand jetzt oder, solange das Babyphone weg ist, der letzte bekannte */
  _known(role) {
    return this._state(role)?.state ?? this._last?.[role];
  }

  /** Die letzten Einstellungen aus dem Verlauf von Home Assistant */
  async _loadLast() {
    this._last = {};
    const roles = ["sensitivity", "threshold", "gate", "bluetooth", "wifi", "wifi_saved", "wireguard", "vpn_home"].filter((role) => this._phone.entities[role]);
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
    const on = (role, event, run, note = ".action") => {
      const row = this.$(`[data-role=${role}]`);
      row.hidden = !id[role];
      const el = row.querySelector("input");
      if (event) (el ?? row)[event] = async (e) => {
        this._held.add(role);
        const ok = await this._try(note, () => run(e.target));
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
      return "Misst 10 Sekunden lang, bitte im Zimmer leise sein. Danach steht oben der passende Wert.";
    });
    on("test", "onclick", async () => {
      await this._call("button", "press", { entity_id: id.test });
      if (this._off) return "Das Babyphone tut jetzt so, als würde dein Kind weinen. Die Überwachung ist aus, deshalb schickt Home Assistant keine Mitteilung.";
      if (!this._phone.phones) return "Das Babyphone tut jetzt so, als würde dein Kind weinen. Es ist kein Handy ausgewählt, deshalb kommt keine Mitteilung.";
      if (!this._phone.reports.noise) return "Das Babyphone tut jetzt so, als würde dein Kind weinen. Mitteilungen bei Geräuschen sind ausgeschaltet, deshalb kommt keine.";
      return `Das Babyphone tut jetzt so, als würde dein Kind weinen. Gleich kommt eine Mitteilung aufs Handy.${this._mine ? "" : " Zu hören ist das Weinen nur beim Live-Mithören."}`;
    });
    on("wifi");
    on("tunnel");
    this._bindAccess(on);
    this._bindPicture();
    const actions = this._phone.actions;
    this._bindStation();
    this.$(".add form").onsubmit = (e) => {
      e.preventDefault();
      const form = e.target;
      const { ssid, password } = form;
      this._try(".wifi-note", async () => {
        await this._call("esphome", actions.wlan_hinzufuegen, { ssid: ssid.value, passwort: password.value });
        form.reset();
        return "Gespeichert. Ob das Passwort stimmt, zeigt sich erst, wenn sich das Babyphone dort verbindet.";
      });
    };
    this.$(".connection").hidden = !id.bluetooth && !id.wifi && !actions.wlan_hinzufuegen;
    this.$(".more").onclick = () => {
      this._all = true;
      this._loadHistory();
    };
  }

  _bindStation() {
    const form = this.$(".station-form");
    const choice = this.$(".station-choice");
    form.device.value = station.name;
    const begin = (replace) => {
      choice.hidden = true;
      this._try(".station-note", () => station.begin(this._hass, form.device.value.trim() || station.name, replace));
    };
    form.onsubmit = (e) => {
      e.preventDefault();
      const others = station.others.map((s) => s.name);
      if (!others.length) return begin(false);
      choice.querySelector(".note").textContent = `Es läuft schon eine Elternstation auf: ${list(others)}. Übernimmst du sie, endet sie dort. Startest du zusätzlich, kommt der Ton auf beiden Geräten.`;
      choice.hidden = false;
    };
    this.$(".replace").onclick = () => begin(true);
    this.$(".both").onclick = () => begin(false);
  }

  _renderStations() {
    const key = JSON.stringify([station.others, station.note]);
    if (key === this._stations) return;
    this._stations = key;
    if (!station.others.length) this.$(".station-choice").hidden = true;
    if (station.note) this.$(".station-note").textContent = station.note;
    this.$(".station-list").replaceChildren(
      ...station.others.map((s) => {
        const end = make("button", { className: "pill slim", textContent: "Beenden" });
        end.setAttribute("aria-label", `Elternstation ${s.name} beenden`);
        end.onclick = () => this._try(".station-note", () => station.end(this._hass, s.id));
        return make("div", { className: "row line" }, make("span", { textContent: s.name }, make("small", { textContent: s.missing ? "meldet sich nicht" : "läuft" })), end);
      }),
    );
  }

  async _try(note, run) {
    const el = this.$(note);
    try {
      const text = await run(); // die Aktionen von Home Assistant antworten mit einem Objekt
      el.textContent = typeof text === "string" ? text : "";
      return true;
    } catch (err) {
      el.textContent = err.message || "Das hat nicht geklappt.";
      return false;
    }
  }

  get _mine() {
    return player.entryId === this._phone.entry_id;
  }

  /** Ein Gerät mit Display, das gerade selbst einem Babyphone zuhört. Sein Mikrofon ist dann aus. */
  get parent() {
    const role = this._state("role")?.state;
    return role ? role === "Elternstation" : Boolean(this._phone.parent);
  }

  /** Ein Gerät mit Display, an dem noch niemand „Babyphone“ gewählt hat. Auch dann ist das Mikrofon aus. */
  get _unset() {
    return this._state("role")?.state === "Nicht gewählt";
  }

  /** Name des Babyphones, dem es zuhört */
  get _baby() {
    const host = this._state("baby")?.state;
    return host ? this._phone.hosts?.[host] ?? host : "";
  }

  get mood() {
    if (this._hass.connected === false) return "lost";
    if (this.parent) return "parent";
    if (!this._state("noise")) return this._off ? "gone" : "lost"; // ausgesteckt ist dann keine Störung
    if (this.loud) return "sound"; // auch beim Mithören, sonst fiele es nicht auf
    if (this._mine) return "listening";
    if (this._off) return "off";
    return this._micFault ? "mic" : "calm";
  }

  /** Gerade laut oder eben gemeldet */
  get loud() {
    const last = this._state("reported");
    return this._state("noise")?.state === "on" || Boolean(last && Date.now() - Date.parse(last.state) < JUST);
  }

  get _micFault() {
    return this._state("mic_fault")?.state === "on" || this._unset;
  }

  /** Überwachung ausgeschaltet */
  get _off() {
    return this._state("notify")?.state === "off";
  }

  _text(mood) {
    const noise = this._hass.states[this._phone.entities.noise];
    const last = this._state("reported");
    const live = player.status.startsWith("Verbinde") ? "Der Ton kommt gleich."
      : player.status === "Zum Hören tippen" ? "Der Browser spielt den Ton erst nach einem Tipp ab." : player.status;
    switch (mood) {
      case "parent":
        return !this.online ? "" : this._baby ? `${this._state("threshold") ? "Hört bei" : "Sucht gerade"} „${this._baby}“${this._state("threshold") ? " zu" : ""}` : "Noch mit keinem Babyphone gekoppelt";
      case "calm":
        return since(Math.max(Date.parse(noise.last_changed), last ? Date.parse(last.state) : 0));
      case "sound":
        if (this._mine) return live === "Live" ? "Du hörst live mit." : live;
        return noise.state === "on" ? "Gerade ist es laut" : "Gerade eben";
      case "listening":
        return live === "Live" ? "Live aus dem Zimmer" : live;
      case "mic":
        if (this._unset) return "Es überwacht noch nicht. Wähle am Gerät „Babyphone“ oder „Elternstation“.";
        return "Das Babyphone ist da, hört aber nichts. Zieh den Stecker und steck ihn wieder ein.";
      case "lost":
        if (this._hass.connected === false) return "Home Assistant ist gerade nicht erreichbar.";
        return this._phone.nearby ? "Das Babyphone hat Strom, kommt aber nicht ins WLAN." : "Home Assistant sucht weiter.";
      default:
        return "";
    }
  }

  /** Unter dem Titel steht immer, ob das Babyphone da ist */
  _renderState() {
    const online = this.online;
    const away = this.awaySince;
    const text = online ? "Verbunden"
      : this._hass.connected === false ? "Verbindung unbekannt"
      : `Nicht verbunden${away && this._full ? ` seit ${moment(away)}` : ""}`;
    const el = this.$(".stat");
    el.classList.toggle("online", online);
    if (el.lastChild.textContent !== text) el.lastChild.textContent = text;
  }

  _hint(mood) {
    if (mood === "parent") {
      const baby = this._others.some((view) => view._phone.name === this._baby && view.online && !view._off && view._phone.phones && view._phone.reports?.noise);
      return `Das eigene Mikrofon ist dabei aus. Von hier kommen weder Ton noch Mitteilungen.${baby ? ` Geräusche meldet „${this._baby}“.` : ""}`;
    }
    if (this._off) return `Home Assistant meldet sich nicht, wenn dein Kind weint.${this._micFault ? " Das Mikrofon liefert gerade keinen Ton." : ""}`;
    if (!this._phone.phones) return `Kein Handy ausgewählt.${this._full ? " Du bekommst keine Mitteilungen. Auswählen kannst du es unter Einstellungen > Geräte & Dienste > Babyphone." : ""}`;
    if (this._phone.silent) return this._phone.phones === 1 ? "Mitteilungen kommen auf dem Handy nicht an." : "Mitteilungen kommen nicht auf allen Handys an.";
    if (!this._full) return "";
    if (this._mine && this._micFault) return "Das Mikrofon liefert keinen Ton. Du hörst deshalb nichts aus dem Zimmer.";
    if (mood !== "lost" || this._hass.connected === false) return "";
    return this._phone.nearby ? "Ist das WLAN zu Hause an? Haben sich Name oder Passwort geändert?" : "Steckt das Babyphone noch im Strom? Ist das WLAN zu Hause an?";
  }

  _notifyText(on) {
    if (!on) return "Aus, nur eine Info beim Anschließen";
    const { noise, fault } = this._phone.reports;
    if (!this._phone.phones) return "An, aber ohne Handy";
    return noise && fault ? "An, meldet Geräusche und Ausfälle" : noise ? "An, meldet nur Geräusche" : fault ? "An, meldet nur Ausfälle" : "An, aber alle Meldungen sind abgewählt";
  }

  _render() {
    if (!this._phone) return;
    const mood = this.mood;
    const day = this._hass.themes?.darkMode === false;
    const look = (this._look = LOOKS[mood === "calm" || mood === "off" || mood === "parent" ? (day ? "day" : "night") : mood === "mic" ? "lost" : mood]);
    for (const [name, key] of [["sky", "sky"], ["ink", "ink"], ["front", "front"], ["button", "button"], ["button-ink", "buttonInk"]])
      this._page.style.setProperty(`--${name}`, look[key]);
    // Nur bei Änderung schreiben, sonst liest der Screenreader es jedes Mal vor
    const set = (selector, text) => {
      const el = this.$(selector);
      if (el.textContent !== text) el.textContent = text;
    };
    const heard = mood !== "listening" || player.status.startsWith("Live");
    set(".title", heard ? TITLES[mood] : player.status.startsWith("Verbinde") ? "Verbinde …" : "Noch kein Ton");
    this._renderState();
    const text = this._text(mood);
    set(".sub", text);
    this.$(".sub").hidden = !text;
    const hint = this._hint(mood);
    set(".hint", hint);
    this.$(".hint").hidden = !hint;
    const elsewhere = this._full ? station.elsewhere() : "";
    set(".stations", elsewhere);
    this.$(".stations").hidden = !elsewhere;

    this._renderBatteries();

    const button = this.$(".listen");
    set(".listen", !this._mine ? "Live mithören" : player.status === "Zum Hören tippen" ? player.status : "Live mithören beenden");
    button.disabled = !this._mine && !this.online;
    button.hidden = mood === "parent" && !this._mine;
    const notify = this.$(".notify");
    const on = this._state("notify")?.state === "on";
    notify.hidden = !this._state("notify") || mood === "parent";
    if (notify.getAttribute("aria-checked") !== String(on)) notify.setAttribute("aria-checked", on);
    set(".notify small", this._notifyText(on));
    this.$(".volume").hidden = !this._mine;
    this._renderPicture();
    this._renderPhones();
    this._paint();
    if (this._full) this._renderSettings(this._state("reported"));
  }

  /** Die anderen Babyphones der Seite */
  get _others() {
    return (this._views ?? []).filter((view) => view !== this);
  }

  /** Akkus, die dieses Babyphone kennt: der eigene und die seiner Elternstationen */
  get _reported() {
    return batteries((this.online && this._state("batteries")?.state) || "");
  }

  /**
   * Eine Elternstation meldet ihren Akku dem Babyphone, an dem sie hängt. Hat sie hier eine eigene Seite, gehört er
   * dorthin. Auf der Karte ist nur Platz für das, was jemanden angeht.
   */
  _renderBatteries() {
    const { display, displays = {} } = this._phone;
    const elsewhere = new Set(this._others.map((view) => view._phone.display));
    const parent = !this._phone.entities.role || this.parent; // ältere Firmware nennt ihre Rolle nicht
    const mine = display && parent ? this._others.flatMap((view) => view._reported).find((battery) => battery.id === display) : undefined;
    const shown = [
      ...(mine ? [{ ...mine, name: "Akku" }] : []),
      ...this._reported
        .filter((battery) => !elsewhere.has(battery.id) && !(mine && battery.id === "own"))
        .map((battery) => ({ ...battery, name: displays[battery.id] ?? battery.name })),
    ].filter((battery) => this._full || battery.bad);
    const value = JSON.stringify(shown);
    if (value === this._batteries) return;
    this._batteries = value;
    const list = this.$(".batteries");
    list.replaceChildren(
      ...shown.map((battery) =>
        make("li", { className: battery.bad ? "bad" : "", innerHTML: batterySvg(battery) }, make("span", { textContent: `${battery.name}: ${battery.text}` })),
      ),
    );
    list.hidden = !shown.length;
  }

  _renderPhones() {
    if (!this._views || this._views.length < 2 || this.hidden) return;
    const moods = this._views.map((view) => view.mood);
    const online = this._views.map((view) => view.online);
    const key = this._views.map((view, i) => [moods[i], online[i], view._mine, view._micFault, view.parent, view._phone.name, view._wantedPicture, Boolean(view.pictureUrl)]).join();
    const nav = this.$(".phones");
    nav.hidden = false;
    if (key === this._moods) return;
    this._moods = key;
    // Knöpfe behalten, sonst verliert die Tastatur den Fokus
    if (nav.children.length !== this._views.length)
      nav.replaceChildren(...this._views.map((view) => make("button", {}, make("img", { className: "avatar", alt: "" }), make("i", {}), make("span", {}, make("span", {}), make("small", {})))));
    const chosen = nav.children[this._views.indexOf(this)];
    if (!this._centered) {
      this._centered = true; // das gewählte soll zu sehen sein, auch wenn es weiter rechts steht
      requestAnimationFrame(() => (nav.scrollLeft = chosen.offsetLeft - (nav.clientWidth - chosen.offsetWidth) / 2));
    }
    this._views.forEach((view, i) => {
      const button = nav.children[i];
      const text = !online[i] ? "Nicht verbunden"
        : moods[i] === "sound" ? (view._mine ? "Geräusch, du hörst live mit" : "Geräusch erkannt")
        : moods[i] === "parent" ? TITLES.parent : moods[i] === "listening" ? "Du hörst live mit" : view._micFault ? TITLES.mic : "Verbunden";
      show(button.querySelector("img"), view.pictureUrl);
      button.className = `${moods[i]} ${online[i] ? "online" : ""}`;
      button.onclick = () => this._choose(view);
      button.querySelector("span span").textContent = short(view._phone.name);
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
    const symbol = !this.online ? "wifi" : this._micFault && mood !== "parent" ? "mic" : "";
    const flat = Boolean(symbol);
    const clamp = (db) => Math.max(30, Math.min(90, db));
    // 30 dB liegen unten, je dB geht es ein Stück hinauf
    const head = this.$(".head");
    const text = head.offsetTop + head.offsetHeight; // darunter ist Platz fürs Bild
    const floor = small ? h * (this._mine ? 0.5 : 0.61) : Math.min(h * 0.72, this.$(".controls").offsetTop - 8);
    const rise = small ? h * 0.005 : Math.min(h * 0.006, (floor - text - 24) / 60); // auch der lauteste Wert bleibt unter der Schrift
    const y = (db) => floor - (clamp(db) - 30) * rise;
    const points = Math.max(31, Math.round(w / 13));
    const far = Array.from({ length: points }, (_, i) => floor - h * (0.05 + 0.02 * Math.sin(i / 3.1) + 0.012 * Math.sin(i / 1.3 + 1)));
    const trail = [...Array(TRAIL - this._trail.length).fill(34), ...this._trail];
    const now = trail.at(-1);
    // Rechts bleibt der letzte Wert bis zum Rand stehen
    const front = flat ? Array.from({ length: points }, (_, i) => floor + h * (0.01 - 0.006 * Math.sin(i / 4))) : [...trail.slice(13), ...Array(13).fill(now)].map(y);

    const wide = w > 900;
    const room = floor - text;
    const r = small ? (w < 380 ? 34 : 44) : wide ? 92 : Math.min(symbol ? room * 0.36 : room * 0.5, mood === "sound" ? 66 : 84);
    const mx = small ? w - (symbol ? 46 : this._mine ? 2 * r + 24 : r + 34) : w * (!wide ? 0.41 : mood === "calm" || mood === "listening" ? 0.68 : 0.8); // neben langen Titeln
    const my = small ? 92 : wide ? h * (symbol ? 0.4 : 0.34) : symbol ? text + room * 0.46 : Math.max(h * 0.45, text + r + 12);
    let art = "";
    if (this._mine && !symbol && (!small || (w >= 330 && mood !== "sound")))
      for (const k of [1.31, 1.64, 1.98]) {
        const R = r * k;
        art += `<path d="M${mx + R * 0.81} ${my - R * 0.59}A${R} ${R} 0 0 1 ${mx + R * 0.81} ${my + R * 0.59}" fill="none" stroke="${look.moon}" stroke-width="${small ? 4 : 7}" stroke-linecap="round"/>`;
      }
    if (!symbol && (!small || (w >= 330 && mood !== "sound")))
      art += look === LOOKS.day ? `<circle cx="${mx}" cy="${my}" r="${r}" fill="${look.moon}"/>` : `<path d="${moonPath(mx, my, r)}" fill="${look.moon}"/>`;
    art += `<path d="${ridge(far, w, h)}" fill="${look.back}"/><path d="${ridge(front, w, h)}" fill="${look.front}"/>`;
    // Mit Rand in Himmelsfarbe, beim hellen Himmel dunkel
    if (symbol && (!small || w >= 330)) art += crossed(symbol, mx, my, r * (small ? 0.65 : 1), look.sky).replaceAll("#fff", look.ink);

    const threshold = Number(this._state("threshold")?.state);
    const scale = !flat && mood !== "parent" && mood !== "listening" && !(small && this._mine);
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

  /** Das Bild: auswählen, zuschneiden, speichern. Verkleinert wird es hier im Browser. */
  _bindPicture() {
    const editor = this.$(".editor");
    const crop = new Crop(this.$(".crop canvas"), this.$(".zoom"));
    const note = ".picture-note";
    const edit = (open) => {
      this._cropping = open;
      if (!open) crop.close();
      editor.hidden = !open;
      this.$(".choose").hidden = this.$(".samples").hidden = open;
      this._renderPicture();
    };
    const send = async (data) => {
      const { version, sent } = await this._hass.callWS({ type: "babyphone/picture_set", entry_id: this.entryId, data });
      this._wantedPicture = version;
      this._setPicture(data);
      return sent;
    };
    const file = this.$(".picture-section [type=file]");
    file.onchange = () => {
      const [chosen] = file.files;
      file.value = "";
      if (chosen) this._try(note, async () => {
        await crop.open(chosen);
        edit(true);
      });
    };
    this.$(".samples").onclick = ({ target }) => {
      const name = target.closest("[data-sample]")?.dataset.sample;
      if (name) this._try(note, async () => {
        const answer = await fetch(sampleUrl(name)).catch(() => undefined);
        if (!answer?.ok) throw new Error("Das Beispielbild ließ sich nicht laden. Versuch es noch einmal.");
        await crop.open(await answer.blob());
        edit(true);
        editor.scrollIntoView({ block: "nearest" });
      });
    };
    this.$(".cancel").onclick = () => edit(false);
    const save = this.$(".save");
    save.onclick = async () => {
      save.disabled = true;
      this.$(note).textContent = "Wird gespeichert …";
      await this._try(note, async () => {
        const sent = await send(await crop.jpeg());
        edit(false);
        if (sent) return "Gespeichert. Das runde Display zeigt es, sobald es über WLAN mit dem Babyphone verbunden ist.";
        if (this.online && !this._phone.actions.bild_senden) return "Gespeichert, aber nur in Home Assistant. Für das runde Display braucht das Babyphone eine neuere Firmware.";
        return "In Home Assistant gespeichert. Zum Babyphone kommt es, sobald das wieder erreichbar ist.";
      });
      save.disabled = false;
    };
    const remove = this.$(".remove");
    const ask = (sure) => {
      remove.classList.toggle("sure", sure);
      remove.textContent = sure ? "Wirklich löschen?" : "Löschen";
    };
    ask(false);
    remove.onblur = () => ask(false);
    remove.onclick = () => {
      if (!remove.classList.contains("sure")) return ask(true);
      ask(false);
      this._try(note, async () => {
        await send("");
        return "Gelöscht.";
      });
    };
  }

  /** Überall, wo das Bild steht, außer in der Auswahl oben */
  _renderPicture() {
    const url = this.pictureUrl ?? "";
    show(this.$(".top .avatar"), url);
    if (!this._full) return;
    show(this.$(".current"), this._cropping ? "" : url);
    this.$(".remove").hidden = !url;
    this.$(".choose .file span").textContent = url ? "Anderes Bild auswählen" : "Bild auswählen";
  }

  /** WireGuard: Der Zugang geht direkt ans Babyphone, Home Assistant speichert ihn nicht */
  _bindAccess(on) {
    const { entities: id, actions } = this._phone;
    this.$(".vpn").hidden = !id.wireguard && !actions.wireguard_einrichten;
    on("wireguard", "onchange", async (el) => {
      const wanted = el.checked;
      await this._call("switch", wanted ? "turn_on" : "turn_off", { entity_id: id.wireguard });
      if (!wanted) return "Ausgeschaltet.";
      // Ohne Zugang bleibt der Schalter aus, einen Fehler meldet ESPHome dabei nicht
      await new Promise((done) => setTimeout(done, 1500));
      if (this._state("wireguard")?.state === "off") throw new Error("Trag zuerst den Zugang ein.");
      return "Eingeschaltet.";
    }, ".vpn-note");
    on("vpn_home", "onchange", async (el) => {
      const home = !el.checked; // die Entität heißt andersherum "in diesem WLAN aus"
      await this._call("switch", home ? "turn_on" : "turn_off", { entity_id: id.vpn_home });
      return home ? "Gespeichert. Hier bleibt WireGuard aus, überall sonst geht es von selbst an." : "Gespeichert. WireGuard läuft jetzt auch hier.";
    }, ".vpn-note");
    const form = this.$(".access form");
    const { config } = form;
    const file = form.querySelector("[type=file]");
    file.onchange = async () => {
      const [chosen] = file.files;
      file.value = ""; // dieselbe Datei soll sich noch einmal wählen lassen
      if (chosen) this._try(".vpn-note", async () => {
        if (chosen.size > 2048) throw new Error("Das ist keine WireGuard-Konfiguration.");
        config.value = await chosen.text();
        return "Datei gelesen. Tippe jetzt auf „Speichern und einschalten“.";
      });
    };
    form.onsubmit = (e) => {
      e.preventDefault();
      this._try(".vpn-note", async () => {
        if (!/PrivateKey/i.test(config.value) || !/Endpoint/i.test(config.value))
          throw new Error("Das ist keine WireGuard-Konfiguration. Füge den ganzen Text der Datei ein.");
        await this._call("esphome", actions.wireguard_einrichten, { konfiguration: config.value });
        form.reset();
        this.$(".access").open = false;
        return "Gespeichert und eingeschaltet. Das Babyphone startet kurz neu.";
      });
    };
    const forget = this.$(".forget");
    const ask = (sure) => {
      forget.classList.toggle("sure", sure);
      forget.textContent = sure ? "Wirklich löschen?" : "Zugang vom Babyphone löschen";
    };
    forget.onblur = () => ask(false);
    forget.onclick = () => {
      if (!forget.classList.contains("sure")) return ask(true);
      ask(false);
      this._try(".vpn-note", async () => {
        await this._call("esphome", actions.wireguard_entfernen, {});
        return "Gelöscht. Das Babyphone startet kurz neu. Lösche den Client auch in deinem WireGuard-Server.";
      });
    };
  }

  _renderSettings(last) {
    this._renderStations();
    const online = this.online;
    if (!online && !this._last && this._hass.connected !== false) this._loadLast();
    if (online) this._last = null; // beim nächsten Ausfall neu holen
    const away = this.$(".away");
    away.hidden = online;
    const known = this._known("sensitivity") !== undefined || this._known("threshold") !== undefined;
    const text = this._phone.nearby
      ? "Trag das WLAN unter Einstellungen > Geräte & Dienste neu ein. Dort erscheint das Babyphone als neues Gerät „Improv via BLE“."
      : `${known ? "Du siehst die letzten bekannten Einstellungen. Ändern kannst du sie" : "Einstellungen kannst du ändern"}, sobald das Babyphone wieder da ist.`;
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
    const parent = this.mood === "parent";
    for (const role of ["tune", "test", "gate"]) this.$(`[data-role=${role}]`).hidden = parent;
    // Der eigene Verlauf wäre leer und sähe nach einer ruhigen Nacht aus
    for (const hidden of [".history-section", ".station-section", "[aria-label=Verlauf]"]) this.$(hidden)?.toggleAttribute("hidden", parent);
    const whose = this.$(".whose");
    whose.hidden = !parent;
    whose.textContent = !parent ? "" : this._state("threshold") ? `Gilt für „${this._baby}“ und wird dort geändert.` : "Ändern geht nur, solange diese Elternstation mit ihrem Babyphone verbunden ist.";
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
    each("wireguard", (_row, value, el) => (el.checked = value === "on"));
    each("vpn_home", (row, value, el) => {
      row.hidden = !this._phone.entities.vpn_home || this._known("wireguard") !== "on";
      el.checked = value === "off";
      const wifi = this._known("wifi");
      row.querySelector("small").textContent = `${wifi ? `Gerade ist es in „${wifi}“. ` : ""}Schalte ihn aus, wenn das dein Heimnetz ist und Home Assistant hier auch ohne Tunnel erreichbar ist.`;
    });
    each("tunnel", (row, value) => {
      // Im Heimnetz ist der Tunnel mit Absicht aus
      const on = this._known("wireguard") === "on" && this._known("vpn_home") !== "on";
      row.hidden = !this._phone.entities.tunnel || !on;
      row.querySelector(".value").textContent = !online ? "unbekannt" : value === "on" ? "Verbunden" : "Nicht verbunden";
      row.querySelector("small").textContent = online && value !== "on" ? "Zu Hause ist das normal, viele Router lassen ihn von innen nicht zu." : "";
    });
    const access = this.$(".access");
    access.classList.toggle("stale", !online);
    access.inert = !online;
    access.hidden = online && !this._phone.actions.wireguard_einrichten;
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

const STATION_STYLE = `
  :host { position: fixed; inset: 0; z-index: 100; display: block; background: #090b1a; color: #fff; font-family: Gabarito, ui-rounded, system-ui, sans-serif; font-weight: 500;
    font-size: 18px; line-height: 1.3; -webkit-font-smoothing: antialiased; }
  [hidden] { display: none !important; }
  .page { display: flex; flex-direction: column; gap: 14px; height: 100%; box-sizing: border-box; transition: opacity .8s; overflow-y: auto;
    padding: calc(16px + var(--inset-top, 0px)) calc(20px + var(--inset-right, 0px)) calc(16px + var(--inset-bottom, 0px)) calc(20px + var(--inset-left, 0px)); }
  .page.dim { opacity: .4; }
  button { font: inherit; font-weight: 700; color: inherit; border: 0; cursor: pointer; min-height: 48px; padding: 0 20px; border-radius: 24px; background: rgba(255,255,255,.16); }
  :focus-visible { outline: 3px solid currentColor; outline-offset: 3px; }
  header, footer { display: flex; align-items: center; gap: 14px; flex-wrap: wrap; }
  header b { flex: 1; font-weight: 700; }
  footer label { display: flex; align-items: center; gap: 12px; flex: 1 1 220px; font-weight: 700; }
  footer input { flex: 1; min-width: 0; accent-color: ${C.butter}; height: 44px; }
  .idle { flex: 1; min-height: 130px; display: grid; place-content: center; text-align: center; }
  .idle time { font-size: clamp(72px, 20vw, 170px); line-height: 1; font-weight: 700; letter-spacing: -.03em; font-variant-numeric: tabular-nums; color: #aeb4e6; }
  .idle p { margin: 6px 0 0; font-size: 26px; font-weight: 700; color: #aeb4e6; }
  .tiles { display: flex; flex-wrap: wrap; gap: 14px; }
  .tiles.big { flex: 1; }
  .tile { flex: 1 1 200px; min-width: 0; box-sizing: border-box; padding: 16px 20px; border-radius: 26px; background: #1a1f45; }
  .tile strong { display: block; font-size: 22px; font-weight: 700; overflow-wrap: anywhere; line-height: 1.1; }
  .tile span { display: block; margin-top: 4px; }
  .tile button { margin-top: 12px; }
  .tile img { display: block; width: 52px; height: 52px; margin-bottom: 10px; border-radius: 50%; }
  .big .tile img { width: clamp(96px, 30cqw, 220px); height: auto; aspect-ratio: 1; margin-bottom: 16px; }
  .tile.off { background: #17192b; color: #aab; }
  .big .tile { flex: 1 1 320px; display: flex; flex-direction: column; align-items: flex-start; justify-content: center; padding: 28px; container-type: inline-size; }
  .big .tile strong { font-size: 44px; font-size: clamp(32px, 15cqw, 104px); letter-spacing: -.02em; }
  .big .tile span { font-size: clamp(20px, 3vw, 30px); font-weight: 700; margin-top: 10px; }
  .loud { background: ${C.alarm}; color: ${C.ink}; }
  .after { background: #7a4a1c; }
  .bad { background: ${C.danger}; }
  .bad button { background: #fff; color: ${C.dangerHill}; }
  .tap { flex: 1; font-size: clamp(30px, 6vw, 56px); line-height: 1.15; border-radius: 34px; background: ${C.butter}; color: ${C.ink}; padding: 24px; }
  .tap small { display: block; margin-top: 12px; font-size: 20px; font-weight: 500; }
  .note { margin: 0; font-size: 16px; }
`;

/** Bildschirm der Elternstation: dunkel, solange es ruhig ist, und groß, wenn etwas ist */
class BabyphoneStation extends HTMLElement {
  views = [];
  _until = new Map(); // so lange läuft der Ton
  _bad = new Map(); // seit wann etwas gestört ist
  _mute = new Map(); // seit wann es laut ist, aber kein Ton ankommt
  _accepted = new Set(); // hier hat jemand den Warnton ausgeschaltet
  _update = () => this._render();

  constructor() {
    super();
    this.attachShadow({ mode: "open" }).innerHTML = `<style>${STATION_STYLE}</style><div class="page">
      <header><b></b><time></time></header>
      <button class="tap">Hier tippen, damit Ton kommt<small>Bis dahin ist die Elternstation stumm.</small></button>
      <div class="tiles big"></div>
      <div class="idle"><time></time><p></p></div>
      <div class="tiles rest"></div>
      <p class="note" role="status"></p>
      <footer><label>Lautstärke<input type="range" min="0" max="30" step="1"></label><button class="test">Testton</button><button class="end">Beenden</button></footer>
    </div>`;
    this.$("header b").textContent = `Elternstation: ${station.name}`;
    const gain = this.$("input");
    gain.value = station.gain;
    gain.oninput = () => station.setGain(Number(gain.value));
    this.$(".tap").onclick = () => station.unlock();
    this.$(".test").onclick = () => {
      station.chime();
      this._say("Das war der Testton. Hast du ihn gehört? Sonst stell das Gerät lauter.");
    };
    const end = this.$(".end");
    end.onclick = () => {
      if (end.textContent !== "Beenden") return station.end(this.hass).catch(() => {});
      end.textContent = "Wirklich beenden?";
      setTimeout(() => (end.textContent = "Beenden"), 5000);
    };
    this.addEventListener("pointerdown", () => (this._touched = Date.now()));
    if (!station.blocked) this._say("Hast du den Testton gehört? Sonst stell das Gerät lauter. Lass diese Seite offen.");
  }

  $(selector) {
    return this.shadowRoot.querySelector(selector);
  }

  _say(text) {
    this._said = Date.now();
    this.$(".note").textContent = text;
  }

  connectedCallback() {
    this._touched = Date.now();
    this._timer = setInterval(() => this._tick(), 1000);
    station.addEventListener("change", this._update);
    this._awake = () => this._stayAwake();
    document.addEventListener("visibilitychange", this._awake);
    this._stayAwake();
    if (this.hass) this._tick();
  }

  disconnectedCallback() {
    clearInterval(this._timer);
    station.removeEventListener("change", this._update);
    document.removeEventListener("visibilitychange", this._awake);
    this._lock?.release().catch(() => {});
    this._lock = null;
    station.silence(); // ohne diese Seite auch kein Lebenszeichen, Home Assistant warnt dann die Handys
  }

  /** Hält den Bildschirm an, wo der Browser das kann */
  async _stayAwake() {
    if (document.hidden || (this._lock && !this._lock.released)) return;
    try {
      this._lock = await navigator.wakeLock.request("screen");
    } catch {
      this._lock = null;
    }
    if (!this.isConnected) this._lock?.release().catch(() => {});
  }

  _tick() {
    const now = Date.now();
    const connected = this.hass.connected !== false;
    if (!connected) this._lostAt ??= now;
    else if (this._lostAt) {
      this._lostAt = null;
      this._settle = now + SETTLE;
    }
    if (station.blocked) station._ctx?.resume(); // nach einem Anruf geht es oft von selbst weiter
    this.trouble = [];
    if (!connected) this.trouble.push({ id: "", kind: "ha", title: "Keine Verbindung zu Home Assistant", since: this._lostAt, wait: 60000 });
    for (const view of this.views) {
      const id = view.entryId;
      const on = !view._off && !view.parent;
      if (connected && on && view.online && view.loud) this._until.set(id, now + HOLD);
      if (on && view.online && this._until.get(id) > now) station.play(this.hass, id);
      else if (connected) station.quiet(id);
      const fault = !connected || !on ? null : !view.online ? (now > (this._settle ?? 0) ? "wifi" : null) : view._micFault ? "mic" : null;
      if (!fault) {
        if (connected) this._bad.delete(id);
        if (connected) this._checkSound(view, now);
        else this._mute.delete(id);
        continue;
      }
      this._mute.delete(id);
      if (!this._bad.has(id)) this._bad.set(id, view.awaySince ?? now);
      this.trouble.push({
        id, kind: fault, wait: 10000, since: this._bad.get(id),
        title: short(view._phone.name),
        text: fault === "mic" ? "Mikrofon ohne Ton" : view._phone.nearby ? "Hat Strom, kommt aber nicht ins WLAN" : "Keine Verbindung",
      });
    }
    for (const id of [...station.players.keys()]) if (!this.views.some((view) => view.entryId === id)) station.quiet(id);
    for (const key of this._accepted) if (!this.trouble.some((x) => x.id + x.kind === key)) this._accepted.delete(key);
    if (this.trouble.some((x) => !this._accepted.has(x.id + x.kind) && now - x.since > x.wait) && now - (this._beeped ?? 0) > BEEP) {
      this._beeped = now;
      station.alarm();
    }
    station.beat(this.hass);
    this._render();
  }

  /** Es ist laut, aber hier ist nichts zu hören: Dann weckt wenigstens der Warnton */
  _checkSound(view, now) {
    const id = view.entryId;
    const one = station.players.get(id);
    if (!one || one.status.startsWith("Live")) return this._mute.delete(id);
    if (!this._mute.has(id)) {
      if (!view.loud) return; // nach dem Geräusch darf der Ton fehlen
      this._mute.set(id, now);
    }
    const since = this._mute.get(id);
    if (now - since < MUTE) return;
    const why = !one.status || one.status.startsWith("Verbinde") ? "Der Ton kommt nicht an." : one.status;
    this.trouble.push({ id, kind: "mute", wait: 0, since, title: short(view._phone.name), text: "Geräusch erkannt, aber hier kommt kein Ton", more: `${why} Sieh bitte nach deinem Kind.` });
  }

  _render() {
    if (!this.hass || !this.trouble) return;
    const now = Date.now();
    const tap = station.blocked;
    const calm = !this.trouble.length && !this.views.some((view) => this._until.get(view.entryId) > now);
    const watched = this.views.filter((view) => !view._off && !view.parent);
    this.$(".tap").hidden = !tap;
    this.$(".big").hidden = calm;
    this.$(".idle").hidden = !calm || tap;
    this.$("header time").hidden = calm && !tap;
    for (const el of this.shadowRoot.querySelectorAll("time")) el.textContent = clock(now);
    this.$(".idle p").textContent = watched.length ? "Alles ruhig" : "Kein Babyphone wird überwacht";
    this.$(".page").classList.toggle("dim", calm && !tap && watched.length > 0 && now - this._touched > 30000);
    if (this._said && now - this._said > 12000) {
      this._said = 0;
      this.$(".note").textContent = "";
    }
    if (!this._said) this.$(".note").textContent = this._lock ? "" : "Der Bildschirm kann ausgehen. In der Home-Assistant-App hält ihn der Kiosk-Modus an, sonst die Einstellungen des Geräts.";

    const big = [];
    const rest = [];
    for (const { id, kind, title, text, more, since: from } of this.trouble) {
      const key = id + kind;
      big.push({ id: `bad-${key}`, kind: "bad", title, text: `${text ? `${text}, ` : ""}seit ${moment(from)}`, more, button: this._accepted.has(key) ? "" : "Warnton aus", press: () => this._accepted.add(key) });
    }
    for (const view of this.views) {
      const id = view.entryId;
      const title = short(view._phone.name);
      const one = station.players.get(id);
      if (view.parent || this.trouble.some((x) => x.id === id)) continue;
      if (view._off)
        rest.push({ id, kind: "off", title, text: "Überwachung aus, hier kommt kein Ton", button: view.online ? "Einschalten" : "", press: () => view._call("switch", "turn_on", { entity_id: view._phone.entities.notify }).catch(() => {}) });
      else if (this._until.get(id) > now) {
        const level = Number(view._state("level")?.state);
        const sound = tap ? "Zum Hören oben tippen" : !one || one.status.startsWith("Verbinde") ? "Der Ton kommt gleich" : one.status === "Live" ? "Du hörst live mit" : one.status;
        big.push({ id, kind: view.loud ? "loud" : "after", title, text: `${view.loud ? "Geräusch erkannt" : "Wieder ruhig"}${level ? `, ${Math.round(level)} dB` : ""}`, more: sound });
      } else rest.push({ id, kind: "", title, text: view.online ? "Verbunden, ruhig" : "Verbindung wird gesucht" });
    }
    this._tiles(this.$(".big"), big);
    this._tiles(this.$(".rest"), rest);
  }

  /** Kacheln behalten, damit ein Tipp auf einen Knopf nicht ins Leere geht */
  _tiles(box, tiles) {
    const old = new Map([...box.children].map((el) => [el.dataset.id, el]));
    const wanted = tiles.map(({ id, kind, title, text, more = "", button = "", press }) => {
      const el = old.get(id) ?? make("div", {}, make("img", { alt: "" }), make("strong", {}), make("span", {}), make("span", {}), make("button", {}));
      const [image, name, line, second, action] = el.children;
      show(image, this.views.find((view) => id.includes(view.entryId))?.pictureUrl);
      el.dataset.id = id;
      el.className = `tile ${kind}`;
      for (const [node, value] of [[name, title], [line, text], [second, more], [action, button]]) {
        if (node.textContent !== value) node.textContent = value;
        node.hidden = !value;
      }
      action.onclick = () => {
        press?.();
        this._render();
      };
      return el;
    });
    if (wanted.length !== box.children.length || wanted.some((el, i) => box.children[i] !== el)) box.replaceChildren(...wanted);
  }
}

const TOAST_STYLE = `
  .toasts { position: sticky; top: 0; z-index: 9; height: 0; font-family: Gabarito, ui-rounded, system-ui, sans-serif; }
  .toasts > div { position: absolute; left: 12px; right: 12px; top: calc(var(--inset-top, 0px) + 10px); display: grid; gap: 8px; max-width: 480px; margin: 0 auto; }
  .toast { display: flex; align-items: center; gap: 14px; width: 100%; box-sizing: border-box; padding: 14px 18px; border: 0; border-radius: 28px; background: #fff; color: ${C.ink};
    font: 700 18px/1.2 Gabarito, ui-rounded, system-ui, sans-serif; text-align: left; cursor: pointer; box-shadow: 0 10px 30px rgba(0,0,0,.35); animation: drop .3s ease-out; }
  .toast small { display: block; margin-top: 2px; font-size: 15px; font-weight: 500; }
  .toast svg { flex: none; width: 44px; height: 44px; border-radius: 22px; background: ${C.danger}; }
  .toast.back svg { background: ${C.online}; }
  .toast:focus-visible { outline: 3px solid ${C.butter}; outline-offset: 2px; }
  @keyframes drop { from { transform: translateY(-120%); } }
  @media (prefers-reduced-motion: reduce) { .toast { animation: none; } }
`;
const TOAST = 6000; // ms

/** Zeigt kurz an, wenn eines der Babyphones verschwindet oder wiederkommt, auch wenn gerade ein anderes offen ist */
class Toasts {
  _away = new Map(); // entry_id: seit wann weg, und ob es schon gemeldet ist
  _shown = {}; // je Art: { ids, until }

  constructor(box, choose) {
    this._box = box;
    this._choose = choose;
  }

  check(hass, views) {
    const now = Date.now();
    if (hass.connected === false || (hass.config?.state ?? "RUNNING") !== "RUNNING") {
      this._settle = now + SETTLE; // die Babyphones kommen erst nach und nach wieder
      return;
    }
    const back = [];
    for (const view of views) {
      const id = view.entryId;
      const away = this._away.get(id);
      if (view.parent) this._away.delete(id); // schaltet man aus, ohne dass etwas fehlt
      else if (!view.online) {
        if (!away) this._away.set(id, { since: view.awaySince ?? now, seen: now, told: !this._ready });
        else if (!away.told && now > (this._settle ?? 0) && now - away.seen > 3000) {
          away.told = true;
          this._add("lost", [id], now);
        }
      } else if (away) {
        this._away.delete(id);
        if (away.told) back.push([id, now - away.since]);
      }
    }
    this._ready ||= views.length > 0; // was beim Öffnen schon weg war, steht ja auf der Seite
    if (back.length) {
      this._gone = back.length === 1 ? back[0][1] : 0;
      this._add("back", back.map(([id]) => id), now);
    }
    const { lost } = this._shown;
    if (lost) lost.ids = lost.ids.filter((id) => this._away.has(id));
    this._render(views, now);
  }

  _add(kind, ids, now) {
    const old = this._shown[kind]?.ids ?? [];
    this._shown[kind] = { ids: [...new Set([...old, ...ids])], until: now + TOAST };
    if (kind === "back" && old.length) this._gone = 0;
  }

  _render(views, now) {
    const wanted = [];
    for (const kind of ["lost", "back"]) {
      const toast = this._shown[kind];
      const found = views.filter((view) => toast?.ids.includes(view.entryId));
      // Wird überwacht, bleibt der Verlust stehen, bis jemand tippt oder es wieder da ist
      const stays = kind === "lost" && found.some((view) => !view._off);
      if (!found.length || (now > toast.until && !stays)) {
        delete this._shown[kind];
        continue;
      }
      const names = found.map((view) => short(view._phone.name));
      const who = names.length > 2 ? `${names.length} Babyphones` : list(names);
      const title = kind === "lost" ? `Verbindung zu ${who} verloren` : `${who} ${names.length > 1 ? "sind" : "ist"} wieder verbunden`;
      const gone = this._gone < 60000 ? `${Math.max(1, Math.round(this._gone / 1000))} Sekunden` : duration(this._gone);
      const text = names.length > 2 ? list(names) : kind === "lost" ? "Home Assistant sucht weiter" : this._gone ? `war ${gone} weg` : "";
      wanted.push({ kind, title, text, view: found[0] });
    }
    const key = JSON.stringify(wanted.map(({ kind, title, text }) => [kind, title, text]));
    if (key === this._key) return;
    this._key = key;
    this._box.replaceChildren(
      ...wanted.map(({ kind, title, text, view }) => {
        const button = make("button", { className: `toast ${kind}` });
        button.innerHTML = `<svg viewBox="-1.7 -1.7 3.4 3.4" aria-hidden="true">${kind === "lost" ? crossed("wifi", 0, 0, 1, C.danger) : '<path d="M-.7 .05L-.2 .55L.75 -.5" fill="none" stroke="#fff" stroke-width=".28" stroke-linecap="round" stroke-linejoin="round"/>'}</svg>`;
        button.append(make("span", { textContent: title }, make("small", { textContent: text })));
        button.onclick = () => {
          delete this._shown[kind];
          this._choose(view);
          this._render(views, Date.now());
        };
        return button;
      }),
    );
  }
}

/** Füllt den Regler links vom Knopf */
/** Ein Bild zeigen oder verstecken. Schreibt nur bei Änderung, denn das läuft jede Sekunde. */
function show(img, url = "") {
  if (img.hidden === Boolean(url)) img.hidden = !url;
  if (url && img.src !== url) img.src = url;
}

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
    const key = JSON.stringify(wanted, (name, value) => (["silent", "nearby", "picture", "parent"].includes(name) ? undefined : value));
    if (key === this._shown) wanted.forEach(({ silent, nearby, picture, parent }, i) => Object.assign(this._views[i], { silent, nearby, picture, wasParent: parent }));
    // Während jemand zuhört, nichts umbauen
    if (key === this._shown || (this._views.length && player.entryId)) return;
    this._shown = key;
    this._views = wanted.map((phone) => {
      const view = document.createElement("babyphone-view");
      view.setup(phone, this._full);
      view.hass = this._hass;
      view.picture = phone.picture;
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
    this.attachShadow({ mode: "open" }).innerHTML = `<style>:host { display: block; min-height: 100%; background: ${C.night}; color: #fff; }${TOAST_STYLE}</style><div class="toasts"><div role="status"></div></div><main></main>`;
    this._toasts = new Toasts(this.shadowRoot.querySelector(".toasts > div"), (view) => this._choose(view));
    this._stationChanged = () => this._showStation();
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
    if (this._station) this._station.hass = hass;
    this._notice();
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

  _notice() {
    if (this._hass && !station.running) this._toasts.check(this._hass, this._views);
  }

  async _load() {
    station.refresh(this._hass);
    await super._load();
    if (this._station) this._station.views = this._views;
  }

  /** Liegt über der Seite, solange dieses Gerät Elternstation ist */
  _showStation() {
    if (station.running && this._hass && !this._station) {
      this._station = document.createElement("babyphone-station");
      Object.assign(this._station, { hass: this._hass, views: this._views });
      this.shadowRoot.append(this._station);
    } else if (!station.running && this._station) {
      this._station.remove();
      this._station = null;
    }
  }

  _choose(view) {
    localStorage.setItem(PHONE_KEY, view.entryId);
    this._show(view.entryId);
  }

  /** Zeigt eins, die anderen laufen verborgen weiter und stehen oben zur Auswahl */
  _show(entryId = this._entryId ?? localStorage.getItem(PHONE_KEY)) {
    const views = this._views;
    if (!views.length) return;
    this._entryId = entryId;
    const wanted = views.find((view) => view.entryId === entryId) ?? views[0];
    const choose = (view) => this._choose(view);
    for (const view of views) {
      view.hidden = view !== wanted;
      view.phones = { views, choose, menu: Boolean(this._narrow) || this._docked === "always_hidden" };
    }
  }
  connectedCallback() {
    super.connectedCallback();
    this._fit();
    this._refit = setInterval(() => {
      this._fit(); // die Ränder ändern sich beim Drehen und nach dem Öffnen
      this._notice();
    }, 1000);
    station.addEventListener("change", this._stationChanged);
    this._showStation();
    this._open = () => this._ready(this._views.map((view) => view._phone));
    window.addEventListener("location-changed", this._open);
  }
  disconnectedCallback() {
    super.disconnectedCallback();
    window.removeEventListener("location-changed", this._open);
    clearInterval(this._refit);
    station.removeEventListener("change", this._stationChanged);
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
    if (phone && !station.running && player.entryId !== phone.entry_id) player.start(this._hass, phone.entry_id);
  }
}

// Die Datei wird für die Karte und für die Seite geladen
if (!customElements.get("babyphone-view")) {
  customElements.define("babyphone-view", BabyphoneView);
  customElements.define("babyphone-station", BabyphoneStation);
  customElements.define("babyphone-card", BabyphoneCard);
  customElements.define("babyphone-panel", BabyphonePanel);
  (window.customCards ??= []).push({
    type: "babyphone-card",
    name: "Babyphone",
    description: "Zeigt, ob es im Kinderzimmer laut ist, und lässt dich live mithören.",
    preview: true,
  });
}
