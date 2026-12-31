# HA-Babyphone

**Deutsch** · [English](README.en.md)

Ein Babyphone zum Selberbauen für Home Assistant.

Im Kinderzimmer steht ein kleines Board mit Mikrofon, kaum größer als eine Streichholzschachtel. Solange dein Kind schläft, siehst du auf dem Handy „Alles ruhig“. Wird es laut, bekommst du eine Mitteilung. Dann tippst du auf **Live mithören** und hörst selbst, ob es nur im Schlaf brabbelt oder dich braucht.

Der Ton geht vom Babyphone zu deinem eigenen Home Assistant und von dort zu dir. Dazwischen steht kein fremder Dienst, du brauchst kein Konto und kein Abo. Aufgenommen wird nichts. Gespeichert werden nur Uhrzeit und Lautstärke, damit du morgens nachsehen kannst, wie die Nacht war.

Aus dem einen Babyphone ist mit der Zeit mehr geworden: ein altes Tablet als Elternstation, kleine Displays für den Nachttisch, ein Tunnel nach Hause für die Nacht bei den Großeltern und eine eigene iPhone-App. Du musst davon nichts bauen. Fang mit dem Babyphone selbst an, der Rest lässt sich später ergänzen.

<img src="bilder/ha-handy.png" alt="Vier Handy-Ansichten: Alles ruhig, Du hörst live mit, Geräusch erkannt, Keine Verbindung">

**Du brauchst kein Vorwissen.** Die Anleitung führt dich in fünf Schritten vom Einkauf bis zum ersten Alarm:

1. [Teile besorgen](#1-teile-besorgen)
2. [Mikrofon anschließen](#2-mikrofon-anschließen)
3. [Programm aufspielen mit ESPHome](#3-programm-aufspielen-mit-esphome)
4. [In Home Assistant einrichten](#4-in-home-assistant-einrichten)
5. [Testen](#5-testen)

Danach: [So bedienst du es](#so-bedienst-du-es) · [Bild einstellen](#bild-einstellen) · [Tablet als Elternstation](#tablet-als-elternstation) · [WLAN später ändern](#wlan-später-ändern) · [Gehäuse drucken](#gehäuse-drucken) · [Komplette Firmware](#komplette-firmware-für-app-displays-und-wireguard) · [Displays](#displays-als-elternstation) · [WireGuard](#von-unterwegs-mit-wireguard) · [iPhone-App](#iphone-app) · [Wenn etwas nicht klappt](#wenn-etwas-nicht-klappt)

> [!CAUTION]
> **Das ist ein Bastelprojekt, kein Medizinprodukt und kein geprüftes Babyphone.** Benutze es nur unter Aufsicht. Es überwacht weder Atmung noch Herzschlag und ersetzt nicht, dass jemand in der Nähe ist und nach dem Kind sieht.
>
> Es hängt an deinem WLAN und an Home Assistant. Fällt eines davon aus, der Strom oder dein Handy, **kommt kein Alarm**. Verlass dich deshalb nie allein darauf. Halte Kabel und Akku außer Reichweite deines Kindes. Nachbau und Benutzung geschehen auf eigene Verantwortung.
>
> Lass am Anfang ein gekauftes Babyphone mitlaufen und mach ein paar Testläufe. Was schon erprobt ist und was nicht, steht unter [Stand der Tests](#stand-der-tests).

## Das kann es

- **Live mithören** im Browser oder in der Home-Assistant-App
- **Alarm aufs Handy** bei einem Geräusch, dann jede Minute, solange es laut bleibt. „Verstanden“ beendet die Wiederholung. Mehrere Handys sind möglich.
- **Warnung**, wenn das Babyphone nicht erreichbar ist oder das Mikrofon keinen Ton liefert
- **Schalter „Überwachung“**, wenn du gerade keine Alarme brauchst
- **Empfindlichkeit** in drei Stufen oder genau in Dezibel (dB)
- **Verlauf** der letzten 24 Stunden mit Uhrzeit und Lautstärke, ohne Tonaufnahme
- **Mehrere Babyphones** auf einer Seite
- **Ein Bild je Babyphone**, zum Beispiel ein Foto deines Kindes oder eines von [zehn Beispielbildern](#bild-einstellen)
- **Tablet als Elternstation**, die den Ton von selbst abspielt
- **Karte** für dein Dashboard und Entitäten für eigene Automationen

## 1. Teile besorgen

| Teil | Worauf du achten musst |
| --- | --- |
| Ein Board, siehe unten | ESP32-S3 Super Mini oder ESP32-S3-DevKitC-1 |
| Mikrofon **INMP441** | als fertiges kleines Modul |
| 6 dünne Kabel | möglichst unter 10 cm |
| USB-C-Kabel | Es muss Daten übertragen können. Reine Ladekabel gehen nicht. |
| USB-Netzteil | ein normales Handy-Netzteil genügt |

Außerdem brauchst du:

- **Home Assistant** ab Version 2026.1
- einen **Computer** mit Chrome, Edge oder Firefox ab 151 für das erste Aufspielen. Safari kann das nicht.
- die **Home-Assistant-App** auf jedem Handy, das Alarme bekommen soll
- einen Lötkolben, falls bei Board oder Mikrofon die Stiftleisten nicht angelötet sind

**Welches Board?** Beide können dasselbe.

| | ESP32-S3 Super Mini | ESP32-S3-DevKitC-1 N16R8 |
| --- | --- | --- |
| Größe | sehr klein | größer |
| Gut, wenn | es unauffällig sein soll | du es leichter bekommst oder das WLAN am Platz des Babyphones schwach ist |
| Beim Kauf | | Es muss **N16R8** sein (16 MB Flash, 8 MB PSRAM). Für andere Ausführungen passt die Vorlage nicht. |
| Vorlage in Schritt 3 | `babyphone-s3.yaml` | `babyphone-devkit.yaml` |
| Gehäuse | [ja](#gehäuse-drucken) | [ja](#gehäuse-drucken) |

## 2. Mikrofon anschließen

**Das Board darf dabei nicht am Strom hängen.** Verbinde die sechs Anschlüsse des Mikrofons so:

| Mikrofon | Board | Farbe im Bild |
| --- | --- | --- |
| VDD | **3V3**, niemals 5V | rot |
| GND | GND (auch „G“) | schwarz |
| L/R | GND (auch „G“) | schwarz |
| WS | 4 | blau |
| SCK | 5 | orange |
| SD | 6 | grün |

Die Nummern sind bei beiden Boards gleich, sie sitzen nur an anderen Stellen. Richte dich immer nach dem Aufdruck.

| ESP32-S3 Super Mini | ESP32-S3-DevKitC-1 |
| :---: | :---: |
| <img src="bilder/verkabelung-s3.png" alt="Verkabelung: ESP32-S3 Super Mini mit INMP441" width="400"> | <img src="bilder/verkabelung-devkit.png" alt="Verkabelung: ESP32-S3-DevKitC-1 mit INMP441" width="400"> |

Halte die kleine Öffnung am Mikrofon frei. Dort kommt der Schall hinein.

## 3. Programm aufspielen mit ESPHome

ESPHome macht aus ein paar Zeilen Text ein fertiges Programm für dein Board. Die Zeilen bekommst du hier, du musst sie nur einfügen.

### 3.1 ESPHome installieren

Du hast den **ESPHome Device Builder** schon (ab 2026.12)? Dann weiter mit 3.2.

1. Öffne in Home Assistant *Einstellungen* und dort den Bereich für Apps (früher „Add-ons“).
2. Suche im Store nach **ESPHome Device Builder** und installiere ihn.
3. Starte ihn und öffne die Oberfläche.

Findest du keinen solchen Bereich, läuft bei dir eine Home-Assistant-Variante ohne Apps. Dann hilft die [Anleitung von ESPHome](https://esphome.io/guides/getting_started_hassio) weiter.

### 3.2 Passwörter hinterlegen

Passwörter kommen an einen eigenen Ort, die **Secrets**. So stehen sie nicht im Code.

1. Tippe oben rechts auf die drei Punkte und dann auf **Secrets**.

   <img src="bilder/schritt-esphome-menue.png" alt="Menü des ESPHome Device Builder mit dem Eintrag Secrets" width="300">

2. Lege mit **Secret hinzufügen** diese vier Einträge an. Links steht der Name, genau so geschrieben, rechts dein Wert.

   | Name | Dein Wert |
   | --- | --- |
   | `wifi_ssid` | Name deines WLANs |
   | `wifi_password` | Passwort deines WLANs |
   | `babyphone_api_key` | ein Schlüssel. Auf [dieser Seite von ESPHome](https://esphome.io/components/api/) wird bei jedem Öffnen ein neuer erzeugt, den du mit *Copy* übernimmst. |
   | `babyphone_einrichten_passwort` | denk dir eins aus, mindestens 8 Zeichen |

   `wifi_ssid` und `wifi_password` gibt es vielleicht schon. Dann lass sie, wie sie sind.

   <img src="bilder/schritt-esphome-secrets.png" alt="Seite Secrets mit den vier Einträgen" width="700">

3. Tippe unten rechts auf **Speichern** und geh mit dem Pfeil oben links zurück.

> [!TIP]
> Hebe den Schlüssel und das Einrichtungs-Passwort gut auf und gib sie nicht weiter. Wer das Einrichtungs-Passwort kennt und in der Nähe ist, kann WLAN und Programm ändern, sobald das Babyphone sein eigenes WLAN öffnet. Nimm deshalb für jedes Babyphone ein eigenes.

### 3.3 Babyphone anlegen und Code einfügen

1. Tippe unten rechts auf **Gerät erstellen**, dann auf **Erweiterte Konfigurationsoptionen** und **Leere Konfiguration**.

   <img src="bilder/schritt-esphome-leer.png" alt="Dialog Konfiguration erstellen, Leere Konfiguration ausgewählt" width="400">

2. Gib als Gerätenamen `Babyphone` ein und tippe auf **Einrichtung beenden**.
3. Öffne beim neuen Gerät **Bearbeiten**. Rechts siehst du ein Textfeld. **Lösche alles, was darin steht**, und füge dafür den Code für dein Board ein. Das Symbol mit den zwei Quadraten oben rechts im Kasten kopiert ihn.

   **ESP32-S3 Super Mini:**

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

   **ESP32-S3-DevKitC-1 N16R8:**

   ```yaml
   substitutions:
     name: babyphone
     friendly_name: Babyphone
     api_schluessel: !secret babyphone_api_key
     einrichten_passwort: !secret babyphone_einrichten_passwort

   packages:
     babyphone: github://FabianWeyerstall/HA-Babyphone/firmware/babyphone-devkit.yaml@main

   wifi:
     ssid: !secret wifi_ssid
     password: !secret wifi_password
   ```

   So sieht es danach aus. Die Leerzeichen am Zeilenanfang gehören dazu.

   <img src="bilder/schritt-esphome-code.png" alt="Der eingefügte Code im Editor des ESPHome Device Builder" width="700">

4. Tippe unten rechts auf **Speichern**.

Der Device Builder kann links einen Hinweis zu `name_add_mac_suffix` zeigen. Den kannst du schließen. Das Babyphone hängt ein paar Zeichen an seinen Namen, damit sich mehrere nicht in die Quere kommen.

### 3.4 Auf das Board spielen

1. Verbinde das Board per USB-Kabel mit dem Computer, an dem du gerade sitzt. Beim **DevKit** nimm die Buchse mit dem Aufdruck **USB**, nicht UART oder COM.
2. Tippe auf **Installieren** und dann auf **An diesen Computer angeschlossen**.

   <img src="bilder/schritt-esphome-installieren.png" alt="Dialog zum Installieren, An diesen Computer angeschlossen ausgewählt" width="400">

3. Warte, bis das Programm gebaut ist. Beim ersten Mal kann das je nach Rechner lange dauern.
4. Manchmal öffnet sich zum Aufspielen ein neuer Tab. Das ist richtig so. Wähle dein Board aus der Liste (oft „USB JTAG“) und bestätige.
5. Ist es fertig, zieh das Kabel ab und steck das Babyphone wieder ein. Es verbindet sich mit deinem WLAN.

**Das Board erscheint nicht in der Liste?** Halte die Taste **BOOT** gedrückt, tippe kurz auf **RST** und lass BOOT wieder los. Versuch es dann noch einmal. Hilft das nicht, probiere ein anderes USB-Kabel.

**Das Aufspielen aus dem Device Builder klappt nicht?** Wähle bei *Installieren* unter *Erweiterte Optionen* **Firmware-Binärdatei herunterladen** und dann **Factory Image**. Öffne [web.esphome.io](https://web.esphome.io), verbinde das Board und wähle die Datei aus.

Das Kabel zum Computer brauchst du nur dieses eine Mal. Spätere Fassungen spielst du mit *Installieren > Im Netzwerk* auf.

## 4. In Home Assistant einrichten

### 4.1 Babyphone hinzufügen

1. Öffne *Einstellungen > Geräte & Dienste*. Unter **Entdeckt** steht dein Babyphone mit dem Zusatz *ESPHome*.

   <img src="bilder/schritt-ha-gefunden.png" alt="Home Assistant hat das Babyphone entdeckt" width="700">

2. Tippe auf **Hinzufügen** und bestätige. Fragt Home Assistant nach einem Verschlüsselungsschlüssel, ist das der Wert von `babyphone_api_key` aus Schritt 3.2.

### 4.2 Integration laden

Die Integration bringt die Babyphone-Seite und die Alarme mit. Sie kommt über **HACS**, einen kostenlosen Store für Erweiterungen. Hast du HACS noch nicht, folge zuerst der [Anleitung von HACS](https://hacs.xyz/docs/use/).

1. Tippe auf den Knopf und lade **HA-Babyphone** herunter.

   [![In HACS öffnen](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=FabianWeyerstall&repository=HA-Babyphone&category=integration)

   Ohne den Knopf: Öffne HACS, tippe oben rechts auf die drei Punkte und auf *Benutzerdefinierte Repositories*. Trage `https://github.com/FabianWeyerstall/HA-Babyphone` ein und wähle den Typ *Integration*.
2. **Starte Home Assistant neu.** Vorher ist die Integration nicht zu finden.

### 4.3 Integration einrichten

1. Tippe auf den Knopf:

   [![Integration hinzufügen](https://my.home-assistant.io/badges/config_flow_start.svg)](https://my.home-assistant.io/redirect/config_flow_start/?domain=babyphone)

   Oder öffne *Einstellungen > Geräte & Dienste > Integration hinzufügen* und suche nach **Babyphone**.

   <img src="bilder/schritt-ha-suchen.png" alt="Suche nach der Integration Babyphone" width="700">

2. Wähle unter **Handys** alle aus, die Alarme bekommen sollen, und tippe auf **OK**.

   <img src="bilder/schritt-ha-einrichten.png" alt="Babyphone einrichten: Babyphone, Handys und Meldungen auswählen" width="600">

Fehlt ein Handy in der Liste, melde dich dort zuerst in der Home-Assistant-App an und erlaube Mitteilungen. Ändern kannst du die Auswahl später an derselben Stelle über das Zahnrad.

In der Seitenleiste steht jetzt **Babyphone**.

**Gibt es später eine neue Version**, zeigt Home Assistant sie unter *Einstellungen* an. Installiere sie und starte Home Assistant danach neu.

## 5. Testen

1. Öffne die Seite **Babyphone**. Dort muss **Verbunden** stehen.
2. Tippe auf **Live mithören** und sprich ins Mikrofon. Der Ton kommt etwa 2 Sekunden später. Läuft er eine Weile ohne Aussetzer, wird der Abstand kleiner.
3. Tippe auf **Probealarm**. Das Babyphone tut so, als würde dein Kind weinen, im Zimmer bleibt es still. Auf dem Handy muss eine Mitteilung erscheinen.
4. Stell das Babyphone an seinen Platz und tippe auf **An das Zimmer anpassen**. Sei dabei 10 Sekunden leise.
5. Zieh einmal den Stecker. Nach etwa 40 Sekunden muss eine Warnung kommen.

## So bedienst du es

**Am Computer**

<img src="bilder/ha-desktop.png" alt="Babyphone-Seite am Computer: Alles ruhig" width="800">

<img src="bilder/ha-desktop-einstellungen.png" alt="Verlauf und Einstellungen am Computer" width="800">

**Am Handy**

<img src="bilder/ha-handy-einstellungen.png" alt="Verlauf und Einstellungen am Handy" width="460">

| Was du siehst | Was es bedeutet |
| --- | --- |
| Dunkelblau, „Alles ruhig“ | Alles in Ordnung |
| Orange, „Geräusch erkannt“ | Es ist gerade lauter als deine Schwelle |
| Rot, „Keine Verbindung“ | Das Babyphone ist nicht erreichbar |
| Rot, „Mikrofon ohne Ton“ | Das Babyphone ist da, hört aber nichts |
| „Überwachung aus“ | Du bekommst keine Alarme |

Benutzt du Home Assistant im hellen Design, ist der ruhige Bildschirm hell statt dunkelblau.

- **Wann soll es sich melden?** *Jeder Laut* meldet ab 50 dB, *Quengeln und Weinen* ab 60 dB, *Nur lautes Weinen* ab 70 dB. Mit dem Regler geht es genauer. Die Werte sind ungefähr, das Babyphone ist kein Messgerät.
- **Überwachung:** Ausgeschaltet kommen keine Alarme und keine Warnungen, auch wenn das Babyphone ausgesteckt ist. Schließt du es wieder an, kommt nur eine kurze Info.
- **Rauschen ausblenden** schaltet den Ton beim Live-Mithören stumm, solange es still ist. Bei Geräuschen hörst du es für ein paar Sekunden mit.

**Karte fürs Dashboard:** Dashboard bearbeiten, *Karte hinzufügen*, **Babyphone** wählen. Ohne weitere Angabe zeigt die Karte dein erstes Babyphone.

Hast du mehrere, lege für jedes eine eigene Karte an. Wechsle beim Bearbeiten der Karte zum **Code-Editor** und trage den Namen ein, genau so, wie er auf der Seite *Babyphone* steht. Die Anführungszeichen gehören dazu:

```yaml
type: custom:babyphone-card
name: "Name des Babyphones"
```

<img src="bilder/ha-karte.png" alt="Zwei Babyphone-Karten mit Bild auf einem Dashboard" width="700">

### Bild einstellen

Mit einem Bild erkennst du jedes Babyphone auf einen Blick. Es steht oben auf der Seite, auf der Karte und auf der Elternstation.

<img src="bilder/ha-bild.png" alt="Links die Auswahl mit Beispielbildern, rechts der Ausschnitt mit Fuchs" width="460">

1. Öffne die Seite **Babyphone**, wähle oben das Babyphone aus und scrolle zu **Bild**.
2. Tippe auf **Bild auswählen** und nimm ein eigenes Foto. Oder öffne **Beispielbilder** und such dir eines aus. Es gibt Bilder zu Kinderzimmer, Tieren und Wald.
3. Schieb das Bild zurecht. Mit **Größe** holst du es näher heran.
4. Tippe auf **Speichern**.

Mit **Löschen** entfernst du das Bild wieder. Es bleibt in deinem Home Assistant und wird nicht ins Internet geladen.

Die Schrift auf dem Ausschnitt zeigt, wie das Bild später auf dem [runden Display](#displays-als-elternstation) aussieht. Auf der Seite und auf der Karte steht sie nicht darauf.

### Tasten am Babyphone

| Taste | Was sie macht |
| --- | --- |
| **OK** (auf der Platine und auf dem Deckel fürs DevKit: BOOT) | Einmal kurz: Testgeräusch, das einen Alarm auslöst. Beim [WLAN-Einrichten per Bluetooth](#wlan-später-ändern): bestätigen. |
| **RST** | Startet das Babyphone neu |

## Tablet als Elternstation

Ein Tablet mit offener Seite ersetzt das Elterngerät eines gekauften Babyphones. Solange es ruhig ist, bleibt es dunkel und still. Wird es laut, zeigt es groß Name und Bild und spielt den Ton ab. Weinen zwei Kinder, hörst du beide. Etwa 20 Sekunden nach dem letzten Geräusch ist es wieder still.

<img src="bilder/ha-tablet.png" alt="Elternstation auf dem Tablet: links ruhig mit Uhrzeit, rechts Geräusch im Kinderzimmer">

1. Öffne auf dem Tablet die Seite **Babyphone** und scrolle zu *Elternstation*. Gib dem Gerät einen Namen und tippe auf **Elternstation auf diesem Gerät starten**. Du hörst einen Testton.
2. Sorge dafür, dass der Bildschirm an bleibt. In der Home-Assistant-App auf dem iPad geht das in den Einstellungen unter *Kiosk-Modus*, unter Android in den Einstellungen der *Companion App*.
3. Häng das Tablet ans Ladekabel und lass die Seite offen.

Gut zu wissen:

- Der Ton kommt nur von Babyphones, deren Überwachung an ist.
- Von selbst spielt nur das Gerät, auf dem du die Elternstation gestartet hast.
- Fällt ein Babyphone oder Home Assistant aus, wird der Bildschirm rot und das Tablet piept, bis du es ausschaltest oder alles wieder läuft.
- Ist es beim Kind laut, aber auf dem Tablet kommt etwa 8 Sekunden lang kein Ton an, piept es ebenfalls. Es zeigt dann den Grund und bittet dich, nach deinem Kind zu sehen.
- Meldet sich das Tablet länger als 75 Sekunden nicht, zum Beispiel weil der Akku leer ist, bekommen die Handys eine Mitteilung.
- Die Mitteilungen auf den Handys kommen weiter. Das Tablet selbst musst du dafür nicht auswählen.
- Der Ton beginnt etwa 2 bis 3 Sekunden nach dem Geräusch. Was davor war, ist nicht zu hören.

## WLAN später ändern

Neues Passwort oder anderer Ort? Dann gibt es drei Wege. Das neue WLAN ersetzt dabei das alte.

### Per Bluetooth aus Home Assistant

Home Assistant braucht dafür Bluetooth oder einen [Bluetooth-Proxy](https://esphome.io/components/bluetooth_proxy) in der Nähe des Babyphones, der Verbindungen aufbauen kann. Empfänger, die nur zuhören, reichen nicht.

1. Steck das Babyphone ein und warte etwa 90 Sekunden. Kennt es noch gar kein WLAN, ist es nach wenigen Sekunden bereit.
2. Öffne *Einstellungen > Geräte & Dienste*. Unter **Entdeckt** erscheint ein Gerät mit dem Zusatz **Improv via BLE**. Tippe auf *Hinzufügen* und trage Name und Passwort des WLANs ein. Erscheint es nicht, wähle *Integration hinzufügen > Improv via BLE*.
3. Fordert Home Assistant dich dazu auf, drücke am Babyphone einmal kurz die Taste **OK** (auf der Platine: BOOT). Ohne diesen Druck nimmt es kein WLAN an. So kann niemand von draußen dein Babyphone umstellen.

Steht das WLAN, schaltet das Babyphone Bluetooth wieder aus. Alarme und Ton laufen immer über WLAN.

### Mit dem Handy

1. Steck das Babyphone ein und warte etwa 90 Sekunden.
2. Wähle am Handy das WLAN **Babyphone einrichten**. Das Passwort ist dein `babyphone_einrichten_passwort` aus Schritt 3.2.
3. Es öffnet sich eine Seite. Wähle dort dein WLAN aus und trage dessen Passwort ein. Öffnet sie sich nicht, rufe im Browser `http://192.168.4.1` auf.

### Am Computer

Verbinde das Babyphone per USB-Kabel und öffne [web.esphome.io](https://web.esphome.io).

## Gehäuse drucken

Du brauchst einen 3D-Drucker oder jemanden, der einen hat. Für jedes Board gibt es eine Datei mit Unterteil und Deckel, fertig angeordnet.

So sieht es fertig gedruckt aus, hier für den S3 Super Mini:

| Geschlossen | Offen, mit Board und Mikrofon |
| :---: | :---: |
| <img src="bilder/foto-s3-zu.jpg" alt="Foto: gedrucktes Gehäuse, Deckel mit Schalllöchern und den Tasten RST und OK, vorn die USB-Buchse" width="380"> | <img src="bilder/foto-s3-offen.jpg" alt="Foto: offenes Gehäuse, unten das Board mit USB-Buchse, oben das runde Mikrofon, verbunden mit sechs Kabeln" width="380"> |

Die Taste **OK** auf dem Deckel drückt auf **BOOT** am Board, **RST** startet das Babyphone neu.

**Die Druckdateien:** Das Gehäuse für das T-Display S3 und die Löthilfe findest du [weiter unten](#lilygo-t-display-s3).

| ESP32-S3 Super Mini | ESP32-S3-DevKitC-1 |
| :---: | :---: |
| <img src="bilder/gehaeuse-s3.png" alt="Gehäuse für den S3 Super Mini, geschlossen" width="400"> | <img src="bilder/gehaeuse-devkit.png" alt="Gehäuse für das DevKit, geschlossen" width="400"> |
| <img src="bilder/gehaeuse-s3-offen.png" alt="Unterteil und Deckel für den S3 Super Mini" width="400"> | <img src="bilder/gehaeuse-devkit-offen.png" alt="Unterteil und Deckel für das DevKit" width="400"> |
| [gehaeuse-s3-supermini.3mf](gehaeuse/gehaeuse-s3-supermini.3mf) | [gehaeuse-devkit.3mf](gehaeuse/gehaeuse-devkit.3mf) |
| 50 × 34 × 16 mm | 70 × 38 × 16,6 mm |

**S3 Super Mini mit Stiftleisten?** Dann ist das normale Unterteil zu flach. Drucke stattdessen das [hohe Unterteil](gehaeuse/unterteil-hoch-s3-supermini.stl) (22,5 mm) und dazu den Deckel aus der 3MF-Datei.

<img src="bilder/gehaeuse-s3-unterteile.png" alt="Links das normale, rechts das hohe Unterteil für den S3 Super Mini" width="500">

| Teil | Wände | Füllung | Schichthöhe |
| --- | --- | --- | --- |
| Unterteil | 3 | 20 % | 0,2 mm |
| Deckel | 4 | 40 % | 0,2 mm |

In den 3MF-Dateien sind diese Werte hinterlegt. Nicht jedes Druckprogramm übernimmt sie, sieh kurz nach. Der Deckel wird mit der Außenseite nach unten gedruckt.

Leg das Board mit der USB-Buchse zur Öffnung ins Unterteil und das Mikrofon unter die Schalllöcher. Achte darauf, dass kein Kabel unter den Tasten liegt. Der Deckel rastet ein. DevKits verschiedener Hersteller sind unterschiedlich groß, miss deins vor dem Drucken nach.

## Komplette Firmware für App, Displays und WireGuard

Für das Babyphone mit Home Assistant genügt der Code aus [Schritt 3](#3-programm-aufspielen-mit-esphome). Willst du auch die **iPhone-App**, eine **Elternstation mit Display** oder **WireGuard** benutzen, nimm stattdessen die komplette Firmware. Alarme und Live-Mithören in Home Assistant sind darin auch enthalten.

Du baust sie wie in Schritt 3 selbst mit ESPHome. Fertige Dateien zum Herunterladen gibt es absichtlich nicht, denn in jedem Gerät steckt dein eigener Schlüssel.

1. Lege in den **Secrets** den Eintrag `babyphone_api_key` an, falls er noch fehlt ([Schritt 3.2](#32-passwörter-hinterlegen)). Mehr brauchst du hier nicht.
2. Lege ein Gerät an wie in [Schritt 3.3](#33-babyphone-anlegen-und-code-einfügen) und füge diesen Code ein:

   ```yaml
   substitutions:
     name: babyphone
     friendly_name: Babyphone
     api_schluessel: !secret babyphone_api_key

   packages:
     babyphone: github://FabianWeyerstall/HA-Babyphone/firmware-komplett/babyphone-s3.yaml@main
   ```

3. Tausche in der letzten Zeile `babyphone-s3.yaml` gegen die Datei für dein Gerät:

   | Gerät | ohne WireGuard | mit WireGuard |
   | --- | --- | --- |
   | ESP32-S3 Super Mini | `babyphone-s3.yaml` | `babyphone-s3-wireguard.yaml` |
   | ESP32-S3-DevKitC-1 N16R8 | `babyphone-devkit.yaml` | `babyphone-devkit-wireguard.yaml` |
   | LilyGO T-Display S3 | `babyphone-tdisplay.yaml` | `babyphone-tdisplay-wireguard.yaml` |
   | Rundes AMOLED-Display | `babyphone-amoled.yaml` | `babyphone-amoled-wireguard.yaml` |

   Gib jedem Gerät bei `name` und `friendly_name` einen eigenen Namen. Fertige Beispiele für alle liegen im Ordner [beispiele](firmware-komplett/beispiele).
4. Spiel sie per USB-Kabel auf wie in [Schritt 3.4](#34-auf-das-board-spielen).
5. **Trag dein WLAN ein.** Es steht hier nicht im Code. Lass das Gerät am Computer, öffne [web.esphome.io](https://web.esphome.io), verbinde es und trage dort dein WLAN ein. Mit der [iPhone-App](#iphone-app) geht es auch, bei S3 Super Mini und DevKit außerdem [per Bluetooth aus Home Assistant](#per-bluetooth-aus-home-assistant). Ein eigenes WLAN „Babyphone einrichten“ öffnet diese Firmware nicht.
6. Danach geht es weiter mit [Schritt 4](#4-in-home-assistant-einrichten).

> [!NOTE]
> Auf dem DevKit und auf dem AMOLED-Display ist genau diese Fassung noch nicht am echten Gerät erprobt. Beide lassen sich fehlerfrei bauen.

## Displays als Elternstation

Ein kleines Gerät mit Display liegt bei dir und zeigt, ob alles ruhig ist. Es verbindet sich direkt mit dem Babyphone, über WLAN oder Bluetooth, auch ohne Handy und ohne Home Assistant. Auf Display und Babyphone muss dafür die [komplette Firmware](#komplette-firmware-für-app-displays-und-wireguard) laufen.

### Rundes AMOLED-Display

Waveshare ESP32-S3-Touch-AMOLED-1.75C, mit Touch und Lautsprecher, zum Live-Mithören. Mikrofone und Lautsprecher sind eingebaut, du musst nichts anschließen. Es gibt eine Version mit Akku. Das Bild deines Babyphones wird hier zum Hintergrund. Diese Fassung ist auf dem AMOLED-Display noch nicht am echten Gerät erprobt.

<img src="bilder/display-rund.png" alt="Rundes Display: Alles ruhig, Alles ruhig mit Fuchs als Hintergrund, Geräusch 78 dB, Du hörst mit">

### LilyGO T-Display S3

<img src="bilder/foto-t3-vorn.jpg" alt="Foto: T-Display S3 im blauen Gehäuse, auf dem Display 46 dB und Alles ruhig" width="600">

Mit zwei Tasten, ohne Lautsprecher. Es zeigt Geräusche an, live mithören kannst du damit nicht. Mit einem kleinen Summer piept es auch. Mit Akku schaltest du es aus, indem du die obere Taste 3 Sekunden hältst. Zum Einschalten hältst du sie 2 Sekunden.

<img src="bilder/display-t3.png" alt="T-Display S3: Auswahl Babyphone oder Elternstation, Alles ruhig, Startseite nach einem Geräusch um 21:46 Uhr">

Auf der Startseite steht oben der Empfang des Displays. Darunter steht der Empfang des Babyphones und daneben, wann das letzte Geräusch war. Gab es noch keins, steht dort „Baby“. So siehst du gleich, ob das Babyphone an seinem Platz genug WLAN hat.

<img src="bilder/display-t3-mehr.png" alt="T-Display S3: Geräusch 78 dB, Empfindlichkeit von 50 bis 100 dB, als Babyphone mit verbundenem Gerät">

**So schließt du alles an:** Das Board darf dabei weder am USB-Kabel noch am Akku hängen.

<img src="bilder/verkabelung-t3.png" alt="Schaltplan: T-Display S3 mit Mikrofon INMP441, Summer und Akku" width="700">

| Teil | Anschluss | T-Display S3 |
| --- | --- | --- |
| Mikrofon INMP441 | VDD | **3V**, niemals 5V |
| | GND und L/R | GND (auch „G“) |
| | WS | 11 |
| | SCK | 12 |
| | SD | 13 |
| Aktiver Summer, 3,3 V | Plus | 2 |
| | Minus | GND (auch „G“) |
| Akku, 3,7 V (LiPo) | Stecker | Akku-Buchse der Platine |

- **Achtung, andere Nummern:** Am T-Display S3 sitzt das Mikrofon an 11, 12 und 13, nicht an 4, 5 und 6.
- Das **Mikrofon** brauchst du nur, wenn das Gerät auch als Babyphone beim Kind stehen soll.
- Der **Summer** ist freiwillig. Nimm einen *aktiven*, der bei 3,3 V höchstens 30 mA braucht. Dann genügen die zwei Kabel.
- Der **Akku** ist ebenfalls freiwillig. Prüf vor dem Anstecken, ob Plus und Minus zur Buchse passen. Am Stecker sind sie nicht einheitlich belegt.

**Leichter löten mit der Löthilfe:** Sie hält Platine, Mikrofon und Summer beim Löten fest, und zwar so, wie sie später im Gehäuse sitzen. So werden die Kabel gleich richtig lang und du hast beide Hände frei.

<img src="bilder/loethilfe-t3.png" alt="Löthilfe: Platte mit Halterungen für Platine, Mikrofon und Summer" width="500">

1. Drucke [loethilfe-t3.3mf](gehaeuse/loethilfe-t3.3mf), am besten aus **PETG**. Es verträgt mehr Wärme als PLA.
2. Leg das T-Display S3 mit dem Display nach unten in die Mitte, sodass es durch das Fenster schaut.
3. Setz Mikrofon und Summer in die Halterungen am Rand.
4. Löte die Kabel nach dem Schaltplan an. Komm mit der Lötspitze nicht an den Kunststoff.
5. Prüf alle Verbindungen, bevor du die Teile herausnimmst.

**Gehäuse:** Darin haben Mikrofon, Summer und Akku Platz. So sieht es von hinten aus, ohne Deckel:

| Mit Mikrofon und Summer | Mit Akku |
| :---: | :---: |
| <img src="bilder/foto-t3-offen.jpg" alt="Foto: Gehäuse des T-Display S3 von hinten, oben links das Mikrofon, oben rechts der Summer, darunter die Platine" width="380"> | <img src="bilder/foto-t3-akku.jpg" alt="Foto: dasselbe Gehäuse mit eingelegtem Akku, 3000 mAh und 3,7 V" width="380"> |

Alle Teile liegen in einer Datei: **[gehaeuse-t3.3mf](gehaeuse/gehaeuse-t3.3mf)**. Zusammengebaut ist das Gehäuse etwa 83 × 39 × 25 mm groß.

<img src="bilder/gehaeuse-t3.png" alt="Druckteile: Unterteil und Deckel, darunter Zwischenplatte und Mikrofonkeil" width="560">

| Teil | Wofür | Wände | Füllung |
| --- | --- | --- | --- |
| Unterteil | nimmt alles auf | 3 | 20 % |
| Deckel | schließt die Rückseite | 4 | 40 % |
| Zwischenplatte | trennt Platine und Akku | 3 | 100 % |
| Mikrofonkeil | hält das Mikrofon fest | 4 | 100 % |
| Löthilfe (eigene Datei) | nur zum Löten | 4 | 40 % |

Die Schichthöhe ist überall 0,2 mm. Die Werte sind in den Dateien hinterlegt.

> [!WARNING]
> Der Akku liegt direkt über der Platine. Isoliere alle Lötstellen, auch die Beinchen des Summers, zum Beispiel mit Schrumpfschlauch. Leg die Zwischenplatte zwischen Platine und Akku, und klemm ihn nicht ein. Falsch herum angesteckt kann er die Platine zerstören.

### Für beide Displays

Beide lassen sich auch selbst als Babyphone beim Kind benutzen, nicht nur als Elternstation. Home Assistant zeigt ab Version 0.11.1 der Integration an, was ein Display gerade ist. Wird aus einem überwachenden Display eine Elternstation, bekommst du die Mitteilung **Überwacht nicht mehr**.

**Das zeigen die kleinen Symbole:**

| Symbol | Bedeutung |
| :---: | --- |
| <img src="bilder/symbole/wlan-gruen.svg" alt="WLAN, alle drei Teile grün" height="32"> | WLAN verbunden, guter Empfang |
| <img src="bilder/symbole/wlan-mittel.svg" alt="WLAN, zwei Teile grün" height="32"> | WLAN verbunden, mittlerer Empfang |
| <img src="bilder/symbole/wlan-schwach.svg" alt="WLAN, nur der Punkt grün" height="32"> | WLAN verbunden, schwacher Empfang. Stell das Gerät näher an den Router. |
| <img src="bilder/symbole/wlan-weg.svg" alt="WLAN rot durchgestrichen" height="32"> | Kein WLAN |
| <img src="bilder/symbole/bluetooth-gruen.svg" alt="Bluetooth grün" height="32"> | Ein Gerät ist über Bluetooth verbunden |
| <img src="bilder/symbole/bluetooth-grau.svg" alt="Bluetooth grau" height="32"> | Bluetooth ist an, aber nichts ist verbunden |
| <img src="bilder/symbole/handy-gruen.svg" alt="Handy grün" height="32"> | Nur als Babyphone: Eine App oder Elternstation ist verbunden. Eine Zahl daneben sagt, wie viele. |
| <img src="bilder/symbole/handy-grau.svg" alt="Handy grau" height="32"> | Nur als Babyphone: Niemand ist verbunden |
| <img src="bilder/symbole/tunnel-gruen.svg" alt="Schild grün mit Haken" height="32"> | WireGuard: Der Tunnel nach Hause steht |
| <img src="bilder/symbole/tunnel-grau.svg" alt="Schild grau" height="32"> | WireGuard ist an, aber nicht verbunden. Zu Hause ist das normal. |
| <img src="bilder/symbole/akku.svg" alt="Akku" height="32"> | Akkustand |
| <img src="bilder/symbole/akku-laedt.svg" alt="Akku grün mit Blitz" height="32"> | Hängt am Ladegerät |
| <img src="bilder/symbole/akku-fehlt.svg" alt="Akku rot durchgestrichen" height="32"> | Der Akku fehlt oder ist defekt |

Fehlt ein Symbol ganz, ist die Funktion ausgeschaltet oder nicht vorhanden.

**Akkustand in Home Assistant:** Er steht auf der Seite Babyphone. Bei 20 % und bei 10 % bekommen die ausgewählten Handys je eine Mitteilung, solange die Überwachung an ist und Ausfälle gemeldet werden.

**So koppelst du Display und Babyphone:**

1. Babyphone einstecken. Am Display *Elternstation* wählen, es sucht dann von selbst.
2. Hat es das Babyphone gefunden, am Display bestätigen.
3. Am Babyphone innerhalb von 10 Minuten nach dem Einstecken einmal kurz **OK** drücken. Damit kann sich niemand heimlich verbinden.

## Von unterwegs mit WireGuard

Steht das Babyphone bei den Großeltern oder im Urlaub, ist es in einem fremden WLAN. WireGuard baut von dort einen verschlüsselten Tunnel zu dir nach Hause. Alarme und Live-Mithören laufen dann über dein Home Assistant, als stünde es im Kinderzimmer.

**Das brauchst du:** einen WireGuard-Server zu Hause, zum Beispiel in deinem Router (UniFi kann das), Home Assistant ab Version 2026.10 und die [komplette Firmware](#komplette-firmware-für-app-displays-und-wireguard) in der Fassung **mit WireGuard**. Erst damit siehst du den Bereich „Von unterwegs“.

<img src="bilder/ha-wireguard.png" alt="Bereich Von unterwegs: Schalter WireGuard, Tunnel verbunden, Schalter Tunnel in diesem WLAN, Zugang eintragen" width="240">

1. Lege in deinem WireGuard-Server einen neuen Client an, nur für dieses Babyphone, und lade die Konfigurationsdatei herunter.
2. Öffne die Seite **Babyphone**, scrolle zu **Von unterwegs** und öffne **Zugang eintragen**.
3. Wähle die Datei aus oder füge ihren Text ein. Tippe auf **Speichern und einschalten**. Das Babyphone startet kurz neu.
4. Trag unterwegs das WLAN ein, das es dort gibt, mit der iPhone-App oder [am Computer](#am-computer). Nach kurzer Zeit steht bei *Tunnel* **Verbunden**.

Gut zu wissen:

- **Zu Hause brauchst du den Tunnel nicht.** Schalte dort **Tunnel in diesem WLAN** aus. Dann bleibt WireGuard in diesem WLAN aus und geht in jedem anderen von selbst an. Das geht für bis zu 6 WLANs. Mach das nur, wo Home Assistant auch ohne Tunnel erreichbar ist.
- Ohne diese Einstellung steht zu Hause oft „Nicht verbunden“. Das ist normal, viele Router lassen den Tunnel von innen nicht zu.
- **Lass WireGuard unterwegs an.** Schaltest du es aus, verliert Home Assistant das Babyphone. Wieder einschalten kannst du es dann mit der Taste **OK** am Babyphone, 5 Sekunden gedrückt.
- Die Konfigurationsdatei ist ein Schlüssel zu deinem Netz. Gib sie nicht weiter. Home Assistant speichert sie nicht, sie liegt nur im Babyphone.
- Geht das Babyphone verloren, lösche den Client in deinem WireGuard-Server.

An den Displays schaltest du WireGuard in den Einstellungen ein und aus. Den Zugang trägst du auch für sie in Home Assistant oder in der iPhone-App ein.

<img src="bilder/display-wireguard.png" alt="WireGuard-Schalter am runden Display und am T-Display S3" width="500">

## iPhone-App

Die App macht dein iPhone zum Empfänger, ganz ohne Home Assistant. Sie verbindet sich direkt und verschlüsselt mit dem Babyphone, über dein WLAN oder in der Nähe über Bluetooth. Auf dem Babyphone muss dafür die [komplette Firmware](#komplette-firmware-für-app-displays-und-wireguard) laufen.

| Alles ruhig | Live mithören | Geräusch | Einstellungen |
| :---: | :---: | :---: | :---: |
| <img src="bilder-ios/hauptseite.png" alt="iPhone-App: Alles ruhig, Akkustand, Knopf Live mithören" width="200"> | <img src="bilder-ios/live-mithoeren.png" alt="iPhone-App: Du hörst mit" width="200"> | <img src="bilder-ios/geraeusch.png" alt="iPhone-App: Geräusch, orange Seite" width="200"> | <img src="bilder-ios/einstellungen.png" alt="iPhone-App: Einstellungen mit der Liste der Babyphones" width="200"> |

**Das kann sie:**

- live mithören und dich bei einem Geräusch benachrichtigen
- mehrere Babyphones überwachen und den Akkustand zeigen
- das Babyphone über Bluetooth einrichten, WLANs eintragen und ein Bild einstellen
- WireGuard mit einem QR-Code einrichten
- dich warnen, wenn dein iPhone auf lautlos steht oder zu leise ist, solange die App offen ist

**So kommt sie aufs iPhone:** Im App Store gibt es sie nicht. Du baust sie auf einem Mac mit Xcode und deiner Apple-ID, ein bezahltes Entwicklerkonto ist nicht nötig.

1. Lade dieses Projekt herunter und öffne `ios/Babyphone.xcodeproj` in Xcode.
2. Wähle bei *Signing & Capabilities* dein Team, einmal für **Babyphone** und einmal für **BabyphoneWidget**.
3. Schließ das iPhone an und klick auf **▶**.

**So koppelst du:** Babyphone einstecken, App öffnen, auf **Es steckt** und dann auf **Verbinden** tippen. Drück am Babyphone einmal kurz **OK** und wähle dein WLAN.

| Gefunden | OK drücken | WLAN wählen |
| :---: | :---: | :---: |
| <img src="bilder-ios/koppeln-gefunden.png" alt="iPhone-App: Babyphone gefunden, mit Kennung" width="200"> | <img src="bilder-ios/koppeln-ok.png" alt="iPhone-App: Drück am Babyphone auf OK" width="200"> | <img src="bilder-ios/koppeln-wlan.png" alt="iPhone-App: Liste der gefundenen WLANs" width="200"> |

**Das musst du wissen:**

- Mit einer kostenlosen Apple-ID läuft die App **nach 7 Tagen ab** und startet dann nicht mehr. Du erneuerst sie mit Xcode oder automatisch mit dem Babyphone-Erneuerer für den Mac.
- Bei gesperrtem iPhone geht nur Bluetooth, also nur in der Nähe. Für die Nacht lässt du die App deshalb offen, am Ladekabel und abgedunkelt.

Jeder Schritt mit Bildern, dazu der Erneuerer und Hilfe bei Problemen: **[Ausführliche Anleitung für die iPhone-App](README-ios.md)**

## Wenn etwas nicht klappt

| Problem | Das hilft |
| --- | --- |
| ESPHome meldet beim Speichern oder Installieren einen Fehler | Prüfe, ob alle vier Secrets genau so heißen wie in Schritt 3.2 und die Leerzeichen am Zeilenanfang stimmen. |
| Home Assistant entdeckt das Babyphone nicht | Warte zwei Minuten. Erscheint am Handy ein WLAN namens „Babyphone einrichten“, stimmen WLAN-Name oder Passwort nicht. [So änderst du sie](#wlan-später-ändern). |
| „Mikrofon ohne Ton“ | Prüfe die Kabel, vor allem VDD an 3V3 und SD an 6. |
| Die Integration *Babyphone* ist nicht zu finden | Starte Home Assistant nach dem Laden über HACS neu. |
| Es kommt keine Mitteilung | Ist *Überwachung* an? Ist das Handy ausgewählt und erlaubt es Mitteilungen? Stummschalter und Fokus am iPhone gelten auch für diese Alarme. |
| Ein Handy fehlt oder bekommt nichts | Zwei Handys dürfen in der Home-Assistant-App nicht gleich heißen. |
| Der Ton stockt | Das WLAN am Platz ist zu schwach. Stell das Babyphone näher an den Router oder nimm das DevKit. |

Kommst du nicht weiter, [schreib ein Issue](https://github.com/FabianWeyerstall/HA-Babyphone/issues). Lösche vorher Passwörter und Schlüssel aus dem, was du kopierst.

## Gut zu wissen

- **Fällt Home Assistant oder das Internet zu Hause aus, kommt keine Mitteilung.** Verlass dich deshalb nicht allein darauf.
- Ist das Babyphone nicht erreichbar, steht es nach etwa 25 Sekunden als „Keine Verbindung“ auf der Seite. Die Mitteilung kommt nach etwa 40 Sekunden. Ohne Mikrofon oder bei völliger Stille kann es bis zu einer Minute länger dauern.
- War es nur kurz laut, während die Verbindung fehlte, erfährst du davon nichts. Hält das Geräusch an, kommt die Mitteilung, sobald die Verbindung wieder steht.
- Störungen werden sofort gemeldet, nach einer und nach sechs Minuten, dann alle 15 Minuten.
- Bricht die Verbindung immer wieder ab, kommt dafür nur eine Mitteilung „Verbindung instabil“. Bleibt das Babyphone länger als fünf Minuten am Stück weg, meldet es sich erneut.
- Kommt eine Mitteilung nicht durch, versucht Babyphone es weiter und zeigt unter „Reparaturen“ einen Hinweis.
- Hat das Babyphone Strom, aber kein WLAN, zeigt die Seite auch das an. Dafür braucht Home Assistant Bluetooth in der Nähe.
- Das Babyphone öffnet den Ton nur, während jemand zuhört, und schließt ihn spätestens 90 Sekunden danach. Vom Babyphone bis zu Home Assistant ist er nicht verschlüsselt, der Schlüssel dafür schon.
- Live mithören geht nur bei geöffneter Seite, unterwegs nur mit Zugriff auf dein Home Assistant, zum Beispiel über VPN. Steht das Babyphone selbst woanders, hilft [WireGuard](#von-unterwegs-mit-wireguard).

## Stand der Tests

| Was | Stand |
| --- | --- |
| ESP32-S3 Super Mini mit Mikrofon INMP441 | erprobt |
| T-Display S3 mit Mikrofon, Summer und Akku | erprobt |
| Home Assistant mit Alarmen, Live-Mithören, Bild und Akkustand | erprobt |
| iPhone-App | erprobt |
| WireGuard | erprobt |
| Gehäuse für S3 Super Mini und T-Display S3 | gedruckt und zusammengebaut |
| Rundes AMOLED-Display | die aktuelle Fassung lässt sich bauen, lief aber noch auf keinem Gerät |
| ESP32-S3-DevKitC-1 N16R8 | Firmware lässt sich bauen, lief aber noch auf keinem Gerät. Das Gehäuse ist noch nicht gedruckt. |

„Erprobt“ heißt: Es läuft bei mir zu Hause auf echten Geräten. Ein Test für jede Wohnung, jedes WLAN und jede Nacht ist das nicht.

Die Bilder von Home Assistant und ESPHome stammen aus einer Testumgebung mit erfundenen Namen und Werten. Die Bilder der Displays und der Druckdateien sind am Computer erzeugt, die Fotos zeigen echte Geräte.

## Dank und Lizenz

Alles steht unter der [MIT-Lizenz](LICENSE). Die Integration ist eigenständig entstanden. Die Firmware baut auf [esp32-babyfoon](https://github.com/aukeboskma/esp32-babyfoon) von aukeboskma auf, ebenfalls MIT ([Lizenztext](firmware/LICENSE.esp32-babyfoon.md)). Danke dafür! Die Schrift ist [Gabarito](https://github.com/naipefoundry/gabarito) unter der SIL Open Font License ([Lizenztext](custom_components/babyphone/www/fonts/OFL.txt)).
