# HA-Babyphone

Integration für ein selbst gebautes Babyphone mit ESP32, INMP441 und ESPHome. Du hörst in Home Assistant mit, bekommst Alarme aufs Handy und stellst alles auf einer Seite ein. WebRTC, go2rtc und eigene Automationen brauchst du nicht.

[![In HACS öffnen](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=FabianWeyerstall&repository=HA-Babyphone&category=integration)

[Funktionen](#funktionen) · [Babyphone bauen](#babyphone-bauen) · [In Home Assistant einrichten](#in-home-assistant-einrichten) · [Gut zu wissen](#gut-zu-wissen)

## Funktionen

<img src="bilder/seite.png" alt="Seite Babyphone in Home Assistant mit Mithören, Empfindlichkeit und Verlauf" width="300" align="right">

- **Mithören** direkt in Home Assistant, im Browser oder in der Home-Assistant-App
- **Alarm aufs Handy** bei einem Geräusch, dann jede Minute, solange es laut bleibt. „Verstanden“ beendet die Wiederholung.
- **Mehrere Handys:** Bei der Einrichtung wählst du aus, wer Mitteilungen bekommt.
- **Warnung**, wenn das Babyphone nicht erreichbar ist oder das Mikrofon keinen Ton liefert: fünfmal im Abstand von einer Minute, dann alle 15 Minuten
- **Empfindlichkeit** in Stufen oder als eigener Wert in dB
- **Ruhe einmessen:** Das Babyphone hört 10 Sekunden zu und stellt die Alarmschwelle passend zum Zimmer ein.
- **Rauschen ausblenden**, solange es still ist
- **Probealarm**, um alles einmal durchzuspielen
- **Verlauf** der letzten 24 Stunden mit Uhrzeit und Lautstärke, ohne Tonaufnahme
- **Eigene Seite** in der Seitenleiste und eine **Karte** für jedes Dashboard
- **Eigene Automationen:** Geräusch, Lautstärke und Zustand stehen als Entitäten bereit.

Eine eigene Handy-App brauchst du nicht. Für Mitteilungen genügt die normale Home-Assistant-App. Der Ton bleibt in deinem Netz und läuft über keinen fremden Dienst.

<br clear="both">

## Babyphone bauen

### Teile

| Teil | Hinweis |
| --- | --- |
| ESP32-C3 Super Mini oder ESP32-S3 Super Mini | 4 MB Flash |
| Mikrofonmodul INMP441 | digital, I2S |
| 6 dünne Kabel | möglichst unter 10 cm |
| USB-C-Kabel und Netzteil | Das Kabel muss Daten übertragen können. |

### Verkabelung

| INMP441 | Super Mini |
| --- | --- |
| VDD | 3V3 (**nicht** 5V) |
| GND | GND |
| L/R | GND |
| WS | 4 |
| SCK | 5 |
| SD | 6 |

Die Belegung ist bei beiden Boards gleich, aber die Pins sitzen an anderen Stellen. Halte die kleine Öffnung des Mikrofons frei, dort kommt der Schall hinein.

| ESP32-C3 Super Mini | ESP32-S3 Super Mini |
| --- | --- |
| <img src="bilder/verkabelung-c3.png" alt="Verkabelung ESP32-C3 Super Mini mit INMP441" width="400"> | <img src="bilder/verkabelung-s3.png" alt="Verkabelung ESP32-S3 Super Mini mit INMP441" width="400"> |

### Firmware

<!-- FIRMWARE -->
Die Firmware (ab Version 4.1.0) ist noch nicht veröffentlicht.
<!-- /FIRMWARE -->

## In Home Assistant einrichten

Du brauchst Home Assistant ab 2026.1, [HACS](https://hacs.xyz) und für Mitteilungen die Home-Assistant-App auf dem Handy.

1. **Babyphone hinzufügen:** Unter *Einstellungen > Geräte & Dienste* erscheint es als neues **ESPHome**-Gerät.
2. **Integration laden:** Tippe auf den Knopf und lade **HA-Babyphone** herunter.

   [![In HACS öffnen](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=FabianWeyerstall&repository=HA-Babyphone&category=integration)

   Ohne den Knopf: HACS öffnen, oben rechts *Benutzerdefinierte Repositories*, `https://github.com/FabianWeyerstall/HA-Babyphone` mit dem Typ *Integration* eintragen.
3. **Home Assistant neu starten.**
4. **Integration einrichten:** Tippe auf den Knopf oder wähle unter *Geräte & Dienste* bei **Babyphone** *Hinzufügen*. Dann wählst du die Handys aus, fertig.

   [![Integration hinzufügen](https://my.home-assistant.io/badges/config_flow_start.svg)](https://my.home-assistant.io/redirect/config_flow_start/?domain=babyphone)

Handys und Meldungen änderst du später dort über das Zahnrad.

**Karte hinzufügen:** Dashboard bearbeiten, *Karte hinzufügen*, **Babyphone** wählen. Bei mehreren Babyphones gibst du mit `name:` an, welches gemeint ist.

## Gut zu wissen

- **Fällt Home Assistant oder das Internet zu Hause aus, kommt keine Warnung.** Verlass dich deshalb nicht allein darauf.
- Dass ein Babyphone ausgesteckt ist, bemerkt Home Assistant erst nach etwa 2 Minuten.
- Stummschalter und Fokus am iPhone gelten auch für diese Alarme.
- Das Babyphone öffnet den Ton nur, während jemand zuhört, und schließt ihn spätestens 90 Sekunden danach. Vom Babyphone bis zu Home Assistant ist er nicht verschlüsselt, der Schlüssel dafür schon.
- Mithören geht nur bei geöffneter Seite, unterwegs nur mit Zugriff auf dein Home Assistant, zum Beispiel über VPN.

## Dank und Lizenz

Diese Integration ist eigenständig entstanden und steht unter der [MIT-Lizenz](LICENSE). Die Firmware des Babyphones baut auf [esp32-babyfoon](https://github.com/aukeboskma/esp32-babyfoon) von aukeboskma auf, ebenfalls MIT. Danke dafür!
