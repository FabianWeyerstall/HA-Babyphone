"""eltern_link: die Elternseite der Verbindung zum Babyphone, ohne Oberflaeche.

- baby_client.*                ueber WLAN
- parent_ble.*, live_client.*  ueber Bluetooth, samt Koppeln ohne Handy
Benutzt wird es von der Komponente elternstation. Wird von selbst geladen.
"""

import esphome.config_validation as cv

AUTO_LOAD = ["esp32_ble_client", "protokoll"]

CONFIG_SCHEMA = cv.Schema({})


async def to_code(config):
    pass
