"""Das Bild eines Babyphones: Profilbild in Home Assistant und Hintergrund auf dem runden Display.

Es liegt im Babyphone, damit Display und App es auch ohne Home Assistant bekommen. Hier gibt es eine Kopie. So ist es
auch zu sehen, wenn das Babyphone aus ist oder seine Firmware noch keine Bilder kann.
"""

import asyncio
from base64 import b64decode, b64encode
import binascii
from datetime import timedelta
import logging
from typing import Any
import zlib

from homeassistant.const import STATE_UNAVAILABLE, STATE_UNKNOWN
from homeassistant.core import CALLBACK_TYPE, HomeAssistant, callback
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.helpers.storage import Store

from .const import DOMAIN
from .device import action, entities

_LOGGER = logging.getLogger(__name__)

# Wie in firmware/components/bild/picture_store.h
PART = 3072
MAX_SIZE = 96 * 1024
NONE = "kein"

CHECK = 10  # Sekunden. Verglichen wird nur, übertragen erst bei einem Unterschied.
RETRY = 60


def _version(data: bytes) -> str:
    return f"{zlib.crc32(data):08x}" if data else ""


def _store(hass: HomeAssistant, entry_id: str) -> Store[dict[str, Any]]:
    return Store(hass, 1, f"{DOMAIN}.bild_{entry_id}", private=True)


async def forget(hass: HomeAssistant, entry_id: str) -> None:
    """Die Kopie löschen, wenn das Babyphone aus Home Assistant entfernt wird."""
    await _store(hass, entry_id).async_remove()


class Picture:
    """Hält die Kopie und das Bild im Babyphone gleich."""

    def __init__(self, hass: HomeAssistant, entry_id: str, device_id: str) -> None:
        self._hass = hass
        self._device_id = device_id
        self._store = _store(hass, entry_id)
        self._lock = asyncio.Lock()
        self._data = b""
        self._pending = False  # hier geändert, aber noch nicht im Babyphone
        self._wait_until = 0.0
        self.version = ""

    async def load(self) -> CALLBACK_TYPE:
        """Gibt das Ende zurück."""
        if saved := await self._store.async_load():
            self._keep(b64decode(saved["daten"]), saved["offen"])

        async def check(_now: Any) -> None:
            if not self._lock.locked() and self._hass.loop.time() >= self._wait_until:
                await self.sync()

        return async_track_time_interval(self._hass, check, timedelta(seconds=CHECK), cancel_on_shutdown=True)

    @property
    def data(self) -> str:
        return b64encode(self._data).decode()

    @callback
    def _keep(self, data: bytes, pending: bool) -> None:
        self._data, self._pending, self.version = data, pending, _version(data)

    async def _save(self, data: bytes, pending: bool) -> None:
        self._keep(data, pending)
        await self._store.async_save({"daten": self.data, "offen": pending})

    async def set(self, base64: str) -> bool:
        """Neues Bild, leer löscht es. True: Es ist auch schon im Babyphone."""
        try:
            data = b64decode(base64, validate=True)
        except binascii.Error as err:
            raise HomeAssistantError("Das ist kein Bild.") from err
        if data and not data.startswith(b"\xff\xd8"):
            raise HomeAssistantError("Das ist kein JPEG.")
        if len(data) > MAX_SIZE:
            raise HomeAssistantError("Das Bild ist zu groß.")
        async with self._lock:
            await self._save(data, True)
        await self.sync()
        return not self._pending

    async def sync(self) -> None:
        async with self._lock:
            state = self._hass.states.get(entities(self._hass, self._device_id).get("picture", ""))
            if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
                return
            there = "" if state.state == NONE else state.state
            if there == self.version and not self._pending:
                return
            try:
                await (self._push() if self._pending else self._pull())
            except (HomeAssistantError, TimeoutError, KeyError, TypeError, ValueError) as err:
                _LOGGER.warning("Das Bild ließ sich nicht übertragen, neuer Versuch in %s s: %s", RETRY, err)
                self._wait_until = self._hass.loop.time() + RETRY

    async def _call(self, name: str, data: dict[str, Any], answer: bool = False) -> dict[str, Any]:
        service = action(self._hass, self._device_id, name)
        if service is None:
            raise HomeAssistantError(f"Aktion {name} fehlt")
        async with asyncio.timeout(20):
            return (
                await self._hass.services.async_call("esphome", service, data, blocking=True, return_response=answer)
            ) or {}

    async def _push(self) -> None:
        if self._data:
            parts = [self._data[i : i + PART] for i in range(0, len(self._data), PART)]
            for i, part in enumerate(parts):
                await self._call(
                    "bild_senden",
                    {"pruefsumme": self.version, "teil": i, "teile": len(parts), "daten": b64encode(part).decode()},
                )
        else:
            await self._call("bild_loeschen", {})
        await self._save(self._data, False)

    async def _pull(self) -> None:
        """Die Kennung in Home Assistant hinkt kurz hinterher. Es zählt, was das Babyphone jetzt antwortet."""
        data = b""
        part, parts, version = 0, 1, None
        while part < parts:
            answer = await self._call("bild_lesen", {"teil": part}, answer=True)
            if version is None:
                version, parts = answer["bild"], int(answer["teile"])
                if version == (self.version or NONE):
                    return
                if version == NONE or parts > MAX_SIZE // PART:
                    break
            elif answer["bild"] != version:
                raise HomeAssistantError("Das Bild hat sich beim Lesen geändert")
            data += b64decode(answer["daten"])
            part += 1
        if version != (_version(data) or NONE):
            raise HomeAssistantError("Das Bild kam nicht vollständig an")
        await self._save(data, False)
