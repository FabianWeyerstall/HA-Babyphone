"""Babyphone: Mithören, Alarme und Einstellungen für das Babyphone mit ESPHome."""

from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import voluptuous as vol

from homeassistant.auth.permissions.const import POLICY_CONTROL, POLICY_READ
from homeassistant.components import frontend, panel_custom, websocket_api
from homeassistant.components.http import StaticPathConfig
from homeassistant.config_entries import ConfigEntry, ConfigEntryState
from homeassistant.const import STATE_UNAVAILABLE, STATE_UNKNOWN, Platform
from homeassistant.core import Event, HomeAssistant, callback
from homeassistant.exceptions import ConfigEntryNotReady, HomeAssistantError, Unauthorized
from homeassistant.helpers import config_validation as cv, device_registry as dr, entity_registry as er, issue_registry as ir
from homeassistant.helpers.event import async_track_entity_registry_updated_event, async_track_state_change_event
from homeassistant.helpers.start import async_at_started
from homeassistant.helpers.typing import ConfigType
from homeassistant.loader import async_get_integration
from homeassistant.util.hass_dict import HassKey

from .alarm import Alarm
from .audio import Audio
from .const import BABY, CONF_ACTIVE, CONF_DEVICE, CONF_FAULT, CONF_NOISE, CONF_PARENT, CONF_PHONES, CONF_WATCHES, DOMAIN, PANEL, PARENT
from .device import action, displays, entities, esphome_entry, nearby
from .picture import Picture, forget
from .push import notify_service
from .reach import watch
from .station import Stations

STATIONS: HassKey[Stations] = HassKey(f"{DOMAIN}_stations")

CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)


@dataclass
class Babyphone:
    """Was zu einem eingerichteten Babyphone läuft."""

    audio: Audio
    picture: Picture
    start_alarms: Callable[[], None]  # beendet die alten und richtet sich nach Optionen und Schalter
    alarms: list[Alarm] = field(default_factory=list)

    @callback
    def close_alarms(self) -> None:
        for alarm in self.alarms:
            alarm.close()
        self.alarms = []


type BabyphoneEntry = ConfigEntry[Babyphone]


@callback
def _name(hass: HomeAssistant, entry: ConfigEntry) -> str:
    device = dr.async_get(hass).async_get(entry.data[CONF_DEVICE])
    return (device.name_by_user or device.name or entry.title) if device else entry.title


@callback
def _is_parent(entry: ConfigEntry, found: dict[str, str]) -> bool:
    """Ohne die Entität "Rolle" sagt niemand mehr, wenn es wieder Babyphone ist. Dann gilt es als eines."""
    return "role" in found and entry.data.get(CONF_PARENT, False)


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    """Mithör-Seite und Karte. Beide stecken in derselben Datei."""
    version = (await async_get_integration(hass, DOMAIN)).version
    url = f"/{DOMAIN}_files/babyphone.js"
    www = Path(__file__).parent / "www"
    await hass.http.async_register_static_paths(
        [
            StaticPathConfig(url, str(www / "babyphone.js"), True),
            StaticPathConfig(f"/{DOMAIN}_files/fonts", str(www / "fonts"), True),
            StaticPathConfig(f"/{DOMAIN}_files/bilder", str(www / "bilder"), True),
        ]
    )
    hass.data[DOMAIN] = f"{url}?v={version}"
    hass.data[STATIONS] = Stations(hass)
    await hass.data[STATIONS].load()
    frontend.add_extra_js_url(hass, hass.data[DOMAIN])
    websocket_api.async_register_command(hass, ws_list)
    websocket_api.async_register_command(hass, ws_listen)
    websocket_api.async_register_command(hass, ws_station)
    websocket_api.async_register_command(hass, ws_picture)
    websocket_api.async_register_command(hass, ws_picture_set)
    return True


async def async_setup_entry(hass: HomeAssistant, entry: BabyphoneEntry) -> bool:
    device_id = entry.data[CONF_DEVICE]
    found = entities(hass, device_id)
    if "noise" not in found or "mic_fault" not in found:
        raise ConfigEntryNotReady("Das Babyphone fehlt in der Integration ESPHome")
    picture = Picture(hass, entry.entry_id, device_id)
    entry.runtime_data = Babyphone(Audio(hass, device_id), picture, lambda: start_alarms(hass))
    entry.async_on_unload(await picture.load())

    if PANEL not in hass.data.get(frontend.DATA_PANELS, {}):
        await panel_custom.async_register_panel(
            hass,
            frontend_url_path=PANEL,
            webcomponent_name="babyphone-panel",
            sidebar_title="Babyphone",
            sidebar_icon="mdi:baby-face-outline",
            module_url=hass.data[DOMAIN],
        )

    told: str | None = None  # Rolle, die noch aufs Handy muss

    @callback
    def start_alarms(_hass: HomeAssistant) -> None:
        nonlocal told
        entry.runtime_data.close_alarms()
        # Als Elternstation ist das eigene Mikrofon aus. Es gibt dann nichts zu melden, auch nicht, wenn sie aus ist.
        parent = _is_parent(entry, found)
        silent = [p for p in entry.options[CONF_PHONES] if notify_service(hass, p) is None]
        if silent:
            devices = [dr.async_get(hass).async_get(p) for p in silent]
            ir.async_create_issue(
                hass,
                DOMAIN,
                f"no_push_{entry.entry_id}",
                is_fixable=False,
                severity=ir.IssueSeverity.ERROR,
                translation_key="no_push",
                translation_placeholders={
                    "phones": ", ".join((d.name_by_user or d.name or "?") if d else "?" for d in devices)
                },
            )
        else:
            ir.async_delete_issue(hass, DOMAIN, f"no_push_{entry.entry_id}")

        @callback
        def turn_off() -> None:
            switch = er.async_get(hass).async_get_entity_id("switch", DOMAIN, entry.entry_id)
            hass.async_create_task(hass.services.async_call("switch", "turn_off", {"entity_id": switch}))

        entry.runtime_data.alarms = [
            Alarm(
                hass,
                entry.entry_id,
                lambda: _name(hass, entry),
                found,
                phone,
                entry.options[CONF_NOISE] and not parent,
                entry.options[CONF_FAULT] and not parent,
                entry.options.get(CONF_ACTIVE, True),
                turn_off,
                lambda: nearby(hass, device_id),
            )
            for phone in entry.options[CONF_PHONES]
        ]
        if told and entry.options.get(CONF_ACTIVE, True) and entry.options[CONF_FAULT]:
            for alarm in entry.runtime_data.alarms:
                alarm.tell_role(told)
        told = None

    @callback
    def role_changed(_event: Event | None = None) -> None:
        state = hass.states.get(found["role"])
        if state is None or state.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            return
        nonlocal told
        parent, watches = state.state == PARENT, state.state == BABY
        before = entry.data.get(CONF_WATCHES, not entry.data.get(CONF_PARENT, False))
        if watches != before:
            told = state.state  # sonst hörte die Überwachung unbemerkt auf
        if parent != entry.data.get(CONF_PARENT, False) or watches != entry.data.get(CONF_WATCHES):
            hass.config_entries.async_update_entry(entry, data={**entry.data, CONF_PARENT: parent, CONF_WATCHES: watches})
            if hass.is_running:  # sonst beginnen sie gleich von selbst
                start_alarms(hass)

    if "role" in found:
        role_changed()
        entry.async_on_unload(async_track_state_change_event(hass, [found["role"]], role_changed))

    @callback
    def watch_stations(_hass: HomeAssistant) -> None:
        hass.data[STATIONS].watch()

    await hass.config_entries.async_forward_entry_setups(entry, [Platform.SWITCH])
    entry.async_on_unload(async_at_started(hass, start_alarms))
    entry.async_on_unload(async_at_started(hass, watch_stations))
    if "level" in found:
        entry.async_create_background_task(
            hass, watch(hass, device_id, found["level"]), "babyphone reach"
        )

    @callback
    def renamed(event: Event) -> None:
        if event.data["action"] != "update" or "entity_id" in event.data["changes"]:
            hass.config_entries.async_schedule_reload(entry.entry_id)

    entry.async_on_unload(
        async_track_entity_registry_updated_event(hass, list(found.values()), renamed)
    )

    @callback
    def added(event: Event) -> None:
        """Nach einem Firmware-Update kommen Entitäten dazu, die Alarme kennen sie erst nach dem Neuladen."""
        late = {"batteries", "role"} - found.keys()
        if event.data["action"] == "create" and late & entities(hass, device_id).keys():
            hass.config_entries.async_schedule_reload(entry.entry_id)

    entry.async_on_unload(hass.bus.async_listen(er.EVENT_ENTITY_REGISTRY_UPDATED, added))
    return True


async def async_unload_entry(hass: HomeAssistant, entry: BabyphoneEntry) -> bool:
    if not await hass.config_entries.async_unload_platforms(entry, [Platform.SWITCH]):
        return False
    entry.runtime_data.audio.close()
    entry.runtime_data.close_alarms()
    ir.async_delete_issue(hass, DOMAIN, f"no_push_{entry.entry_id}")
    if not [e for e in hass.config_entries.async_loaded_entries(DOMAIN) if e is not entry]:
        frontend.async_remove_panel(hass, PANEL)
        hass.data[STATIONS].close()
    return True


async def async_remove_entry(hass: HomeAssistant, entry: ConfigEntry) -> None:
    await forget(hass, entry.entry_id)


@callback
def _allowed(hass: HomeAssistant, connection: websocket_api.ActiveConnection, entry: BabyphoneEntry) -> bool:
    """Wer das Geräusch nicht sehen darf, darf auch nicht zuhören."""
    noise = entities(hass, entry.data[CONF_DEVICE]).get("noise", "")
    return connection.user.permissions.check_entity(noise, POLICY_READ)


@callback
def _silent(hass: HomeAssistant, entry: BabyphoneEntry) -> int:
    """Handys, die gerade keine Mitteilung bekommen."""
    failing = sum(alarm.failing for alarm in entry.runtime_data.alarms)
    return max(failing, sum(notify_service(hass, p) is None for p in entry.options[CONF_PHONES]))


@callback
@websocket_api.websocket_command({vol.Required("type"): "babyphone/list"})
def ws_list(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Alle Babyphones mit ihren Entitäten, für Mithör-Seite und Karte."""
    known = displays(hass)
    hosts = {
        esphome.data.get("device_name"): _name(hass, entry)
        for entry in hass.config_entries.async_loaded_entries(DOMAIN)
        if (esphome := esphome_entry(hass, entry.data[CONF_DEVICE]))
    }
    connection.send_result(
        msg["id"],
        [
            {
                "entry_id": entry.entry_id,
                "name": _name(hass, entry),
                "phones": len(entry.options[CONF_PHONES]),
                "silent": _silent(hass, entry),
                "picture": entry.runtime_data.picture.version,
                "nearby": nearby(hass, entry.data[CONF_DEVICE]),
                # Unter diesen Kennungen melden sich Displays, die Home Assistant kennt, mit ihrem Akku
                "display": next((key for key, (device, _) in known.items() if device == entry.data[CONF_DEVICE]), None),
                "parent": _is_parent(entry, entities(hass, entry.data[CONF_DEVICE])),
                "hosts": hosts,  # Namen nach Gerätename, den nennt die Elternstation
                "displays": {key: name for key, (_, name) in known.items()},
                "reports": {"noise": entry.options[CONF_NOISE], "fault": entry.options[CONF_FAULT]},
                "entities": {
                    **entities(hass, entry.data[CONF_DEVICE]),
                    "notify": er.async_get(hass).async_get_entity_id("switch", DOMAIN, entry.entry_id),
                },
                "actions": {
                    name: action(hass, entry.data[CONF_DEVICE], name)
                    for name in (
                        "wlan_hinzufuegen",
                        "wlan_entfernen",
                        "wireguard_einrichten",
                        "wireguard_entfernen",
                        "bild_senden",
                    )
                },
            }
            for entry in hass.config_entries.async_loaded_entries(DOMAIN)
            if _allowed(hass, connection, entry)
        ],
    )


@callback
@websocket_api.websocket_command(
    {
        vol.Required("type"): "babyphone/listen",
        vol.Required("entry_id"): str,
        vol.Optional("adpcm", default=False): bool,
    }
)
def ws_listen(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Live-Ton, geht über die angemeldete Verbindung von Home Assistant."""
    if (entry := _loaded(hass, msg)) is None:
        connection.send_error(msg["id"], websocket_api.ERR_NOT_FOUND, "Babyphone nicht gefunden")
        return

    if not _allowed(hass, connection, entry):
        raise Unauthorized

    if not msg["adpcm"]:  # noch die Seite von vor dem Update
        connection.send_error(msg["id"], websocket_api.ERR_NOT_SUPPORTED, "Bitte lade die Seite neu.")
        return

    @callback
    def send(message: dict) -> None:
        connection.send_message(websocket_api.event_message(msg["id"], message))

    connection.send_result(msg["id"])
    connection.subscriptions[msg["id"]] = entry.runtime_data.audio.listen(send)


@callback
@websocket_api.websocket_command(
    {
        vol.Required("type"): "babyphone/station",
        vol.Required("action"): vol.In(["list", "start", "alive", "end"]),
        vol.Optional("station", default=""): vol.All(str, vol.Length(max=64)),
        vol.Optional("name", default="Tablet"): vol.All(str, vol.Length(min=1, max=40)),
        vol.Optional("replace", default=False): bool,
    }
)
def ws_station(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Elternstation starten, am Leben halten oder beenden. Antwortet mit allen, die laufen."""
    entries = hass.config_entries.async_loaded_entries(DOMAIN)
    if not any(_allowed(hass, connection, entry) for entry in entries):
        raise Unauthorized
    stations = hass.data[STATIONS]
    running = True
    match msg["action"]:
        case "start":
            stations.start(msg["station"], msg["name"], msg["replace"])
        case "alive":
            running = stations.alive(msg["station"], msg["name"])
        case "end":
            stations.end(msg["station"])
    connection.send_result(msg["id"], {"running": running, "stations": stations.overview()})


@callback
def _loaded(hass: HomeAssistant, msg: dict[str, Any]) -> BabyphoneEntry | None:
    entry = hass.config_entries.async_get_entry(msg["entry_id"])
    return entry if entry and entry.domain == DOMAIN and entry.state is ConfigEntryState.LOADED else None


@callback
@websocket_api.websocket_command({vol.Required("type"): "babyphone/picture", vol.Required("entry_id"): str})
def ws_picture(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Das Bild als JPEG in Base64."""
    if (entry := _loaded(hass, msg)) is None:
        connection.send_error(msg["id"], websocket_api.ERR_NOT_FOUND, "Babyphone nicht gefunden")
        return
    if not _allowed(hass, connection, entry):
        raise Unauthorized
    picture = entry.runtime_data.picture
    connection.send_result(msg["id"], {"version": picture.version, "data": picture.data})


@websocket_api.websocket_command(
    {
        vol.Required("type"): "babyphone/picture_set",
        vol.Required("entry_id"): str,
        vol.Required("data"): vol.All(str, vol.Length(max=200_000)),
    }
)
@websocket_api.async_response
async def ws_picture_set(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Neues Bild, fertig zugeschnitten. Leer löscht es."""
    if (entry := _loaded(hass, msg)) is None:
        connection.send_error(msg["id"], websocket_api.ERR_NOT_FOUND, "Babyphone nicht gefunden")
        return
    noise = entities(hass, entry.data[CONF_DEVICE]).get("noise", "")
    if not connection.user.permissions.check_entity(noise, POLICY_CONTROL):
        raise Unauthorized
    picture = entry.runtime_data.picture
    try:
        sent = await picture.set(msg["data"])
    except HomeAssistantError as err:
        connection.send_error(msg["id"], websocket_api.ERR_INVALID_FORMAT, str(err))
        return
    connection.send_result(msg["id"], {"version": picture.version, "sent": sent})
