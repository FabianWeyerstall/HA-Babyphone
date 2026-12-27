# HA-Babyphone

Integration für ein selbst gebautes Babyphone mit ESP32, INMP441 und ESPHome. Du hörst in Home Assistant mit, bekommst Alarme aufs Handy und stellst alles auf einer Seite ein. WebRTC, go2rtc und eigene Automationen brauchst du nicht.

[![In HACS öffnen](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=FabianWeyerstall&repository=HA-Babyphone&category=integration)

[Funktionen](#funktionen) · [Babyphone bauen](#babyphone-bauen) · [In Home Assistant einrichten](#in-home-assistant-einrichten) · [Tablet als Elternstation](#tablet-als-elternstation) · [Gut zu wissen](#gut-zu-wissen)

## Funktionen

<img src="bilder/seite.png" alt="Seite Babyphone in Home Assistant: Alles ruhig, mit der Lautstärke der letzten zwei Minuten" width="300" align="right">

- **Mithören** direkt in Home Assistant, im Browser oder in der Home-Assistant-App
- **Alarm aufs Handy** bei einem Geräusch, dann jede Minute, solange es laut bleibt. „Verstanden“ beendet die Wiederholung.
- **Mehrere Handys:** Bei der Einrichtung wählst du aus, wer Mitteilungen bekommt.
- **Schalter „Überwachung“** auf der Seite, auf der Karte und als Entität für Automationen. Aus heißt: keine Alarme und keine Warnungen, auch wenn das Babyphone ausgesteckt ist. Schließt du es wieder an, kommt nur eine kurze Info. Ausschalten geht auch direkt aus der Störungsmitteilung.
- **Warnung**, wenn das Babyphone nicht erreichbar ist oder das Mikrofon keinen Ton liefert: sofort, nach einer und nach sechs Minuten, dann alle 15 Minuten
- **Empfindlichkeit** in Stufen oder als eigener Wert in dB
- **Ruhe einmessen:** Das Babyphone hört 10 Sekunden zu und stellt die Alarmschwelle passend zum Zimmer ein.
- **Rauschen ausblenden**, solange es still ist
- **Probealarm:** Das Babyphone tut so, als würde dein Kind weinen. So testest du die Mitteilung, im Zimmer bleibt es still.
- **Tablet als Elternstation:** Es spielt den Ton von selbst ab, sobald es laut wird, und zeigt, welches Babyphone es ist. Mehr dazu [unten](#tablet-als-elternstation).
- **Mehrere Babyphones:** Die Seite zeigt, welche gerade verbunden sind, und blendet kurz ein, wenn eins verschwindet oder wiederkommt.
- **Verlauf** der letzten 24 Stunden mit Uhrzeit und Lautstärke, ohne Tonaufnahme
- **Eigene Seite** in der Seitenleiste und eine **Karte** für jedes Dashboard
- **Eigene Automationen:** Geräusch, Lautstärke und Zustand stehen als Entitäten bereit.

Eine eigene Handy-App brauchst du nicht. Für Mitteilungen genügt die normale Home-Assistant-App. Der Ton bleibt in deinem Netz und läuft über keinen fremden Dienst.

<br clear="both">

## Babyphone bauen

### Teile

| Teil | Hinweis |
| --- | --- |
| Board, siehe unten | am besten ESP32-S3 Super Mini |
| Mikrofonmodul INMP441 | digital, I2S |
| 6 dünne Kabel | möglichst unter 10 cm |
| USB-C-Kabel und Netzteil | Das Kabel muss Daten übertragen können. |

**Welches Board?**

| Board | Wann | Vorlage |
| --- | --- | --- |
| ESP32-S3 Super Mini | **Empfohlen.** Klein und passt ins Gehäuse. | `babyphone-s3.yaml` |
| ESP32-S3-DevKitC-1 N16R8 | Wenn der WLAN-Empfang am Platz des Babyphones schlecht ist. Es ist größer und passt nicht ins Gehäuse. Andere Ausführungen als N16R8 brauchen eine eigene Vorlage. | `babyphone-devkit.yaml` |
| ESP32-C3 Super Mini | Nur, wenn du ihn schon hast. Er hat wenig Speicher: Bei mehreren aktiven Verbindungen gleichzeitig kann es zu Problemen kommen, zum Beispiel stockt der Ton oder das Babyphone nimmt keine weitere Verbindung an. | `babyphone-c3.yaml` |

### Verkabelung

| INMP441 | Board |
| --- | --- |
| VDD | 3V3 (**nicht** 5V) |
| GND | GND |
| L/R | GND |
| WS | 4 |
| SCK | 5 |
| SD | 6 |

Die Pin-Nummern sind bei allen Boards gleich, nur sitzen sie an anderen Stellen. Beim DevKit richtest du dich nach dem Aufdruck. Halte die kleine Öffnung des Mikrofons frei, dort kommt der Schall hinein.

| ESP32-S3 Super Mini | ESP32-C3 Super Mini |
| --- | --- |
| <img src="bilder/verkabelung-s3.png" alt="Verkabelung ESP32-S3 Super Mini mit INMP441" width="400"> | <img src="bilder/verkabelung-c3.png" alt="Verkabelung ESP32-C3 Super Mini mit INMP441" width="400"> |

### Gehäuse

| Geschlossen | Offen |
| --- | --- |
| <img src="bilder/gehaeuse.png" alt="Geschlossenes Gehäuse mit Schalllöchern im Deckel" width="400"> | <img src="bilder/gehaeuse-offen.png" alt="Deckel, zwei Klammern und Unterteil einzeln" width="340"> |

Das Gehäuse kommt aus dem 3D-Drucker. Du brauchst ein Unterteil, einen Deckel und **zwei** Klammern. Es gibt zwei Unterteile, Deckel und Klammern passen zu beiden:

| Unterteil | Höhe | Wofür |
| --- | --- | --- |
| [flach](gehaeuse/unterteil-flach.stl) | 14 mm | Kabel direkt angelötet |
| [für Stiftleisten](gehaeuse/unterteil-stiftleisten.stl) | 20,5 mm | Board mit angelöteten Stiftleisten |

Die flache Fassung gibt es fertig angeordnet mit allen Teilen als [3MF](gehaeuse/gehaeuse-flach-komplett.3mf). Die Grundfläche ist 50 × 34 mm, die Druckeinstellungen stehen schon in der 3MF:

| Teil | Stück | Wände | Füllung |
| --- | --- | --- | --- |
| Unterteil | 1 | 3 | 20 % |
| [Deckel](gehaeuse/deckel.stl) | 1 | 4 | 40 % |
| [Klammer](gehaeuse/klammer.stl) | 2 | 4 | 100 % |

Die Schichthöhe ist 0,2 mm. Der Deckel wird mit der Außenseite nach unten gedruckt. Das Mikrofon sitzt unter den Schalllöchern.

### Firmware

Du brauchst den [ESPHome Device Builder](https://esphome.io/guides/getting_started_hassio) ab 2026.12, zum Beispiel als Add-on in Home Assistant.

1. **Zwei Geheimnisse anlegen:** Trage im Device Builder unter *Secrets* ein:

   ```yaml
   babyphone_api_key: "…"                # erzeugen mit: openssl rand -base64 32
   babyphone_einrichten_passwort: "…"    # selbst ausdenken, mindestens 8 Zeichen
   ```

   Nimm für jedes Babyphone ein eigenes Einrichtungs-Passwort und gib es nicht weiter. Wer es kennt und in der Nähe ist, kann WLAN und Firmware ändern, sobald das Babyphone sein eigenes WLAN öffnet.
2. **Neues Gerät anlegen** und den Inhalt durch diese Zeilen ersetzen. Hast du ein anderes Board als den S3 Super Mini, tausche `babyphone-s3.yaml` gegen die Vorlage aus der [Tabelle oben](#teile).

   ```yaml
   substitutions:
     name: babyphone
     friendly_name: Babyphone
     api_schluessel: !secret babyphone_api_key
     einrichten_passwort: !secret babyphone_einrichten_passwort

   packages:
     babyphone: github://FabianWeyerstall/HA-Babyphone/firmware/babyphone-s3.yaml@main

   wifi:
     ssid: !secret wifi_ssid
     password: !secret wifi_password
   ```

   `wifi_ssid` und `wifi_password` stehen meist schon in deinen *Secrets*. Damit kennt das Babyphone dein WLAN vom ersten Start an.
3. **Aufspielen:** Wähle *Install > Manual download*, stecke den ESP per USB an den Computer und spiele die Datei mit Chrome oder Edge über [web.esphome.io](https://web.esphome.io) auf. Wird er nicht erkannt: BOOT gedrückt halten, RESET antippen, BOOT loslassen. Spätere Fassungen kommen über WLAN.

### WLAN später ändern

Zieht das Babyphone um oder hast du oben kein WLAN eingetragen, gibt es drei Wege. Ein neu eingetragenes WLAN ersetzt dabei das alte.

**Aus Home Assistant, per Bluetooth.** Dafür braucht Home Assistant Bluetooth oder einen [Bluetooth-Proxy](https://esphome.io/components/bluetooth_proxy) in der Nähe des Babyphones, der auch Verbindungen aufbauen kann. Empfänger, die nur zuhören, zum Beispiel von Shelly, reichen nicht.

1. Das Babyphone einstecken. Kennt es noch kein WLAN, ist es nach wenigen Sekunden bereit, sonst nach etwa 90 Sekunden.
2. In Home Assistant *Einstellungen > Geräte & Dienste* öffnen. Dort erscheint ein neues Gerät über **Improv via BLE**. Auf *Hinzufügen* tippen, Name und Passwort des WLANs eintragen. Erscheint es nicht von selbst, wähle *Integration hinzufügen > Improv via BLE*.
3. Wenn Home Assistant dich dazu auffordert, am Babyphone einmal kurz die Taste **OK** drücken (auf der Platine: BOOT). Ohne diesen Druck nimmt es kein WLAN an.

Steht das WLAN, schaltet das Babyphone Bluetooth wieder aus.

**Am Handy:**

1. Das Babyphone einstecken und etwa 90 Sekunden warten.
2. Am Handy das WLAN **Babyphone einrichten** wählen und das Passwort eingeben, das du dir ausgedacht hast.
3. Auf der Seite, die sich öffnet, dein WLAN auswählen und dessen Passwort eintragen. Öffnet sie sich nicht, rufe `http://192.168.4.1` auf.

**Am Computer** über das USB-Kabel auf [web.esphome.io](https://web.esphome.io). Findet das Babyphone sein WLAN später 90 Sekunden lang nicht, öffnet es wieder das eigene. Es heißt immer wie dein Gerät (`friendly_name`) mit dem Zusatz „einrichten“.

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

## Tablet als Elternstation

Ein Tablet mit offener Seite ersetzt das Elterngerät eines gekauften Babyphones. Solange es ruhig ist, bleibt es dunkel und still. Wird es laut, zeigt es groß den Namen des Babyphones und spielt den Ton ab. Weinen zwei Kinder, hörst du beide. Etwa 20 Sekunden nach dem letzten Geräusch ist es wieder still.

1. Auf dem Tablet die Seite **Babyphone** öffnen, zu *Elternstation* scrollen, dem Gerät einen Namen geben und auf *Elternstation auf diesem Gerät starten* tippen. Du hörst einen Testton.
2. Den Bildschirm anlassen. In der Home-Assistant-App auf dem iPad geht das in den Einstellungen unter *Kiosk-Modus*, unter Android in den Einstellungen der *Companion App*.
3. Das Tablet ans Ladekabel hängen und die Seite offen lassen.

Gut zu wissen:

- Der Ton kommt nur von Babyphones, deren Überwachung an ist. Die anderen stehen mit „Überwachung aus“ auf dem Bildschirm.
- Von selbst spielt nur das Gerät, auf dem du die Elternstation gestartet hast. Alle anderen zeigen an, wo sie läuft. Startest du eine zweite, entscheidest du, ob sie die erste ablöst oder zusätzlich läuft.
- Fällt ein Babyphone oder Home Assistant aus, wird der Bildschirm rot und das Tablet piept, bis du es ausschaltest oder alles wieder läuft.
- Meldet sich das Tablet länger als 75 Sekunden nicht mehr, zum Beispiel weil der Akku leer ist, bekommen die Handys eine Mitteilung. Beendest du die Elternstation selbst, kommt keine.
- Die Mitteilungen auf den Handys kommen weiter. Das Tablet selbst musst du dafür nicht auswählen, sonst bekommt es den Ton und die Mitteilung.
- Der Ton beginnt etwa 2 bis 3 Sekunden nach dem Geräusch. Was davor war, ist nicht zu hören.

## Gut zu wissen

- **Fällt Home Assistant oder das Internet zu Hause aus, kommt keine Warnung.** Verlass dich deshalb nicht allein darauf.
- Hat das Babyphone Strom, aber kein WLAN, zeigt die Seite auch das an. Dafür braucht Home Assistant Bluetooth in der Nähe.
- Ist das Babyphone ausgesteckt oder ohne WLAN, steht es nach etwa 25 Sekunden als „Keine Verbindung“ auf der Seite. Die Mitteilung kommt nach etwa 40 Sekunden. Ohne Mikrofon oder bei völliger Stille kann es bis zu einer Minute länger dauern.
- Bricht die Verbindung immer wieder ab, kommt dafür nur eine Mitteilung „Verbindung instabil“. Bleibt das Babyphone länger als fünf Minuten am Stück weg, meldet es sich erneut. Eine Erinnerung kommt nur, wenn es insgesamt eine Viertelstunde weg war und du nicht „Verstanden“ getippt hast.
- Kommt eine Mitteilung nicht durch, etwa ohne Internet, versucht Babyphone es weiter und zeigt unter „Reparaturen“ einen Hinweis.
- Stummschalter und Fokus am iPhone gelten auch für diese Alarme.
- Das Babyphone öffnet den Ton nur, während jemand zuhört, und schließt ihn spätestens 90 Sekunden danach. Vom Babyphone bis zu Home Assistant ist er nicht verschlüsselt, der Schlüssel dafür schon.
- Der Ton kommt etwa 2 Sekunden verzögert, damit kurze WLAN-Aussetzer nicht zu hören sind.
- Mithören geht nur bei geöffneter Seite, unterwegs nur mit Zugriff auf dein Home Assistant, zum Beispiel über VPN.

## Dank und Lizenz

Alles steht unter der [MIT-Lizenz](LICENSE). Die Integration ist eigenständig entstanden. Die Firmware baut auf [esp32-babyfoon](https://github.com/aukeboskma/esp32-babyfoon) von aukeboskma auf, ebenfalls MIT ([Lizenztext](firmware/LICENSE.esp32-babyfoon.md)). Danke dafür! Die Schrift ist [Gabarito](https://github.com/naipefoundry/gabarito) unter der SIL Open Font License ([Lizenztext](custom_components/babyphone/www/fonts/OFL.txt)).
