"""audio_stream: der Kern (aus esp32-babyfoon 2.3.0, erweitert).

Mikrofon, Filter, Geraeuscherkennung, Testgeraeusche und Zuhoererplaetze. Bietet selbst nichts im Netz an, das
machen die Komponenten babyphone (App und Elternstation) und ha_audio (Home Assistant).
"""

from esphome import automation
import esphome.codegen as cg
from esphome.components import microphone, sensor
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_MICROPHONE, CONF_TRIGGER_ID, PLATFORM_ESP32

AUTO_LOAD = ["audio", "ring_buffer", "sensor"]
DEPENDENCIES = ["microphone"]
CODEOWNERS = []

CONF_MAX_CLIENTS = "max_clients"
CONF_CLIENTS = "clients"
CONF_BUFFER_DURATION = "buffer_duration"
CONF_NOISE_GATE = "noise_gate"
CONF_THRESHOLD = "threshold"
CONF_HOLD = "hold"
CONF_ON_TUNE = "on_tune"
CONF_HIGH_PASS = "high_pass"
CONF_LEVEL_OFFSET = "level_offset"
CONF_ON_THRESHOLD = "on_threshold"
CONF_ON_GATE = "on_gate"

audio_stream_ns = cg.esphome_ns.namespace("audio_stream")
AudioStreamComponent = audio_stream_ns.class_("AudioStreamComponent", cg.Component)
TuneTrigger = audio_stream_ns.class_("TuneTrigger", automation.Trigger.template())
ThresholdTrigger = audio_stream_ns.class_(
    "ThresholdTrigger", automation.Trigger.template(cg.float_)
)
GateTrigger = audio_stream_ns.class_("GateTrigger", automation.Trigger.template(cg.bool_))


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(AudioStreamComponent),
            cv.Optional(CONF_MICROPHONE, default={}): microphone.microphone_source_schema(
                min_bits_per_sample=16, max_bits_per_sample=16
            ),
            cv.Optional(CONF_MAX_CLIENTS, default=2): cv.int_range(1, 4),
            cv.Optional(CONF_BUFFER_DURATION, default="500ms"): cv.All(
                cv.positive_time_period_milliseconds,
                cv.Range(
                    min=cv.TimePeriod(milliseconds=100), max=cv.TimePeriod(seconds=3)
                ),
            ),
            # Startwaarden; vanuit Home Assistant aan te passen (zie YAML)
            cv.Optional(CONF_NOISE_GATE, default={}): cv.Schema(
                {
                    cv.Optional("enabled", default=False): cv.boolean,
                    cv.Optional(CONF_THRESHOLD, default=-40): cv.float_range(
                        min=-90, max=0
                    ),
                    cv.Optional(CONF_HOLD, default="2500ms"): cv.positive_time_period_milliseconds,
                }
            ),
            # Bromfilter: hoogdoorlaatfilter in Hz (0 = uit)
            cv.Optional(CONF_HIGH_PASS, default="150Hz"): cv.Any(
                cv.All(cv.frequency, cv.Range(min=0, max=1000)), cv.one_of(0)
            ),
            # Wordt uitgevoerd als de app op "Ruis inmeten" drukt
            cv.Optional(CONF_ON_TUNE): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(TuneTrigger)}
            ),
            # dBFS -> ungefährer Schallpegel in dB
            cv.Optional(CONF_LEVEL_OFFSET, default=0): cv.float_range(min=0, max=200),
            # Einstellungen aus der App
            cv.Optional(CONF_ON_THRESHOLD): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ThresholdTrigger)}
            ),
            cv.Optional(CONF_ON_GATE): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(GateTrigger)}
            ),
            cv.Optional(CONF_CLIENTS): sensor.sensor_schema(
                accuracy_decimals=0,
                icon="mdi:headphones",
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on([PLATFORM_ESP32]),
)

FINAL_VALIDATE_SCHEMA = cv.Schema(
    {
        cv.Optional(
            CONF_MICROPHONE
        ): microphone.final_validate_microphone_source_schema("audio_stream"),
    },
    extra=cv.ALLOW_EXTRA,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    mic_source = await microphone.microphone_source_to_code(
        config[CONF_MICROPHONE], passive=False
    )
    cg.add(var.set_microphone_source(mic_source))
    cg.add(var.set_max_clients(config[CONF_MAX_CLIENTS]))
    cg.add(var.set_buffer_duration(config[CONF_BUFFER_DURATION]))

    cg.add(var.set_high_pass(float(config[CONF_HIGH_PASS])))

    gate = config[CONF_NOISE_GATE]
    cg.add(var.set_gate_enabled(gate["enabled"]))
    cg.add(var.set_gate_threshold(gate[CONF_THRESHOLD]))
    cg.add(var.set_gate_hold(gate[CONF_HOLD]))

    for conf in config.get(CONF_ON_TUNE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID])
        cg.add(var.add_tune_trigger(trigger))
        await automation.build_automation(trigger, [], conf)

    cg.add(var.set_level_offset(config[CONF_LEVEL_OFFSET]))
    for conf in config.get(CONF_ON_THRESHOLD, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID])
        cg.add(var.add_threshold_trigger(trigger))
        await automation.build_automation(trigger, [(cg.float_, "x")], conf)
    for conf in config.get(CONF_ON_GATE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID])
        cg.add(var.add_gate_trigger(trigger))
        await automation.build_automation(trigger, [(cg.bool_, "x")], conf)

    if CONF_CLIENTS in config:
        sens = await sensor.new_sensor(config[CONF_CLIENTS])
        cg.add(var.set_clients_sensor(sens))
