"""Mitteilungen aufs iPhone: Geräusche und Störungen."""

import asyncio
from collections.abc import Callable
import logging

from homeassistant.components.mobile_app.util import get_notify_service, webhook_id_from_device_id
from homeassistant.const import STATE_ON, STATE_UNAVAILABLE, STATE_UNKNOWN
from homeassistant.core import Event, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.event import async_track_state_change_event

from .const import PANEL

_LOGGER = logging.getLogger(__name__)

REPEAT = 60
# Beim Start von Home Assistant und nach kurzen Aussetzern verbindet sich das Babyphone von selbst wieder
OFFLINE_AFTER = 15
SETTLE = 2  # beim Wiederkommen melden sich die Sensoren nacheinander

FAULTS = {
    "offline": "Keine Verbindung zum Babyphone. Du wirst gerade nicht gewarnt, wenn dein Kind weint.",
    "mic": "Das Mikrofon liefert keinen Ton. Bitte Babyphone prüfen.",
}


class Alarm:
    """Alarme für ein iPhone. Jedes hat seine eigenen, damit ein Problem mit einem das andere nicht stört."""

    def __init__(
        self, hass: HomeAssistant, entities: dict[str, str], phone: str, noise: bool, fault: bool
    ) -> None:
        self._hass = hass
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
        return f"BABYPHONE_{kind}_{self._entities['noise']}_{self._phone}".replace(".", "_").upper()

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
                await self._notify("NOISE", "Babyphone", f"Geräusch{self._level()}", listen=True)
                await self._wait(lambda: "NOISE" in self._confirmed or not self._loud(), REPEAT)
                if "NOISE" in self._confirmed:
                    await self._wait(lambda: not self._loud())

    async def _watch_fault(self) -> None:
        while True:
            await self._wait(lambda: self._fault() is not None)
            settle = OFFLINE_AFTER if self._fault() == "offline" else SETTLE
            if await self._wait(lambda: self._fault() is None, settle):
                continue
            while fault := self._fault():
                self._confirmed.discard("FAULT")
                await self._notify("FAULT", "Babyphone gestört", FAULTS[fault])
                # "Verstanden" gilt nur, solange dieselbe Störung anhält
                changed = lambda fault=fault: self._fault() != fault  # noqa: E731
                await self._wait(lambda: "FAULT" in self._confirmed or changed(), REPEAT)
                if "FAULT" in self._confirmed:
                    await self._wait(changed)
                if changed():
                    await asyncio.sleep(SETTLE)
            await self._notify("FAULT", "Babyphone", "Das Babyphone läuft wieder.", quiet=True)

    async def _notify(
        self, kind: str, title: str, message: str, *, listen: bool = False, quiet: bool = False
    ) -> None:
        button = self._button(kind)
        data: dict = {"tag": button, "url": f"/{PANEL}"}
        if quiet:
            data["push"] = {"interruption-level": "passive"}
        else:
            data["actions"] = [{"action": button, "title": "Verstanden"}]
        if listen:
            data["url"] = f"/{PANEL}?hoeren=1"
            data["actions"].insert(0, {"action": "URI", "title": "Mithören", "uri": data["url"]})
        webhook = webhook_id_from_device_id(self._hass, self._phone)
        service = get_notify_service(self._hass, webhook) if webhook else None
        if service is None:
            _LOGGER.error("Keine Mitteilung möglich: Das iPhone ist in Home Assistant nicht mehr angemeldet")
            return
        try:
            await self._hass.services.async_call(
                "notify", service, {"title": title, "message": message, "data": data}, blocking=True
            )
        except HomeAssistantError as err:
            _LOGGER.error("Mitteilung nicht gesendet, nächster Versuch in einer Minute: %s", err)
