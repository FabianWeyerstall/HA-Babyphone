"""Findet Entitäten und Aktionen des Babyphones, das ESPHome schon eingebunden hat."""

from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr, entity_registry as er

from .const import NAMES


@callback
def entities(hass: HomeAssistant, device_id: str) -> dict[str, str]:
    """Entitäts-IDs nach Aufgabe. Deaktivierte und fehlende stehen nicht darin."""
    by_name = {
        entry.original_name: entry.entity_id
        for entry in er.async_entries_for_device(er.async_get(hass), device_id)
    }
    return {role: by_name[name] for role, name in NAMES.items() if name in by_name}


@callback
def action(hass: HomeAssistant, device_id: str, name: str) -> str | None:
    """Name der ESPHome-Aktion, None wenn die Firmware sie nicht hat oder das Gerät noch nie verbunden war."""
    for entry in hass.config_entries.async_entries("esphome"):
        devices = dr.async_entries_for_config_entry(dr.async_get(hass), entry.entry_id)
        if any(d.id == device_id for d in devices) and (host := entry.data.get("device_name")):
            service = f"{host.replace('-', '_')}_{name}"
            if hass.services.has_service("esphome", service):
                return service
    return None
