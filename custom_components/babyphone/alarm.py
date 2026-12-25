"""Mitteilungen aufs iPhone: Geräusche und Störungen."""

import asyncio
from collections.abc import Callable
import hashlib
import logging
import time

from homeassistant.components.mobile_app.util import get_notify_service, webhook_id_from_device_id
from homeassistant.const import STATE_ON, STATE_UNAVAILABLE, STATE_UNKNOWN
from homeassistant.core import Event, HomeAssistant, callback
from homeassistant.helpers.event import async_track_state_change_event

from .const import PANEL

_LOGGER = logging.getLogger(__name__)

REPEAT = 60
# Die Home-Assistant-App erlaubt 500 Mitteilungen am Tag. Eine Störung darf sie nicht aufbrauchen.
FAULT_PAUSES = (60, 300, 900)  # danach immer die letzte
CALM = 60  # so lange muss es wieder laufen, bis die Störung vorbei ist
# Bricht die Verbindung immer wieder ab, kommt dafür nur eine Mitteilung
UNSTABLE_WINDOW = 1800  # Ausfälle in dieser Zeit gehören zusammen
UNSTABLE_CALM = 600
UNSTABLE_LOST = 300  # so lange am Stück weg ist wieder eine eigene Mitteilung wert
UNSTABLE = "Verbindung instabil: Sie bricht immer wieder ab. Du wirst nur zeitweise gewarnt, wenn dein Kind weint."
RETRY = 10
RETRIES = 5
# Beim Start von Home Assistant und nach kurzen Aussetzern verbindet sich das Babyphone von selbst wieder
OFFLINE_AFTER = 15
SETTLE = 2  # beim Wiederkommen melden sich die Sensoren nacheinander

FAULTS = {
    "offline": "Keine Verbindung zum Babyphone. Du wirst gerade nicht gewarnt, wenn dein Kind weint.",
    "mic": "Das Mikrofon liefert keinen Ton. Bitte Babyphone prüfen.",
}


@callback
def notify_service(hass: HomeAssistant, phone: str) -> str | None:
    """None, wenn das Handy keine Mitteilungen bekommen kann oder ein anderes denselben Namen hat."""
    try:
        webhook = webhook_id_from_device_id(hass, phone)
        return get_notify_service(hass, webhook) if webhook else None
    except KeyError:  # mobile_app ist noch nicht oder nicht mehr geladen
        return None


class Alarm:
    """Alarme für ein iPhone. Jedes hat seine eigenen, damit ein Problem mit einem das andere nicht stört."""

    def __init__(
        self,
        hass: HomeAssistant,
        entry_id: str,
        name: str,
        entities: dict[str, str],
        phone: str,
        noise: bool,
        fault: bool,
    ) -> None:
        self._hass = hass
        self._entry_id = entry_id
        self._name = name
        self._entities = entities
        self._phone = phone
        self._changed = asyncio.Event()
        self._confirmed: set[str] = set()
        self._stop: list[Callable[[], None]] = [
            async_track_state_change_event(
                hass, [entities["noise"], entities["mic_fault"]], self._on_state
            ),
            hass.bus.async_listen("mobile_app_notification_action", self._on_action),
        ]
        for wanted, run in ((noise, self._watch_noise), (fault, self._watch_fault)):
            if wanted:
                self._stop.append(hass.async_create_background_task(run(), "babyphone alarm").cancel)

    @callback
    def close(self) -> None:
        for stop in self._stop:
            stop()

    @callback
    def _on_state(self, _event: Event) -> None:
        self._wake()

    @callback
    def _on_action(self, event: Event) -> None:
        for kind in ("NOISE", "FAULT"):
            if event.data.get("action") == self._button(kind):
                self._confirmed.add(kind)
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
            self._confirmed.discard("NOISE")
            while self._loud():
                await asyncio.sleep(0.5)  # die Lautstärke kommt kurz nach dem Geräusch
                message = f"Geräusch{self._level()}"
                for _ in range(RETRIES):
                    # Auch wenn es schon wieder ruhig ist: Das Geräusch soll nicht untergehen
                    if await self._notify("NOISE", self._name, message, listen=True):
                        break
                    await asyncio.sleep(RETRY)
                await self._wait(lambda: "NOISE" in self._confirmed or not self._loud(), REPEAT)
                if "NOISE" in self._confirmed:
                    await self._wait(lambda: not self._loud())

    async def _broken(self) -> bool:
        """Wartet kurz ab. True, wenn die Störung dann noch da ist."""
        settle = OFFLINE_AFTER if self._fault() == "offline" else SETTLE
        return not await self._wait(lambda: self._fault() is None, settle)

    async def _watch_fault(self) -> None:
        outages: list[float] = []
        while True:
            await self._wait(lambda: self._fault() is not None)
            if await self._broken():
                await self._report_fault(outages)

    async def _report_fault(self, outages: list[float]) -> None:
        """Eine Störung vom ersten Ausfall, bis es länger wieder läuft."""
        self._confirmed.discard("FAULT")
        told = None
        unstable = False
        sent = 0
        due = 0.0
        running = True
        while True:
            now = time.monotonic()
            if fault := self._fault():
                if fault != told:
                    # "Verstanden" gilt nicht für eine andere Störung
                    self._confirmed.discard("FAULT")
                    told, sent, due = fault, 0, now
                if running and fault == "offline":
                    outages[:] = [start for start in outages if now - start < UNSTABLE_WINDOW] + [now]
                    if len(outages) > 1:
                        if not unstable and "FAULT" not in self._confirmed:
                            await self._notify("FAULT", f"{self._name} gestört", UNSTABLE)
                        # Danach erst wieder, wenn es am Stück länger wegbleibt
                        unstable, sent, due = True, 1, now + UNSTABLE_LOST
                running = False
                confirmed = "FAULT" in self._confirmed
                if not confirmed and time.monotonic() >= due:
                    await self._notify("FAULT", f"{self._name} gestört", FAULTS[fault])
                    due = time.monotonic() + FAULT_PAUSES[min(sent, len(FAULT_PAUSES) - 1)]
                    sent += 1
                await self._wait(
                    lambda: self._fault() != told or ("FAULT" in self._confirmed) != confirmed,
                    None if confirmed else max(0, due - time.monotonic()),
                )
            else:
                running = True
                if not await self._wait(
                    lambda: self._fault() is not None, UNSTABLE_CALM if unstable else CALM
                ):
                    break
                await self._broken()
        await self._notify("FAULT", self._name, "Das Babyphone läuft wieder.", quiet=True)

    async def _notify(
        self, kind: str, title: str, message: str, *, listen: bool = False, quiet: bool = False
    ) -> bool:
        """False, wenn sicher nichts ankam. Fehler von Apple oder Google behält mobile_app für sich."""
        button = self._button(kind)
        page = f"/{PANEL}?hoeren={self._entry_id}" if listen else f"/{PANEL}"
        # url gilt fürs iPhone, clickAction, ttl und priority für Android
        data: dict = {"tag": button, "url": page, "clickAction": page}
        if quiet:
            data["push"] = {"interruption-level": "passive"}
        else:
            data |= {"ttl": 0, "priority": "high"}
            data["actions"] = [{"action": button, "title": "Verstanden"}]
        if listen:
            data["actions"].insert(0, {"action": "URI", "title": "Mithören", "uri": page})
        if (service := notify_service(self._hass, self._phone)) is None:
            _LOGGER.error("Keine Mitteilung möglich: Das Handy ist nicht für Mitteilungen angemeldet")
            return False
        try:
            await self._hass.services.async_call(
                "notify", service, {"title": title, "message": message, "data": data}, blocking=True
            )
        except Exception:  # Kein Fehler darf die Überwachung beenden
            _LOGGER.exception("Mitteilung nicht gesendet")
            return False
        return True
