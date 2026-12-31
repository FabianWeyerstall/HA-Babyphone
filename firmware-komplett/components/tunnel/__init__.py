"""tunnel: macht aus der ESPHome-Komponente wireguard einen Zugang, den man am Gerät einstellt statt in der Firmware.

1. Speichert den Zugang (QR-Code oder .conf-Datei) und ob er eingeschaltet ist.
2. Leitet Verbindungen zu Home Assistant durch den Tunnel, und nur diese. WLAN, App, Bluetooth und die Namensauflösung
   bleiben im örtlichen Netz. Die Adresse von Home Assistant lernt das Babyphone zu Hause von selbst.
3. Nennt Home Assistant zum Mithören die Tunneladresse, wenn es selbst durch den Tunnel verbunden ist.
"""

import esphome.codegen as cg
from esphome.components import babyphone, ha_audio, wireguard
import esphome.config_validation as cv
from esphome.const import CONF_ID

DEPENDENCIES = ["wireguard", "api", "babyphone", "ha_audio"]

CONF_BABYPHONE_ID = "babyphone_id"
CONF_HA_AUDIO_ID = "ha_audio_id"
CONF_WIREGUARD_ID = "wireguard_id"

tunnel_ns = cg.esphome_ns.namespace("tunnel")
TunnelComponent = tunnel_ns.class_("TunnelComponent", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(TunnelComponent),
        cv.GenerateID(CONF_BABYPHONE_ID): cv.use_id(babyphone.BabyphoneComponent),
        cv.GenerateID(CONF_HA_AUDIO_ID): cv.use_id(ha_audio.HaAudioComponent),
        cv.GenerateID(CONF_WIREGUARD_ID): cv.use_id(wireguard.Wireguard),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_wireguard(await cg.get_variable(config[CONF_WIREGUARD_ID])))
    baby = await cg.get_variable(config[CONF_BABYPHONE_ID])
    cg.add(baby.wlan_server().set_tunnel(var))
    audio = await cg.get_variable(config[CONF_HA_AUDIO_ID])
    cg.add(audio.set_tunnel_address(cg.RawExpression(f"[]() {{ return {var}->address_in_use(); }}")))
