"""bild: ein Bild, das zum Babyphone gehört.

Es liegt im Babyphone selbst. Elternstationen mit rundem Display holen es sich als Hintergrund, Home Assistant zeigt es
als Profilbild. Hinein kommt es über die App (babyphone/wlan_server.*) oder Home Assistant (packages/home-assistant-bild.yaml).
Ausgeschnitten und verkleinert wird vorher, hier kommt immer ein fertiges JPEG mit 466 x 466 Punkten an.
"""

from esphome import automation
import esphome.codegen as cg
from esphome.components import babyphone
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TRIGGER_ID

DEPENDENCIES = ["esp32"]

CONF_BABYPHONE_ID = "babyphone_id"
CONF_ON_CHANGE = "on_change"

bild_ns = cg.esphome_ns.namespace("bild")
BildComponent = bild_ns.class_("BildComponent", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(BildComponent),
        # Ohne das Paket Verbindung gibt es nur den Weg über Home Assistant
        cv.OnlyWith(CONF_BABYPHONE_ID, "babyphone"): cv.use_id(babyphone.BabyphoneComponent),
        cv.Optional(CONF_ON_CHANGE): automation.validate_automation(
            {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(automation.Trigger.template())}, single=True
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add_define("USE_PICTURE")
    if CONF_BABYPHONE_ID in config:
        baby = await cg.get_variable(config[CONF_BABYPHONE_ID])
        cg.add(baby.set_picture(cg.RawExpression(f"&{var}->store()")))
    if CONF_ON_CHANGE in config:
        trigger = cg.new_Pvariable(config[CONF_ON_CHANGE][CONF_TRIGGER_ID])
        cg.add(var.add_change_trigger(trigger))
        await automation.build_automation(trigger, [], config[CONF_ON_CHANGE])
