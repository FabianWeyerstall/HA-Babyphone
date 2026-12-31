"""protokoll: die gemeinsame Sprache von Babyphone, Elternstation und iPhone-App.

- secure.*          Verschluesselung (Noise, mit Monocypher), fuer WLAN und Bluetooth
- live_protocol.h   Bluetooth: Kennungen, Tonpakete, Text in Stuecken
Dasselbe in Swift: ios/Babyphone/Secure.swift und LiveProtocol.swift. Wer hier etwas aendert, muss alle drei
Seiten anpassen; simulator/live_protocol_test.sh vergleicht sie. Wird von selbst geladen.
"""

import esphome.config_validation as cv

CONFIG_SCHEMA = cv.Schema({})


async def to_code(config):
    pass
