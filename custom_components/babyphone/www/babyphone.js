// Babyphone: Mithör-Seite (babyphone-panel) und Karte (babyphone-card)

const RATE = 16000;
const LEAD = 1.5; // Sekunden Vorrat gegen Aussetzer im WLAN, wächst nach jeder Lücke
const MAX_LEAD = 3;
const SILENCE = 2500; // ms ohne Ton, ab dann ist es nicht mehr "Live"
const RETRY = 8000; // ms ohne jede Nachricht, dann neu anmelden
const GAIN_KEY = "babyphone-gain";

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
    this.stop();
    this.entryId = entryId;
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
    this._unsubscribe?.();
    this._ctx?.close();
    this._unsubscribe = this._ctx = this._attempt = this.entryId = null;
    this._data = false;
    this._set("");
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

const STYLE = `
  :host { display: block; }
  .card { background: var(--ha-card-background, var(--card-background-color)); color: var(--primary-text-color);
    border: 1px solid var(--ha-card-border-color, var(--divider-color)); border-radius: var(--ha-card-border-radius, 12px);
    padding: 16px; margin-bottom: 12px; }
  h2 { font-size: 1rem; font-weight: 500; margin: 0 0 8px; }
  .top { display: flex; align-items: center; justify-content: space-between; gap: 12px; }
  .name { font-size: .875rem; color: var(--secondary-text-color); }
  .state { font-size: 1.5rem; font-weight: 500; line-height: 1.25; margin-top: 2px; }
  .loud .state { color: var(--warning-color, #c77700); }
  .fault .state { color: var(--error-color); }
  .note { font-size: .875rem; color: var(--secondary-text-color); margin-top: 4px; }
  .meter { height: 6px; border-radius: 3px; background: var(--divider-color); margin: 16px 0; position: relative; }
  .meter i { position: absolute; inset: 0 auto 0 0; border-radius: 3px; background: var(--primary-color); transition: width .4s; }
  .meter b { position: absolute; top: -4px; bottom: -4px; width: 2px; background: var(--primary-text-color); }
  button { font: inherit; color: inherit; background: none; border: 1px solid var(--divider-color); border-radius: 10px;
    min-height: 44px; padding: 0 16px; cursor: pointer; }
  button:focus-visible, input:focus-visible, select:focus-visible { outline: 2px solid var(--primary-color); outline-offset: 2px; }
  button.main { width: 100%; background: var(--primary-color); border-color: var(--primary-color);
    color: var(--text-primary-color, #fff); font-weight: 500; min-height: 52px; }
  button[disabled] { opacity: .5; cursor: default; }
  .row { display: flex; align-items: center; justify-content: space-between; gap: 12px; min-height: 48px; }
  .row + .row { border-top: 1px solid var(--divider-color); }
  .row small { display: block; color: var(--secondary-text-color); }
  input[type=range] { flex: 1; max-width: 55%; accent-color: var(--primary-color); min-height: 44px; }
  input[type=checkbox] { width: 24px; height: 24px; accent-color: var(--primary-color); }
  select, input[type=text], input[type=password] { font: inherit; color: inherit; min-height: 44px; padding: 0 10px; box-sizing: border-box;
    background: var(--secondary-background-color); border: 1px solid var(--divider-color); border-radius: 10px; max-width: 60%; }
  form { display: grid; gap: 8px; margin-top: 8px; }
  form input { max-width: none !important; }
  .buttons { display: flex; gap: 8px; margin-top: 8px; }
  .buttons button { flex: 1; }
  .log { display: flex; justify-content: space-between; padding: 8px 0; font-variant-numeric: tabular-nums; }
  .log + .log { border-top: 1px solid var(--divider-color); }
  [hidden] { display: none !important; }
`;

const MAIN = `
  <div class="card status">
    <div class="top"><div>
      <div class="name"></div><div class="state" role="status"></div><div class="note last"></div>
    </div></div>
    <div class="meter" aria-hidden="true"><i></i><b></b></div>
    <button class="main listen"></button>
    <div class="note audio" role="status"></div>
    <label class="row volume"><span>Lautstärke</span><input type="range" min="0" max="30" step="1" class="gain"></label>
  </div>`;

const SETTINGS = `
  <div class="card">
    <h2>Empfindlichkeit</h2>
    <label class="row" data-role="sensitivity"><span>Melden bei</span><select></select></label>
    <label class="row" data-role="threshold"><span>Alarm ab <span class="value"></span></span><input type="range"></label>
    <label class="row" data-role="gate"><span>Rauschen ausblenden</span><input type="checkbox"></label>
    <div class="buttons">
      <button data-role="tune">Ruhe einmessen</button><button data-role="test">Probealarm</button>
    </div>
    <div class="note action" role="status"></div>
  </div>
  <div class="card">
    <h2>Verlauf, 24 Stunden</h2>
    <div class="history"></div>
  </div>
  <div class="card connection">
    <h2>Verbindung</h2>
    <label class="row" data-role="bluetooth"><span>Bluetooth<small>nur für die Babyphone-App und die Elternstation</small></span><input type="checkbox"></label>
    <div class="row" data-role="wifi"><span>Verbunden mit</span><span class="value"></span></div>
    <div class="networks"></div>
    <details class="add"><summary class="row">WLAN hinzufügen</summary>
      <form>
        <input type="text" name="ssid" placeholder="Name" aria-label="Name des WLANs" autocapitalize="off" autocomplete="off" required maxlength="32">
        <input type="password" name="password" placeholder="Passwort" aria-label="Passwort des WLANs" autocomplete="off" minlength="8" maxlength="64">
        <button class="main">Speichern</button>
      </form>
    </details>
    <div class="note wifi-note" role="status"></div>
  </div>`;

/** Ein Babyphone: Zustand und Mithören, mit `full` auch alle Einstellungen */
class BabyphoneView extends HTMLElement {
  constructor() {
    super();
    this.attachShadow({ mode: "open" });
    this._held = new Set(); // Regler, die gerade jemand bedient
    this._update = () => this._hass && this._render();
  }

  setup(phone, full) {
    this._phone = phone;
    this._full = full;
    this.shadowRoot.innerHTML = `<style>${STYLE}</style>${MAIN}${full ? SETTINGS : ""}`;
    this.$(".name").textContent = phone.name;
    this.$(".listen").onclick = () => {
      if (player.entryId !== phone.entry_id) player.start(this._hass, phone.entry_id);
      else if (player.blocked) player.resume();
      else player.stop();
    };
    this.$(".gain").value = player.gain;
    this.$(".gain").oninput = (e) => player.setGain(Number(e.target.value));
    if (full) this._bindSettings();
  }

  set hass(hass) {
    this._hass = hass;
    this._render();
  }

  connectedCallback() {
    player.addEventListener("change", this._update);
    player.views.add(this);
    this._timer = setInterval(this._update, 20000); // "vor 3 Minuten"
  }

  disconnectedCallback() {
    player.removeEventListener("change", this._update);
    clearInterval(this._timer);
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

  _call(domain, service, data) {
    return this._hass.callService(domain, service, data, undefined, false);
  }

  _bindSettings() {
    const id = this._phone.entities;
    const on = (role, event, run) => {
      const row = this.$(`[data-role=${role}]`);
      row.hidden = !id[role];
      const el = row.querySelector("select, input");
      if (event) (el ?? row)[event] = async (e) => {
        this._held.add(role);
        const ok = await this._try(".action", () => run(e.target));
        // Der neue Wert kommt kurz nach der Antwort. Nach einem Fehler gilt sofort wieder der alte.
        setTimeout(() => this._held.delete(role) && this._update(), ok ? 1500 : 0);
      };
      // Beim Ziehen nicht dazwischenfunken
      if (el?.type === "range") el.oninput = () => {
        this._held.add(role);
        row.querySelector(".value").textContent = `${Number(el.value)} dB`;
      };
    };
    on("sensitivity", "onchange", (el) => this._call("select", "select_option", { entity_id: id.sensitivity, option: el.value }));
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
    this.$(".add").hidden = !actions.wlan_hinzufuegen;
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

  _render() {
    if (!this._phone) return;
    const online = this._state("noise");
    const loud = online?.state === "on";
    const fault = this._state("mic_fault")?.state === "on";
    const level = Math.round(this._state("level")?.state ?? 0);
    const card = this.$(".status");
    card.classList.toggle("loud", loud);
    card.classList.toggle("fault", !online || fault);
    this.$(".state").textContent = !online ? "Nicht erreichbar" : fault ? "Mikrofon ohne Ton" : loud ? `Geräusch, ${level} dB` : "Ruhig";
    const last = this._state("reported");
    const lastLevel = this._state("reported_level");
    this.$(".last").textContent = last
      ? `Zuletzt gemeldet ${ago(last.state)}${lastLevel ? `, ${Math.round(lastLevel.state)} dB` : ""}`
      : "Noch kein Geräusch gemeldet";
    const percent = (db) => `${Math.min(100, Math.max(0, ((db - 30) / 70) * 100))}%`;
    this.$(".meter i").style.width = online ? percent(level) : "0";
    const threshold = this._state("threshold");
    this.$(".meter b").hidden = !threshold;
    if (threshold) this.$(".meter b").style.left = percent(threshold.state);

    const mine = player.entryId === this._phone.entry_id;
    const button = this.$(".listen");
    button.textContent = !mine ? "Mithören" : player.status === "Zum Hören tippen" ? player.status : "Mithören beenden";
    button.disabled = !mine && !online;
    this.$(".audio").textContent = mine && player.status !== "Zum Hören tippen" ? player.status : "";
    this.$(".volume").hidden = !mine;
    if (this._full) this._renderSettings(last);
  }

  _renderSettings(last) {
    const each = (role, set) => {
      const row = this.$(`[data-role=${role}]`);
      const state = this._state(role);
      const input = row.querySelector("select, input");
      if (input) input.disabled = !state;
      if (state && !this._held.has(role)) set(row, state, input);
    };
    each("sensitivity", (_row, state, el) => {
      const options = state.attributes.options ?? [];
      if (el.options.length !== options.length) el.replaceChildren(...options.map((o) => new Option(o, o)));
      el.value = state.state;
    });
    each("threshold", (row, state, el) => {
      Object.assign(el, { min: state.attributes.min, max: state.attributes.max, step: state.attributes.step });
      el.value = state.state;
      row.querySelector(".value").textContent = `${Number(state.state)} dB`;
    });
    for (const role of ["gate", "bluetooth"]) each(role, (_row, state, el) => (el.checked = state.state === "on"));
    each("wifi", (row, state) => (row.querySelector(".value").textContent = state.state));

    const saved = this._state("wifi_saved")?.state ?? "";
    const current = this._state("wifi")?.state;
    if (saved + current !== this._networks) {
      this._networks = saved + current;
      this.$(".networks").replaceChildren(
        ...saved
          .split(", ")
          .filter((ssid) => ssid && ssid !== current)
          .map((ssid) => {
            const row = Object.assign(document.createElement("div"), { className: "row" });
            const name = Object.assign(document.createElement("span"), { textContent: ssid });
            const remove = Object.assign(document.createElement("button"), { textContent: "Entfernen" });
            remove.setAttribute("aria-label", `${ssid} entfernen`);
            remove.hidden = !this._phone.actions.wlan_entfernen;
            remove.onclick = () =>
              this._try(".wifi-note", async () => {
                await this._call("esphome", this._phone.actions.wlan_entfernen, { ssid });
                return `${ssid} entfernt.`;
              });
            row.append(name, remove);
            return row;
          }),
      );
    }
    if (last?.state !== this._shownLast) {
      this._shownLast = last?.state;
      this._loadHistory();
    }
  }

  async _loadHistory() {
    const { reported, reported_level: level } = this._phone.entities;
    const last = this._state("reported")?.state;
    const lastLevel = this._state("reported_level")?.state;
    let history = {};
    try {
      history = await this._hass.callWS({
        type: "history/history_during_period",
        start_time: new Date(Date.now() - 864e5).toISOString(),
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
    const rows = [...(history[reported] ?? []).map((x) => x.s), last ?? ""]
      .filter((s) => Date.now() - Date.parse(s) < 864e5 && !seen.has(s) && seen.add(s))
      .reverse()
      .slice(0, 20)
      .map((s) => {
        const time = Date.parse(s) / 1000;
        const db = s === last ? { s: lastLevel } : levels.filter((x) => (x.lc ?? x.lu) <= time + 1).pop();
        const row = Object.assign(document.createElement("div"), { className: "log" });
        row.append(
          Object.assign(document.createElement("span"), {
            textContent: new Date(s).toLocaleString("de", { weekday: "short", hour: "2-digit", minute: "2-digit" }),
          }),
          Object.assign(document.createElement("span"), { textContent: db && !isNaN(db.s) ? `${Math.round(db.s)} dB` : "" }),
        );
        return row;
      });
    if (!rows.length) rows.push(Object.assign(document.createElement("div"), { className: "note", textContent: "Keine Geräusche gemeldet." }));
    this.$(".history").replaceChildren(...rows);
  }
}

function ago(iso) {
  const minutes = Math.floor((Date.now() - Date.parse(iso)) / 60000);
  if (minutes < 1) return "gerade eben";
  if (minutes < 60) return minutes === 1 ? "vor 1 Minute" : `vor ${minutes} Minuten`;
  return new Date(iso).toLocaleString("de", { weekday: "short", hour: "2-digit", minute: "2-digit" });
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
    const key = JSON.stringify(wanted);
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
    return this._config.name ? phones.filter((p) => p.name === this._config.name) : phones.slice(0, 1);
  }
  _root() {
    return this;
  }
  getCardSize() {
    return 4;
  }
  static getStubConfig() {
    return {};
  }
}

class BabyphonePanel extends BabyphoneBase {
  _full = true;
  constructor() {
    super();
    this.attachShadow({ mode: "open" }).innerHTML = `<style>
      :host { display: block; min-height: 100%; background: var(--primary-background-color); color: var(--primary-text-color); }
      header { display: flex; align-items: center; height: 56px; padding: 0 4px; position: sticky; top: 0; z-index: 1;
        background: var(--app-header-background-color, var(--primary-color)); color: var(--app-header-text-color, #fff);
        padding-top: env(safe-area-inset-top); }
      header button { font: inherit; background: none; border: 0; color: inherit; width: 48px; height: 48px; cursor: pointer; }
      h1 { font-size: 1.25rem; font-weight: 400; margin: 0 8px; }
      main { max-width: 520px; margin: 0 auto; padding: 12px; }
    </style>
    <header><button aria-label="Menü"><svg width="24" height="24" viewBox="0 0 24 24" fill="currentColor"><path d="M3 6h18v2H3zm0 5h18v2H3zm0 5h18v2H3z"/></svg></button><h1>Babyphone</h1></header>
    <main></main>`;
    this.shadowRoot.querySelector("button").onclick = () =>
      this.dispatchEvent(new Event("hass-toggle-menu", { bubbles: true, composed: true }));
  }
  _pick(phones) {
    return phones;
  }
  _root() {
    return this.shadowRoot.querySelector("main");
  }
  connectedCallback() {
    super.connectedCallback();
    this._open = () => this._ready(this._views.map((view) => view._phone));
    window.addEventListener("location-changed", this._open);
  }
  disconnectedCallback() {
    super.disconnectedCallback();
    window.removeEventListener("location-changed", this._open);
  }
  /** Aus der Mitteilung geöffnet: gleich mit dem Babyphone verbinden, das sich gemeldet hat */
  _ready(phones) {
    const wanted = new URLSearchParams(location.search).get("hoeren");
    if (!wanted || !phones.length || location.pathname !== "/babyphone") return;
    const phone = phones.find((p) => p.entry_id === wanted);
    // Adresse aufräumen, damit die nächste Mitteilung wieder wirkt
    history.replaceState(history.state, "", location.pathname);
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
