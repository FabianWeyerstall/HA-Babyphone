"""Einrichtung: Babyphone und iPhones auswählen."""

from typing import Any

import voluptuous as vol

from homeassistant.config_entries import ConfigFlow, ConfigFlowResult, OptionsFlowWithReload
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers import device_registry as dr, selector
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from .alarm import notify_service
from .const import CONF_DEVICE, CONF_FAULT, CONF_NOISE, CONF_PHONES, DOMAIN
from .device import entities

OPTIONS = {
    vol.Optional(CONF_PHONES, default=list): selector.DeviceSelector(
        selector.DeviceSelectorConfig(integration="mobile_app", multiple=True)
    ),
    vol.Required(CONF_NOISE, default=True): bool,
    vol.Required(CONF_FAULT, default=True): bool,
}


@callback
def _errors(hass: HomeAssistant, user_input: dict[str, Any]) -> dict[str, str]:
    """Ein Handy ohne Mitteilungen soll hier auffallen und nicht erst nachts."""
    silent = [phone for phone in user_input[CONF_PHONES] if notify_service(hass, phone) is None]
    return {CONF_PHONES: "no_push"} if silent else {}


class BabyphoneConfigFlow(ConfigFlow, domain=DOMAIN):
    VERSION = 1

    @staticmethod
    @callback
    def async_get_options_flow(config_entry):
        return BabyphoneOptionsFlow()

    async def async_step_zeroconf(self, discovery_info: ZeroconfServiceInfo) -> ConfigFlowResult:
        """Ein Babyphone meldet sich im Netz. ESPHome muss es zuerst einbinden, dort steht der Schlüssel."""
        mac = dr.format_mac(discovery_info.properties.get("mac", ""))
        await self.async_set_unique_id(mac)
        self._abort_if_unique_id_configured()
        self.context["title_placeholders"] = {
            "name": discovery_info.properties.get("friendly_name", "Babyphone")
        }
        return await self.async_step_user()

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        devices = {
            device.id: device
            for entry in self.hass.config_entries.async_entries("esphome")
            for device in dr.async_entries_for_config_entry(dr.async_get(self.hass), entry.entry_id)
            if "noise" in (found := entities(self.hass, device.id)) and "mic_fault" in found
        }
        taken = {entry.data[CONF_DEVICE] for entry in self._async_current_entries()}
        free = [device_id for device_id in devices if device_id not in taken]
        errors = _errors(self.hass, user_input) if user_input is not None else {}
        if user_input is not None and not errors:
            device = devices[user_input.pop(CONF_DEVICE)]
            macs = [value for kind, value in device.connections if kind == dr.CONNECTION_NETWORK_MAC]
            await self.async_set_unique_id(macs[0] if macs else device.id, raise_on_progress=False)
            self._abort_if_unique_id_configured()
            return self.async_create_entry(
                title=device.name_by_user or device.name or "Babyphone",
                data={CONF_DEVICE: device.id},
                options=user_input,
            )
        if not free:
            if self.source == "zeroconf":
                # Bleibt als Fund stehen, bis ESPHome das Babyphone kennt
                return self.async_show_form(step_id="esphome", data_schema=vol.Schema({}))
            return self.async_abort(reason="already_configured" if devices else "no_babyphone")
        choice = selector.SelectSelector(
            selector.SelectSelectorConfig(
                options=[
                    selector.SelectOptionDict(
                        value=i, label=devices[i].name_by_user or devices[i].name or "Babyphone"
                    )
                    for i in free
                ]
            )
        )
        return self.async_show_form(
            step_id="user",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema({vol.Required(CONF_DEVICE, default=free[0]): choice, **OPTIONS}), user_input
            ),
            errors=errors,
        )

    async def async_step_esphome(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        return await self.async_step_user()


class BabyphoneOptionsFlow(OptionsFlowWithReload):
    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        errors = _errors(self.hass, user_input) if user_input is not None else {}
        if user_input is not None and not errors:
            # Der Schalter Mitteilungen steht auch in den Optionen, aber nicht in diesem Formular
            return self.async_create_entry(data={**self.config_entry.options, **user_input})
        return self.async_show_form(
            step_id="init",
            data_schema=self.add_suggested_values_to_schema(
                vol.Schema(OPTIONS), user_input or self.config_entry.options
            ),
            errors=errors,
        )
