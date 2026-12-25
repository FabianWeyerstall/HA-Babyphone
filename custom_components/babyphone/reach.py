"""Merkt früher als ESPHome, wenn das Babyphone ausgesteckt ist oder das WLAN fehlt."""

import asyncio
import logging
from socket import SOCK_STREAM

from homeassistant.config_entries import ConfigEntry, ConfigEntryState
from homeassistant.const import CONF_HOST, CONF_PORT, STATE_UNAVAILABLE, STATE_UNKNOWN
from homeassistant.core import HomeAssistant
from homeassistant.util import dt as dt_util

from .device import esphome_entry

_LOGGER = logging.getLogger(__name__)

# Mit Mikrofon ändert sich die Lautstärke jede Sekunde. Bleibt sie stehen, ist das erst ein Verdacht:
# Ohne Mikrofon oder bei völliger Stille steht sie auch.
QUIET = 8
# Antwortet es trotzdem, wird seltener gefragt. Jede Frage kostet das Babyphone Speicher und Funkzeit.
RARELY = 60
# Bei schwachem WLAN braucht das Babyphone manchmal über eine Sekunde für eine Antwort
TRIES = 3
TIMEOUT = 4


async def _first(hosts: list[str], port: int) -> tuple[asyncio.StreamReader, asyncio.StreamWriter]:
    """Nimmt die letzte Adresse, wenn keine davor geht."""
    for host in hosts[:-1]:
        try:
            async with asyncio.timeout(TIMEOUT / len(hosts)):
                return await asyncio.open_connection(host, port)
        except OSError:
            continue
    return await asyncio.open_connection(hosts[-1], port)


async def _answers(host: str, port: int) -> bool:
    try:
        async with asyncio.timeout(TIMEOUT):
            found = await asyncio.get_running_loop().getaddrinfo(host, port, type=SOCK_STREAM)
    except OSError:  # auch TimeoutError. Ein Name, der sich nicht auflöst, sagt nichts über das Babyphone.
        return True
    try:
        async with asyncio.timeout(TIMEOUT):
            _, writer = await _first([address[0] for *_, address in found], port)
    except ConnectionRefusedError:  # Es ist da und startet gerade
        return True
    except OSError:  # auch TimeoutError
        return False
    writer.close()
    return True


async def _gone(host: str, port: int) -> bool:
    for _ in range(TRIES):
        if await _answers(host, port):
            return False
        await asyncio.sleep(1)
    return True


async def watch(hass: HomeAssistant, device_id: str, level: str) -> None:
    """ESPHome selbst braucht rund 90 Sekunden. So lange stünde auf der Seite noch „Ruhig“."""

    def suspicious() -> ConfigEntry | None:
        state = hass.states.get(level)
        if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            return None
        if (dt_util.utcnow() - state.last_reported).total_seconds() < QUIET:
            return None
        entry = esphome_entry(hass, device_id)
        return entry if entry and entry.state is ConfigEntryState.LOADED else None

    pause = QUIET
    while True:
        await asyncio.sleep(2)
        try:
            if (entry := suspicious()) is None:
                pause = QUIET
                continue
            if not await _gone(entry.data[CONF_HOST], entry.data[CONF_PORT]):
                await asyncio.sleep(pause)
                pause = min(2 * pause, RARELY)
            elif suspicious():
                # Danach sind alle Entitäten "nicht verfügbar", und ESPHome sucht das Babyphone von selbst wieder
                _LOGGER.warning("Das Babyphone antwortet nicht mehr")
                await hass.config_entries.async_reload(entry.entry_id)
        except Exception:  # Kein Fehler darf die Überwachung beenden
            _LOGGER.exception("Unerwarteter Fehler beim Prüfen der Verbindung")
            await asyncio.sleep(QUIET)
