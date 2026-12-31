"""Feste Namen der Integration Babyphone."""

DOMAIN = "babyphone"
PANEL = "babyphone"

CONF_DEVICE = "device_id"
CONF_PHONES = "phones"
CONF_NOISE = "noise"
CONF_FAULT = "fault"
CONF_ACTIVE = "active"  # der Schalter Überwachung
CONF_PARENT = "parent"  # zuletzt Elternstation, auch wenn das Gerät gerade weg ist

CONF_WATCHES = "watches"  # zuletzt Babyphone, das eigene Mikrofon war also an

PARENT = "Elternstation"  # Werte der Entität "Rolle", dazu gibt es "Nicht gewählt"
BABY = "Babyphone"

# Namen der Entitäten aus firmware/packages. Darüber findet die Integration sie am ESPHome-Gerät.
NAMES = {
    "noise": "Geräusch",
    "mic_fault": "Mikrofon ohne Ton",
    "level": "Lautstärke",
    "reported": "Geräusch gemeldet",
    "reported_level": "Lautstärke des letzten Geräuschs",
    "sensitivity": "Empfindlichkeit",
    "threshold": "Alarmschwelle",
    "gate": "Rauschen ausblenden",
    "bluetooth": "Bluetooth-Verbindung",
    "tune": "Ruhe einmessen",
    "test": "Testgeräusch",
    "wifi": "WLAN",
    "uptime": "Laufzeit",
    "wifi_saved": "Gespeicherte WLANs",
    "wireguard": "WireGuard",
    "tunnel": "WireGuard-Tunnel",
    "vpn_home": "WireGuard in diesem WLAN aus",
    "picture": "Bild",
    "batteries": "Akkus",
    "role": "Rolle",  # nur Geräte mit Display
    "baby": "Gekoppelt mit",
}
