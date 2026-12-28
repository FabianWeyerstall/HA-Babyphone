"""Elternstationen: Tablets, auf denen die Seite dauerhaft offen ist und den Ton von selbst abspielt."""

import asyncio
from collections.abc import Callable
from dataclasses import dataclass, field
from datetime import timedelta
import hashlib
import time
from typing import Any

from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, callback
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.helpers.storage import Store

from .const import CONF_ACTIVE, CONF_PHONES, DOMAIN, PANEL
from .push import RETRY, send

# Die Seite meldet sich alle 15 Sekunden, ein Browser im Hintergrund nur jede Minute
MISSING = 75
FORGET = 24 * 3600  # so lange steht eine verschwundene noch in der Liste
CHECK = timedelta(seconds=5)
TRIES = 60
MOST = 10


@dataclass
class Station:
    """Ein Gerät, das jemand ausdrücklich als Elternstation gestartet hat."""

    name: str
    seen: float = field(default_factory=time.monotonic)
    missing: bool = False
    tasks: set[asyncio.Task] = field(default_factory=set)  # Mitteilungen, die noch unterwegs sind
    latest: object = None  # die neueste, ältere sind überholt


class Stations:
    """Merkt sich die laufenden und warnt die Handys, wenn sich eine nicht mehr meldet."""

    def __init__(self, hass: HomeAssistant) -> None:
        self._hass = hass
        self._store: Store[dict[str, str]] = Store(hass, 1, f"{DOMAIN}.stations")
        self._running: dict[str, Station] = {}
        self._ended: set[str] = set()  # beendet, während sie selbst noch lief
        self._stop: list[CALLBACK_TYPE] = []

    async def load(self) -> None:
        """Auch nach einem Neustart von Home Assistant muss auffallen, dass eine fehlt."""
        self._running = {key: Station(name) for key, name in (await self._store.async_load() or {}).items()}

    @callback
    def watch(self) -> None:
        """Läuft, solange ein Babyphone eingerichtet ist."""
        if self._stop:
            return
        now = time.monotonic()
        for station in self._running.values():
            station.seen = now  # Home Assistant war weg, nicht die Elternstation
        self._stop = [
            async_track_time_interval(self._hass, self._check, CHECK, cancel_on_shutdown=True),
            self._hass.bus.async_listen("mobile_app_notification_action", self._on_action),
        ]

    @callback
    def close(self) -> None:
        while self._stop:
            self._stop.pop()()

    @callback
    def overview(self) -> list[dict[str, Any]]:
        return [{"id": key, "name": s.name, "missing": s.missing} for key, s in self._running.items()]

    @callback
    def start(self, key: str, name: str, replace: bool) -> None:
        if replace:
            for other in [k for k in self._running if k != key]:
                self.end(other)
        self._ended.discard(key)
        self._add(key, name)

    @callback
    def alive(self, key: str, name: str) -> bool:
        """False, wenn sie inzwischen an einem anderen Gerät beendet wurde."""
        if key in self._ended:
            return False
        if key in self._running:
            self._seen(self._running[key], key)
        else:
            self._add(key, name)
        return True

    @callback
    def end(self, key: str) -> None:
        self._ended.add(key)
        if (station := self._running.pop(key, None)) is None:
            return
        if station.missing:
            self._tell(station, key, None)
        self._save()

    @callback
    def _add(self, key: str, name: str) -> None:
        if (station := self._running.get(key)) is None:
            while len(self._running) >= MOST:
                self.end(next(iter(self._running)))
            station = self._running[key] = Station(name)
        station.name = name
        self._seen(station, key)
        self._save()

    @callback
    def _seen(self, station: Station, key: str) -> None:
        station.seen = time.monotonic()
        if station.missing:
            station.missing = False
            self._tell(station, key, f"„{station.name}“ läuft wieder.")

    @callback
    def _save(self) -> None:
        self._store.async_delay_save(lambda: {key: s.name for key, s in self._running.items()}, 1)

    @callback
    def _check(self, _now: Any) -> None:
        now = time.monotonic()
        for key, station in list(self._running.items()):
            if now - station.seen > FORGET:
                self.end(key)
            elif not station.missing and now - station.seen > MISSING:
                station.missing = True
                self._tell(
                    station,
                    key,
                    f"„{station.name}“ meldet sich nicht mehr. Dort hörst du dein Kind gerade nicht.",
                )

    def _phones(self) -> set[str]:
        """Handys aller Babyphones, die gerade überwachen."""
        return {
            phone
            for entry in self._hass.config_entries.async_loaded_entries(DOMAIN)
            if entry.options.get(CONF_ACTIVE, True)
            for phone in entry.options[CONF_PHONES]
        }

    @staticmethod
    def _tag(key: str) -> str:
        return f"BABYPHONE_STATION_{hashlib.sha256(key.encode()).hexdigest()[:16].upper()}"

    @callback
    def _on_action(self, event: Event) -> None:
        for key in list(self._running):
            if event.data.get("action") == self._tag(key):
                self.end(key)

    @callback
    def _tell(self, station: Station, key: str, text: str | None) -> None:
        """Eine neue Mitteilung ersetzt die alte, None löscht sie."""
        for task in station.tasks:
            task.cancel()
        station.tasks = set()
        latest = station.latest = object()
        if text is None:
            # Auch wenn die Überwachung inzwischen aus ist: Die alte Warnung soll verschwinden
            entries = self._hass.config_entries.async_loaded_entries(DOMAIN)
            phones = {phone for entry in entries for phone in entry.options[CONF_PHONES]}
        else:
            phones = self._phones()
        for phone in phones:
            task = self._hass.async_create_background_task(
                self._send(phone, self._tag(key), text, station.missing, lambda: station.latest is latest),
                "babyphone station",
            )
            station.tasks.add(task)
            task.add_done_callback(station.tasks.discard)

    async def _send(
        self, phone: str, tag: str, text: str | None, missing: bool, current: Callable[[], bool]
    ) -> None:
        page = f"/{PANEL}"
        data: dict[str, Any] = {"tag": tag, "url": page, "clickAction": page}
        title: str | None = None
        if text is None:
            text = "clear_notification"
        elif missing:
            title = "Elternstation gestört"
            data |= {"priority": "high", "actions": [{"action": tag, "title": "Elternstation beenden"}]}
        else:
            title = "Elternstation"
            data["push"] = {"interruption-level": "passive"}
        tries = TRIES

        def late(problem: str | None) -> bool:
            """Im WLAN zeigt sich erst später, dass das Handy nicht antwortet."""
            nonlocal tries
            tries -= 1
            return problem is not None and tries > 0

        for _ in range(TRIES):
            if await send(self._hass, phone, title, text, data, current, late) is None:
                return
            await asyncio.sleep(RETRY)
