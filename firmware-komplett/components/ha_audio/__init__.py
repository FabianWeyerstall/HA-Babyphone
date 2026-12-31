"""ha_audio: Ton zum Mithoeren in Home Assistant.

go2rtc kann unsere Verschluesselung nicht. Deshalb gibt es hier, getrennt vom Weg der App, einen eigenen kleinen
Server mit eigenem Schluessel und eigenem Port. Er bietet nur den Ton und laeuft nur, solange er eingeschaltet ist.
"""

import esphome.codegen as cg
from esphome.components import audio_stream, socket
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PORT

AUTO_LOAD = ["socket"]
DEPENDENCIES = ["audio_stream", "network"]

CONF_AUDIO_STREAM_ID = "audio_stream_id"

ha_audio_ns = cg.esphome_ns.namespace("ha_audio")
HaAudioComponent = ha_audio_ns.class_("HaAudioComponent", cg.Component)


def _consume_sockets(config):
    """1 wartender Socket und 2 Verbindungen (MAX_CONNECTIONS in ha_audio.h)"""
    socket.consume_sockets(1, "ha_audio", socket.SocketType.TCP_LISTEN)(config)
    socket.consume_sockets(2, "ha_audio", socket.SocketType.TCP)(config)
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(HaAudioComponent),
            cv.GenerateID(CONF_AUDIO_STREAM_ID): cv.use_id(audio_stream.AudioStreamComponent),
            cv.Optional(CONF_PORT, default=8081): cv.port,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _consume_sockets,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_stream(await cg.get_variable(config[CONF_AUDIO_STREAM_ID])))
    cg.add(var.set_port(config[CONF_PORT]))
