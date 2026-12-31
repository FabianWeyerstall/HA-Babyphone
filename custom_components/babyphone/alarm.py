"""Mitteilungen aufs iPhone: Geräusche und Störungen."""

import asyncio
from collections.abc import Callable
import hashlib
import logging
import time

from homeassistant.const import STATE_ON, STATE_UNAVAILABLE, STATE_UNKNOWN
from homeassistant.core import Event, HomeAssistant, callback
from homeassistant.helpers import device_registry as dr, issue_registry as ir
from homeassistant.helpers.event import async_track_state_change_event

from .battery import Batteries, parse
from .const import BABY, DOMAIN, PANEL, PARENT
from .faults import NO_WIFI, TEXTS, Faults
from .push import RETRY, send

_LOGGER = logging.getLogger(__name__)

REPEAT = 60
# Kommt eine Mitteilung nicht durch, etwa ohne Internet, wird es weiter versucht
NOISE_RETRIES = 12
FAULT_RETRIES = 60
# Bei ausgeschalteter Überwachung: so lange muss es weg gewesen sein, damit es als neu angeschlossen gilt ...
AWAY = 60
STABLE = 5  # ... und so lange wieder da
UPTIME = 70  # das Babyphone nennt seine Laufzeit nur jede Minute

# Löscht gerade eine alte Störung vom Handy. Die neue muss warten, sonst verschwindet sie gleich mit.
_clearing: dict[str, asyncio.Task] = {}
# Wovor bei welchem Akku schon gewarnt wurde, je Babyphone und Handy. Überlebt das Neuladen der Integration.
_batteries: dict[str, dict[str, int]] = {}


class Alarm:
    """Alarme für ein iPhone. Jedes hat seine eigenen, damit ein Problem mit einem das andere nicht stört."""

    def __init__(
        self,
        hass: HomeAssistant,
        entry_id: str,
        name: Callable[[], str],
        entities: dict[str, str],
        phone: str,
        noise: bool,
        fault: bool,
        active: bool,
        turn_off: Callable[[], None],
        nearby: Callable[[], bool],
    ) -> None:
        self._hass = hass
        self._entry_id = entry_id
        self._name = name
        self._entities = entities
        self._phone = phone
        self._turn_off = turn_off
        self._nearby = nearby
        self._changed = asyncio.Event()
        self._confirmed = False  # "Verstanden" zum laufenden Geräusch
        self._faults = Faults()
        self._latest: dict[str, object] = {}  # die neueste Mitteilung je Art
        self.failing = False  # die letzte Mitteilung kam nicht an
        self._uptime: tuple[float, float] | None = None  # Laufzeit des Babyphones und wann sie ankam
        self._stop: list[Callable[[], None]] = [
            async_track_state_change_event(
                hass, [entities["noise"], entities["mic_fault"]], self._on_state
            ),
            hass.bus.async_listen("mobile_app_notification_action", self._on_action),
        ]
        if "uptime" in entities:
            self._stop.append(async_track_state_change_event(hass, [entities["uptime"]], self._on_uptime))
        if "batteries" in entities:
            self._stop.append(async_track_state_change_event(hass, [entities["batteries"]], self._on_battery))
        watches = (
            (active and noise, self._watch_noise),
            (active and fault, self._watch_fault),
            (not active and fault, self._watch_connected),
            (active and fault and "batteries" in entities, self._watch_battery),
        )
        if not (active and fault):
            self._forget_batteries()
        for wanted, run in watches:
            if wanted:
                self._stop.append(hass.async_create_background_task(run(), "babyphone alarm").cancel)

    @callback
    def tell_role(self, role: str) -> None:
        """Das Display ist kein Babyphone mehr oder wieder eines."""
        self._stop.append(self._hass.async_create_background_task(self._tell_role(role), "babyphone role").cancel)

    async def _tell_role(self, role: str) -> None:
        if role == BABY:
            await send(self._hass, self._phone, None, "clear_notification", {"tag": self._button("ROLE")})
            return
        text = (
            "Es ist jetzt Elternstation, sein Mikrofon ist aus."
            if role == PARENT
            else "Am Gerät ist keine Rolle gewählt. Wähle dort „Babyphone“."
        )
        for _ in range(FAULT_RETRIES):
            if await self._notify("ROLE", f"Überwacht nicht mehr: {self._name()}", text):
                return
            await asyncio.sleep(RETRY)

    @callback
    def close(self) -> None:
        for stop in self._stop:
            stop()
        self._latest = {}
        ir.async_delete_issue(self._hass, DOMAIN, f"push_failed_{self._entry_id}_{self._phone}")
        if self._faults.open:
            # Sonst bliebe die Störung auf dem Handy stehen. Besteht sie noch, meldet sie der nächste Alarm neu.
            tag = self._button("FAULT")
            _clearing[tag] = self._hass.async_create_background_task(
                send(self._hass, self._phone, None, "clear_notification", {"tag": tag}), "babyphone clear"
            )

    @callback
    def _on_state(self, event: Event) -> None:
        old, new = event.data["old_state"], event.data["new_state"]
        if new and new.entity_id == self._entities["noise"] and new.state == STATE_ON and (not old or old.state != STATE_ON):
            # Nach einem Stau kommen "ruhig" und "laut" zugleich an. "Verstanden" galt trotzdem dem Geräusch davor.
            self._confirmed = False
        # Auch kurze Aussetzer zählen, während gerade eine Mitteilung unterwegs ist
        self._faults.see(self._fault(), time.monotonic())
        self._wake()

    @callback
    def _on_uptime(self, event: Event) -> None:
        try:
            uptime = float(event.data["new_state"].state)
        except (AttributeError, ValueError):
            return
        # Nach dem Verbinden steht erst noch der alte Wert da. Ist der hier unbekannt, zählt erst der nächste.
        old = event.data["old_state"]
        if self._uptime is None and (old is None or old.state in (STATE_UNAVAILABLE, STATE_UNKNOWN)):
            return
        if self._uptime is None or uptime != self._uptime[0]:
            self._uptime = (uptime, time.monotonic())
            self._wake()

    @callback
    def _on_battery(self, _event: Event) -> None:
        self._wake()

    @callback
    def _on_action(self, event: Event) -> None:
        pressed = event.data.get("action")
        if pressed == self._button("NOISE"):
            self._confirmed = True
        elif pressed == self._button("FAULT"):
            self._faults.confirm()
        elif pressed == self._button("OFF"):
            self._turn_off()
            return
        else:
            return
        self._wake()

    @callback
    def _wake(self) -> None:
        # Weckt alle Wartenden; wer danach wartet, nimmt das neue Event
        self._changed.set()
        self._changed = asyncio.Event()

    def _button(self, kind: str) -> str:
        """Kennung der Mitteilung. Apple verwirft Mitteilungen, deren Kennung länger als 64 Zeichen ist."""
        own = hashlib.sha256(f"{self._entities['noise']} {self._phone}".encode()).hexdigest()[:16]
        return f"BABYPHONE_{kind}_{own.upper()}"

    async def _wait(self, ready: Callable[[], bool], timeout: float | None = None) -> bool:
        """True, sobald `ready` gilt, False nach Ablauf der Zeit."""
        try:
            async with asyncio.timeout(timeout):
                while not ready():
                    await self._changed.wait()
        except TimeoutError:
            return False
        return True

    def _loud(self) -> bool:
        return self._hass.states.is_state(self._entities["noise"], STATE_ON)

    def _level(self) -> str:
        level = self._hass.states.get(self._entities.get("reported_level", ""))
        try:
            return f", {float(level.state):.0f} dB" if level else ""
        except ValueError:
            return ""

    def _fault(self) -> str | None:
        noise = self._hass.states.get(self._entities["noise"])
        if noise is None or noise.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            return "offline"
        return "mic" if self._hass.states.is_state(self._entities["mic_fault"], STATE_ON) else None

    async def _watch_noise(self) -> None:
        while True:
            await self._wait(self._loud)
            self._confirmed = False
            while self._loud():
                await asyncio.sleep(0.5)  # die Lautstärke kommt kurz nach dem Geräusch
                message = f"Geräusch{self._level()}"
                for _ in range(NOISE_RETRIES):
                    # Auch wenn es schon wieder ruhig ist: Das Geräusch soll nicht untergehen
                    if await self._notify("NOISE", self._name(), message, listen=True):
                        break
                    await asyncio.sleep(RETRY)
                await self._wait(lambda: self._confirmed or not self._loud(), REPEAT)
                if self._confirmed:
                    await self._wait(lambda: not self._confirmed or not self._loud())

    async def _watch_fault(self) -> None:
        message: tuple[str, bool] | None = None
        tries = 0
        if task := _clearing.pop(self._button("FAULT"), None):
            await asyncio.wait([task])
        while True:
            now = time.monotonic()
            self._faults.see(self._fault(), now)
            found = self._faults.next(now)
            if isinstance(found, tuple):
                message, tries = found, FAULT_RETRIES
                continue
            if message:
                text, quiet = message
                if text == TEXTS["offline"] and self._nearby():
                    text = NO_WIFI
                title = self._name() if quiet else f"{self._name()} gestört"
                tries -= 1
                if await self._notify("FAULT", title, text, quiet=quiet) or not tries:
                    message = None
                    continue  # inzwischen kann sich etwas geändert haben
                found = min(found or RETRY, RETRY)
            changed = self._changed
            if self._fault() == self._faults.raw:
                try:
                    async with asyncio.timeout(found):
                        await changed.wait()
                except TimeoutError:
                    pass

    @callback
    def _forget_batteries(self) -> None:
        """Ohne Überwachung bleibt keine Akkuwarnung auf dem Handy stehen, und beim nächsten Mal zählt sie neu."""
        for key, stage in _batteries.pop(self._button("BATTERY"), {}).items():
            if stage:
                self._hass.async_create_background_task(self._clear_battery(key), "babyphone clear")

    async def _clear_battery(self, key: str) -> bool:
        kind = f"BATTERY_{key}".upper()
        self._latest[kind] = object()  # eine Warnung, die noch unterwegs ist, ist überholt
        return await send(self._hass, self._phone, None, "clear_notification", {"tag": self._button(kind)}) is None

    async def _watch_battery(self) -> None:
        """Bei 20 % und bei 10 % je eine Mitteilung. Am Ladegerät verschwindet sie wieder."""
        batteries = Batteries(_batteries.setdefault(self._button("BATTERY"), {}))
        while True:
            changed = self._changed
            state = self._hass.states.get(self._entities["batteries"])
            due = batteries.due(parse(state.state if state else ""))
            if due is None:
                await changed.wait()
                continue
            battery, stage, done = due
            if stage:
                sent = await self._notify(f"BATTERY_{battery.key}".upper(), *battery.message(stage, self._name()), info=True)
            else:
                sent = await self._clear_battery(battery.key)
            if sent:
                done()
            else:
                await asyncio.sleep(RETRY)  # danach zählt der neueste Stand

    async def _restarted(self, since: float) -> bool:
        """Hatte es zwischendurch keinen Strom? Nach einem WLAN-Ausfall läuft es länger, als es weg war."""

        def known() -> bool:
            return self._uptime is not None and self._uptime[1] > since

        if "uptime" not in self._entities or not await self._wait(known, UPTIME):
            return True  # lieber eine Info zu viel
        uptime, at = self._uptime
        return at - uptime > since - STABLE

    async def _watch_connected(self) -> None:
        """Überwachung aus: Weg sein ist keine Störung, nur das Anschließen eine Info wert."""

        def away() -> bool:
            return self._fault() == "offline"

        while True:
            await self._wait(away)
            since = time.monotonic()
            while True:
                await self._wait(lambda: not away())
                gone = time.monotonic() - since
                if not await self._wait(away, STABLE):
                    break
            if gone < AWAY or not await self._restarted(since):
                continue
            for _ in range(NOISE_RETRIES):
                if away() or await self._notify(
                    "CONNECTED", self._name(), "Babyphone ist verbunden. Die Überwachung in Home Assistant ist aus.", info=True
                ):
                    break
                await asyncio.sleep(RETRY)

    async def _notify(
        self, kind: str, title: str, message: str, *, listen: bool = False, quiet: bool = False, info: bool = False
    ) -> bool:
        """False, wenn die Mitteilung nicht ankam. Klappt es wieder, verschwindet der Hinweis in Home Assistant."""
        button = self._button(kind)
        page = f"/{PANEL}?hoeren={self._entry_id}" if listen else f"/{PANEL}"
        # url gilt fürs iPhone, clickAction, ttl und priority für Android
        data: dict = {"tag": button, "url": page, "clickAction": page}
        if quiet:
            data["push"] = {"interruption-level": "passive"}
        elif not info:
            data["priority"] = "high"
            data["actions"] = [{"action": button, "title": "Verstanden"}]
        if listen:
            data["ttl"] = 3600 * 1000  # älter hilft ein Geräusch nicht mehr
            data["actions"].insert(0, {"action": "URI", "title": "Live mithören", "uri": page})
        if kind == "FAULT" and not quiet:
            data["actions"].append({"action": self._button("OFF"), "title": "Überwachung ausschalten"})
        latest = self._latest[kind] = object()
        tries = NOISE_RETRIES

        def current() -> bool:
            return self._latest.get(kind) is latest  # sonst überholt oder ausgeschaltet

        def late(problem: str | None) -> bool:
            nonlocal tries
            if not current():
                return False
            self._report(problem)
            tries -= 1
            return problem is not None and tries > 0

        problem = await send(self._hass, self._phone, title, message, data, current, late)
        self._report(problem)
        return problem is None

    @callback
    def _report(self, problem: str | None) -> None:
        """Wer keine Alarme bekommt, soll es wenigstens in Home Assistant sehen."""
        issue = f"push_failed_{self._entry_id}_{self._phone}"
        if problem is None:
            self.failing = False
            ir.async_delete_issue(self._hass, DOMAIN, issue)
            return
        if not self.failing:
            _LOGGER.warning("Mitteilung nicht gesendet: %s", problem)
        self.failing = True
        device = dr.async_get(self._hass).async_get(self._phone)
        ir.async_create_issue(
            self._hass,
            DOMAIN,
            issue,
            is_fixable=False,
            severity=ir.IssueSeverity.ERROR,
            translation_key="push_failed",
            translation_placeholders={
                "phone": (device.name_by_user or device.name or "?") if device else "?",
                "problem": problem,
            },
        )
