"""elternstation: ein Display als Babyphone oder Elternstation.

- station.*, link_policy.h  Alarm, Verlauf, Einstellungen, Wahl zwischen Bluetooth und WLAN
- ui.*                      layout: rund, 466 x 466 mit Touch
- ui_quer.*                 layout: quer, 320 x 170 mit zwei Tasten
- font_*.c                  Schriften: Nunito und Font Awesome Free, beide SIL OFL 1.1
- picture_loader.*, background.h  Hintergrundbild fürs runde Display
- playback.*, pmic.h        Lautsprecher und Akkuanzeige, beides freiwillig

Die Verbindung zum Babyphone steckt in eltern_link, ganz ohne Oberfläche.
"""

from esphome import automation
import esphome.codegen as cg
from esphome.components import (
    audio_stream,
    babyphone,
    bild,
    esp32_ble,
    esp32_ble_client,
    esp32_ble_tracker,
    i2c,
    speaker,
    time,
)
from esphome.components.lvgl.defines import add_lv_use
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_SPEAKER, CONF_TIME_ID, CONF_TRIGGER_ID
from esphome.core import CORE, CoroPriority, coroutine_with_priority

AUTO_LOAD = ["eltern_link", "esp32_ble_client", "ring_buffer"]
DEPENDENCIES = ["audio_stream", "babyphone", "lvgl", "mdns", "wifi"]

CONF_AUDIO_STREAM_ID = "audio_stream_id"
CONF_BABYPHONE_ID = "babyphone_id"
CONF_RADIO_ID = "radio_id"
CONF_ON_BRIGHTNESS = "on_brightness"
CONF_ON_AMPLIFIER = "on_amplifier"
CONF_ON_TONE = "on_tone"
CONF_LAYOUT = "layout"
CONF_PMIC = "pmic"
CONF_PICTURE_ID = "picture_id"
CONF_POWER_BUTTON = "power_button"
CONF_POWER_PIN = "power_pin"
CONF_ON_POWER_OFF = "on_power_off"

elternstation_ns = cg.esphome_ns.namespace("elternstation")
ElternstationComponent = elternstation_ns.class_("ElternstationComponent", cg.Component)
Pmic = elternstation_ns.class_("Pmic", i2c.I2CDevice)
ParentBle = elternstation_ns.class_("ParentBle", esp32_ble_client.BLEClientBase)
FloatTrigger = automation.Trigger.template(cg.float_)
BoolTrigger = automation.Trigger.template(cg.bool_)
ToneTrigger = automation.Trigger.template(cg.bool_, cg.float_)


def _rtc_pin(value):
    """Nur die Nummer: Der Pin gehört schon der Taste oder dem Display. Im Tiefschlaf geht beim S3 nur 0 bis 21."""
    number = cv.string(value).upper().removeprefix("GPIO")
    return cv.int_range(min=0, max=21)(number)


CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ElternstationComponent),
            cv.GenerateID(CONF_RADIO_ID): cv.declare_id(ParentBle),
            cv.GenerateID(CONF_AUDIO_STREAM_ID): cv.use_id(audio_stream.AudioStreamComponent),
            cv.GenerateID(CONF_BABYPHONE_ID): cv.use_id(babyphone.BabyphoneComponent),
            cv.Optional(CONF_LAYOUT, default="rund"): cv.one_of("rund", "quer", lower=True),
            # Ohne Lautsprecher meldet die Elternstation nur mit Licht
            cv.Exclusive(CONF_SPEAKER, "ton"): cv.use_id(speaker.Speaker),
            # Ausschalten, nur layout quer: obere Taste halten. Dieselbe Taste schaltet wieder ein.
            cv.Optional(CONF_POWER_BUTTON): _rtc_pin,
            # Schaltet den Strom des Displays, HIGH ist an
            cv.Optional(CONF_POWER_PIN): _rtc_pin,
            cv.Optional(CONF_ON_POWER_OFF): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(automation.Trigger.template())}, single=True
            ),
            # Stromchip AXP2101 für die Akkuanzeige
            cv.Optional(CONF_PMIC): cv.Schema({cv.GenerateID(): cv.declare_id(Pmic)}).extend(
                i2c.i2c_device_schema(0x34)
            ),
            # Hintergrundbild, nur beim runden Display
            cv.OnlyWith(CONF_PICTURE_ID, "bild"): cv.use_id(bild.BildComponent),
            cv.GenerateID(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
            # Helligkeit 0 bis 1
            cv.Required(CONF_ON_BRIGHTNESS): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(FloatTrigger)}, single=True
            ),
            # Verstärker an oder aus
            cv.Optional(CONF_ON_AMPLIFIER): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(BoolTrigger)}, single=True
            ),
            # Summer, nur ohne Lautsprecher: Warnung oder Geräusch, Lautstärke 0 bis 1
            cv.Exclusive(CONF_ON_TONE, "ton"): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ToneTrigger)}, single=True
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(esp32_ble_tracker.ESP_BLE_DEVICE_SCHEMA)
)


def _final_validate(config):
    # Die Oberfläche ist in C++ geschrieben, LVGL muss trotzdem wissen, was sie benutzt
    add_lv_use("arc", "flex", "label", "line")
    if config[CONF_LAYOUT] == "rund" and CONF_PICTURE_ID in config:
        add_lv_use("image", "tjpgd")
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


# So früh wegen check_wake, das muss vor safe_mode laufen (siehe elternstation.h). Der Rest kommt wie üblich.
@coroutine_with_priority(CoroPriority.PLATFORM)
async def to_code(config):
    if config[CONF_LAYOUT] == "quer" and CONF_POWER_BUTTON in config:
        cg.add(
            cg.RawExpression(
                f"{ElternstationComponent}::check_wake({config[CONF_POWER_BUTTON]}, {config.get(CONF_POWER_PIN, -1)})"
            )
        )
    CORE.add_job(_build, config)


@coroutine_with_priority(CoroPriority.COMPONENT)
async def _build(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    if config[CONF_LAYOUT] == "quer":
        cg.add_define("USE_STATION_LANDSCAPE")
        if CONF_POWER_BUTTON in config:
            cg.add(var.set_power_off(config[CONF_POWER_BUTTON], config.get(CONF_POWER_PIN, -1)))
            if conf := config.get(CONF_ON_POWER_OFF):
                trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID])
                cg.add(var.set_power_off_trigger(trigger))
                await automation.build_automation(trigger, [], conf)
    if CONF_SPEAKER in config:
        cg.add_define("USE_STATION_SPEAKER")
        cg.add(var.set_speaker(await cg.get_variable(config[CONF_SPEAKER])))
    if CONF_PMIC in config:
        cg.add_define("USE_STATION_PMIC")
        pmic = cg.new_Pvariable(config[CONF_PMIC][CONF_ID])
        await i2c.register_i2c_device(pmic, config[CONF_PMIC])
        cg.add(var.set_pmic(pmic))

    radio = cg.new_Pvariable(config[CONF_RADIO_ID])
    await cg.register_component(radio, {})
    await esp32_ble_tracker.register_client(radio, config)
    cg.add(var.set_radio(radio))

    cg.add(var.set_stream(await cg.get_variable(config[CONF_AUDIO_STREAM_ID])))
    cg.add(var.set_babyphone(await cg.get_variable(config[CONF_BABYPHONE_ID])))
    if CONF_PICTURE_ID in config and config[CONF_LAYOUT] == "rund":
        picture = await cg.get_variable(config[CONF_PICTURE_ID])
        cg.add(var.set_picture(cg.RawExpression(f"&{picture}->store()")))
    cg.add(var.set_time(await cg.get_variable(config[CONF_TIME_ID])))

    for key, setter, args in (
        (CONF_ON_BRIGHTNESS, var.add_brightness_trigger, [(cg.float_, "x")]),
        (CONF_ON_AMPLIFIER, var.add_amplifier_trigger, [(cg.bool_, "x")]),
        (CONF_ON_TONE, var.add_tone_trigger, [(cg.bool_, "warnung"), (cg.float_, "lautstaerke")]),
    ):
        if key not in config:
            continue
        trigger = cg.new_Pvariable(config[key][CONF_TRIGGER_ID])
        cg.add(setter(trigger))
        await automation.build_automation(trigger, args, config[key])
