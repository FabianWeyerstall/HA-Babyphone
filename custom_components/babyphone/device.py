"""Findet Entitäten und Aktionen des Babyphones, das ESPHome schon eingebunden hat."""

import time

from homeassistant.config_entries import ConfigEntry
from homeassistant.const import STATE_UNAVAILABLE
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr, entity_registry as er
from homeassistant.util import dt as dt_util

from .const import NAMES

BLUETOOTH_SEEN = 90  # Sekunden. Wer sendet, tut das mehrmals je Sekunde, aber nicht jeder Empfänger hört alles.
BLUETOOTH_LATE = 5  # so lange nach dem Ausfall kann noch ein Paket von davor eintreffen


@callback
def entities(hass: HomeAssistant, device_id: str) -> dict[str, str]:
    """Entitäts-IDs nach Aufgabe. Deaktivierte und fehlende stehen nicht darin."""
    by_name = {
        entry.original_name: entry.entity_id
        for entry in er.async_entries_for_device(er.async_get(hass), device_id)
    }
    return {role: by_name[name] for role, name in NAMES.items() if name in by_name}


@callback
def esphome_entry(hass: HomeAssistant, device_id: str) -> ConfigEntry | None:
    """Der Eintrag in ESPHome, zu dem das Babyphone gehört."""
    for entry in hass.config_entries.async_entries("esphome"):
        devices = dr.async_entries_for_config_entry(dr.async_get(hass), entry.entry_id)
        if any(d.id == device_id for d in devices):
            return entry
    return None


@callback
def displays(hass: HomeAssistant) -> dict[str, tuple[str, str]]:
    """Geräte-ID und Name aller ESPHome-Geräte nach der Kennung, mit der ein Display seinen Akku meldet.

    Das sind die letzten acht Stellen seiner Adresse im WLAN (app_number in der Firmware).
    """
    return {
        mac.replace(":", "")[-8:].lower(): (device.id, device.name_by_user or device.name or "Elternstation")
        for entry in hass.config_entries.async_entries("esphome")
        for device in dr.async_entries_for_config_entry(dr.async_get(hass), entry.entry_id)
        for kind, mac in device.connections
        if kind == dr.CONNECTION_NETWORK_MAC
    }


@callback
def action(hass: HomeAssistant, device_id: str, name: str) -> str | None:
    """Name der ESPHome-Aktion, None wenn die Firmware sie nicht hat oder das Gerät noch nie verbunden war."""
    entry = esphome_entry(hass, device_id)
    if entry and (host := entry.data.get("device_name")):
        service = f"{host.replace('-', '_')}_{name}"
        if hass.services.has_service("esphome", service):
            return service
    return None


@callback
def nearby(hass: HomeAssistant, device_id: str) -> bool:
    """Das Babyphone ist weg, Home Assistant empfängt es aber noch über Bluetooth. Es hat also Strom.

    Es zählt nur, was nach dem Ausfall ankam. Sonst gälte auch ein gerade ausgestecktes als eingeschaltet.
    """
    noise = hass.states.get(entities(hass, device_id).get("noise", ""))
    if "bluetooth" not in hass.config.components or noise is None or noise.state != STATE_UNAVAILABLE:
        return False
    limit = min(BLUETOOTH_SEEN, (dt_util.utcnow() - noise.last_changed).total_seconds() - BLUETOOTH_LATE)
    from homeassistant.components import bluetooth  # noqa: PLC0415, nur wer Bluetooth hat, braucht es

    entry = esphome_entry(hass, device_id)
    device = dr.async_get(hass).async_get(device_id)
    names = {entry.data.get("device_name")} if entry else set()
    # Espressif zählt für Bluetooth zwei Adressen weiter als fürs WLAN
    macs = {
        dr.format_mac(f"{int(mac.replace(':', ''), 16) + 2:012x}")
        for kind, mac in (device.connections if device else ())
        if kind == dr.CONNECTION_NETWORK_MAC
    }
    now = time.monotonic()
    return any(
        now - info.time < limit and (info.name in names or dr.format_mac(info.address) in macs)
        for info in bluetooth.async_discovered_service_info(hass, connectable=False)
    )
