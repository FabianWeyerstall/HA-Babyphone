# HA-Babyphone

Integration für ein selbst gebautes Babyphone mit ESP32, INMP441 und ESPHome. Du hörst in Home Assistant mit, bekommst Alarme aufs Handy und stellst alles auf einer Seite ein. WebRTC, go2rtc und eigene Automationen brauchst du nicht.

- **Seite „Babyphone“** in der Seitenleiste: mithören, Empfindlichkeit, Probealarm, WLANs, Verlauf der letzten 24 Stunden
- **Karte** für jedes Dashboard: Zustand und Mithören
- **Alarme:** sofort bei einem Geräusch, dann jede Minute, solange es laut bleibt. „Verstanden“ beendet die Wiederholung.
- **Warnung**, wenn das Babyphone nicht erreichbar ist oder das Mikrofon keinen Ton liefert: fünfmal im Abstand von einer Minute, dann alle 15 Minuten

## Voraussetzungen

- Home Assistant ab 2026.1 und [HACS](https://hacs.xyz)
- Babyphone-Firmware ab 4.1.0 mit dem Paket Home Assistant (noch nicht veröffentlicht)
- für Mitteilungen die Home-Assistant-App auf dem Handy

## Einrichten

1. Füge das Babyphone unter *Einstellungen > Geräte & Dienste* mit **ESPHome** hinzu.
2. HACS öffnen, oben rechts *Benutzerdefinierte Repositories*, `https://github.com/FabianWeyerstall/HA-Babyphone` mit dem Typ *Integration* eintragen und **HA-Babyphone** herunterladen.
3. Home Assistant neu starten.
4. Unter *Geräte & Dienste* bei **Babyphone** auf *Hinzufügen* tippen, Handys auswählen, fertig.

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
