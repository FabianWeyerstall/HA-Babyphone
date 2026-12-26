"""Schalter für die Überwachung durch ein Babyphone."""

from typing import Any

from homeassistant.components.switch import SwitchEntity
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback

from .const import CONF_ACTIVE, CONF_DEVICE


async def async_setup_entry(
    hass: HomeAssistant, entry, async_add_entities: AddConfigEntryEntitiesCallback
) -> None:
    async_add_entities([Notifications(hass, entry)])


class Notifications(SwitchEntity):
    """Aus heißt: keine Alarme und keine Warnungen, nur eine Info beim Anschließen. Steht in den Optionen und übersteht so jeden Neustart."""

    _attr_has_entity_name = True
    _attr_translation_key = "notifications"
    _attr_should_poll = False

    def __init__(self, hass: HomeAssistant, entry) -> None:
        self._entry = entry
        self._attr_unique_id = entry.entry_id
        # Gehört zum Gerät, das ESPHome angelegt hat
        self.device_entry = dr.async_get(hass).async_get(entry.data[CONF_DEVICE])

    @property
    def is_on(self) -> bool:
        return self._entry.options.get(CONF_ACTIVE, True)

    async def async_turn_on(self, **kwargs: Any) -> None:
        self._set(True)

    async def async_turn_off(self, **kwargs: Any) -> None:
        self._set(False)

    @callback
    def _set(self, active: bool) -> None:
        if active == self.is_on:
            return
        self.hass.config_entries.async_update_entry(
            self._entry, options={**self._entry.options, CONF_ACTIVE: active}
        )
        self._entry.runtime_data.start_alarms()
        self.async_write_ha_state()
