"""babyphone: der verschluesselte Weg zur iPhone-App und zur Elternstation.

- merkt sich bis zu 6 WLANs und verbindet sich mit dem, das gerade da ist
- erzeugt beim ersten Start einen eigenen Schluessel und gibt ihn beim Koppeln weiter
- wlan_server.*   Meldungen, Ton und Einstellungen ueber WLAN
- live_*.*        dasselbe ueber Bluetooth
- improv.*        WLAN aus Home Assistant eintragen, ueber Bluetooth und nur nach einem Tastendruck
- messages.*      was erzaehlt wird, auf beiden Wegen gleich
Beide Gegenstellen sprechen dieselbe Sprache (Komponente protokoll). Home Assistant kommt hier nicht vor.
"""

import esphome.codegen as cg
from esphome.components import audio_stream, binary_sensor, esp32_ble, esp32_ble_server, socket, wifi
from esphome.components.esp32_ble import CONF_BLE_ID
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_PORT, CONF_SPEAKER, CONF_VOLUME

AUTO_LOAD = ["esp32_ble", "esp32_ble_server", "protokoll", "socket"]
DEPENDENCIES = ["esp32", "wifi", "audio_stream"]

CONF_AUDIO_STREAM_ID = "audio_stream_id"
CONF_BLE_SERVER_ID = "ble_server_id"
CONF_STRICT_PAIRING = "strict_pairing"
CONF_BLUETOOTH_LINK = "bluetooth_link"
CONF_IPHONE_BEACON = "iphone_beacon"
CONF_TALK = "talk"
CONF_IMPROV_BUTTON = "improv_button"
CONF_PAIRING_BUTTON = "pairing_button"
MAX_NETWORKS = 6  # muss zu MAX_NETWORKS in babyphone.h passen

babyphone_ns = cg.esphome_ns.namespace("babyphone")
BabyphoneComponent = babyphone_ns.class_("BabyphoneComponent", cg.Component)


def _speaker_id(value):
    # speaker nur laden, wenn Hineinsprechen benutzt wird
    from esphome.components import speaker

    return cv.use_id(speaker.Speaker)(value)


def _consume_sockets(config):
    """1 wartender Socket und 8 Verbindungen (MAX_CONNECTIONS in wlan_server.h)"""
    socket.consume_sockets(1, "babyphone", socket.SocketType.TCP_LISTEN)(config)
    socket.consume_sockets(10, "babyphone", socket.SocketType.TCP)(config)
    return config


CONFIG_SCHEMA = cv.All(cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(BabyphoneComponent),
        cv.GenerateID(CONF_AUDIO_STREAM_ID): cv.use_id(audio_stream.AudioStreamComponent),
        cv.GenerateID(CONF_BLE_ID): cv.use_id(esp32_ble.ESP32BLE),
        # true: Koppeln nur nach echtem Einstecken, nicht nach automatischen Neustarts
        cv.Required(CONF_STRICT_PAIRING): cv.boolean,
        # Dauerhafte Bluetooth-Verbindung (Alarm, Pegel und Ton ohne WLAN), solange in der App nichts gewählt wurde
        cv.Optional(CONF_BLUETOOTH_LINK, default=False): cv.boolean,
        cv.GenerateID(CONF_BLE_SERVER_ID): cv.use_id(esp32_ble_server.BLEServer),
        # Nach dem Einstecken als iBeacon melden, damit das iPhone eine Mitteilung zeigt
        cv.Optional(CONF_IPHONE_BEACON, default=False): cv.boolean,
        # WLAN aus Home Assistant über Bluetooth eintragen (Improv). Ohne Druck auf diese Taste gilt nichts.
        cv.Optional(CONF_IMPROV_BUTTON): cv.use_id(binary_sensor.BinarySensor),
        # Koppeln nur nach Druck auf diese Taste. Ohne die Zeile genügt das Zeitfenster nach dem Einstecken.
        cv.Optional(CONF_PAIRING_BUTTON): cv.use_id(binary_sensor.BinarySensor),
        cv.Optional(CONF_PORT, default=8080): cv.port,
        # Hineinsprechen aus der App
        cv.Optional(CONF_TALK): cv.Schema(
            {
                cv.Required(CONF_SPEAKER): _speaker_id,
                cv.Optional(CONF_VOLUME, default=0.5): cv.percentage,
            }
        ),
    }
).extend(cv.COMPONENT_SCHEMA), _consume_sockets)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    stream = await cg.get_variable(config[CONF_AUDIO_STREAM_ID])
    cg.add(var.set_stream(stream))
    server = await cg.get_variable(config[CONF_BLE_SERVER_ID])
    cg.add(var.set_ble_server(server))
    cg.add(var.set_strict_pairing(config[CONF_STRICT_PAIRING]))

    cg.add(var.set_live_default(config[CONF_BLUETOOTH_LINK]))
    cg.add(var.set_iphone_beacon(config[CONF_IPHONE_BEACON]))
    cg.add(var.wlan_server().set_port(config[CONF_PORT]))
    if CONF_IMPROV_BUTTON in config:
        button = await cg.get_variable(config[CONF_IMPROV_BUTTON])
        cg.add(var.enable_improv())
        cg.add(button.add_on_state_callback(cg.RawExpression(f"[](bool x) {{ if (x) {var}->improv_button(); }}")))
    if CONF_PAIRING_BUTTON in config:
        button = await cg.get_variable(config[CONF_PAIRING_BUTTON])
        cg.add(var.enable_pairing_button())
        cg.add(button.add_on_state_callback(cg.RawExpression(f"[](bool x) {{ if (x) {var}->pairing_button(); }}")))
    if CONF_TALK in config:
        talk = config[CONF_TALK]
        cg.add(var.wlan_server().set_talk_speaker(await cg.get_variable(talk[CONF_SPEAKER]), talk[CONF_VOLUME]))

    ble = await cg.get_variable(config[CONF_BLE_ID])
    esp32_ble.register_gatts_event_handler(ble, var)
    esp32_ble.register_gap_event_handler(ble, var)
    cg.add_define("USE_ESP32_BLE_UUID")
    cg.add_define("USE_ESP32_BLE_ADVERTISING")

    wifi.request_wifi_network_slots(MAX_NETWORKS)
    wifi.request_wifi_scan_results()
    wifi.request_wifi_scan_results_listener()
