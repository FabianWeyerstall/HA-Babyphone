"""Holt den Ton einmal vom Babyphone und verteilt ihn an alle, die in Home Assistant zuhören."""

import asyncio
from base64 import b64encode
from collections.abc import Callable
import logging

import aiohttp

from homeassistant.core import HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.aiohttp_client import async_get_clientsession

from .device import action

_LOGGER = logging.getLogger(__name__)

RATE = 16000
CHUNK = RATE * 2 // 10  # 100 ms, 16 bit mono
WAV_HEADER = 44
MEASURE = 10  # So viele Sekunden lang wird gezählt, wie viel vom Ton ankommt
RENEW = 45  # Das Babyphone schließt den Ton 90 s nach der letzten Anfrage


class Problem(Exception):
    """Der Ton geht gerade nicht. Der Text ist für die Mithör-Seite."""


class Audio:
    """Läuft nur, solange jemand zuhört. Das Babyphone hat für Home Assistant nur wenige Plätze."""

    def __init__(self, hass: HomeAssistant, device_id: str) -> None:
        self._hass = hass
        self._device_id = device_id
        self._listeners: set[Callable[[dict], None]] = set()
        self._task: asyncio.Task | None = None

    @callback
    def listen(self, send: Callable[[dict], None]) -> Callable[[], None]:
        """Meldet einen Zuhörer an und gibt die Abmeldung zurück."""
        self._listeners.add(send)
        if self._task is None:
            self._task = self._hass.async_create_background_task(self._run(), "babyphone audio")

        @callback
        def stop() -> None:
            self._listeners.discard(send)
            if not self._listeners:
                self.close()

        return stop

    @callback
    def close(self) -> None:
        """Wer noch zuhört, erfährt es und meldet sich neu an."""
        self._send({"problem": "Verbinde neu …", "ended": True})
        if self._task:
            self._task.cancel()
            self._task = None

    @callback
    def _send(self, message: dict) -> None:
        for send in list(self._listeners):
            send(message)

    async def _open(self) -> str:
        """Bittet das Babyphone, den Ton freizugeben. Die Adresse kommt verschlüsselt und wird nirgends gespeichert."""
        service = action(self._hass, self._device_id, "ton_oeffnen")
        if service is None:
            raise Problem("Das Babyphone ist nicht verbunden oder braucht eine neuere Firmware.")
        try:
            answer = await self._hass.services.async_call(
                "esphome", service, {}, blocking=True, return_response=True
            )
        except HomeAssistantError as err:
            raise Problem("Keine Verbindung zum Babyphone.") from err
        if not (url := (answer or {}).get("url")):
            raise Problem("Das Babyphone hat keine WLAN-Verbindung.")
        return url

    async def _renew(self) -> None:
        while True:
            await asyncio.sleep(RENEW)
            try:
                await self._open()
            except Problem:
                _LOGGER.debug("Freigabe nicht verlängert, nächster Versuch folgt")

    async def _run(self) -> None:
        while True:
            try:
                await self._stream(await self._open())
                problem = "Der Ton ist abgerissen."
            except Problem as err:
                problem = str(err)
            except (aiohttp.ClientError, TimeoutError, asyncio.IncompleteReadError):
                problem = "Der Ton kommt nicht an."
            except Exception:  # Kein Fehler darf das Mithören beenden
                _LOGGER.exception("Unerwarteter Fehler beim Mithören")
                problem = "Der Ton kommt nicht an."
            self._send({"problem": problem})
            await asyncio.sleep(2)

    async def _stream(self, url: str) -> None:
        timeout = aiohttp.ClientTimeout(total=None, sock_connect=5, sock_read=5)
        async with async_get_clientsession(self._hass).get(url, timeout=timeout) as response:
            if response.status == 503:
                raise Problem("Alle Plätze zum Mithören sind belegt. Hört gerade die App oder die Elternstation mit?")
            if response.status != 200:
                raise Problem("Das Babyphone hat den Ton abgelehnt.")
            await response.content.readexactly(WAV_HEADER)
            renew = self._hass.async_create_background_task(self._renew(), "babyphone audio renew")
            clock = self._hass.loop.time
            start, received = clock(), 0
            try:
                while True:
                    chunk = await response.content.readexactly(CHUNK)
                    self._send({"pcm": b64encode(chunk).decode()})
                    received += len(chunk)
                    if (elapsed := clock() - start) >= MEASURE:
                        # Ist das WLAN zu langsam, verwirft das Babyphone Ton
                        rate = min(100, round(100 * received / (elapsed * RATE * 2)))
                        self._send({"rate": rate})
                        if rate < 95:
                            _LOGGER.warning("Vom Babyphone kommen nur %s %% des Tons an", rate)
                        start, received = clock(), 0
            finally:
                renew.cancel()
