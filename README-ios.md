# Babyphone-App fürs iPhone

[Zurück zur Hauptseite](README.md)

Mit dieser App wird dein iPhone zum Empfänger für das selbst gebaute Babyphone. Du siehst, ob es im Kinderzimmer ruhig ist, hörst mit und bekommst eine Mitteilung bei einem Geräusch. Home Assistant brauchst du dafür nicht, und es läuft nichts über das Internet.

| Hauptseite | Mehrere Babyphones | Koppeln |
| --- | --- | --- |
| <img src="bilder-ios/hauptseite.png" alt="Hauptseite mit Bild: Alles ruhig, Akku 76 Prozent, Knopf Live mithören" width="240"> | <img src="bilder-ios/auswahl.png" alt="Liste Deine Babyphones mit Bild, Zustand und dem Knopf Babyphone hinzufügen" width="240"> | <img src="bilder-ios/koppeln-ok.png" alt="Hinweis: Drück am Babyphone auf OK" width="240"> |

> **Wichtig:** Das ist ein Bastelprojekt und kein geprüftes Babyphone. Probiere alles gründlich aus, bevor du dich darauf verlässt, und lass am Anfang ein gekauftes Babyphone mitlaufen.

**Inhalt:** [Was du brauchst](#was-du-brauchst) · [App installieren](#app-installieren) · [Babyphone koppeln](#babyphone-koppeln) · [So benutzt du die App](#so-benutzt-du-die-app) · [Bild](#bild-einstellen) · [Weiteres WLAN](#weiteres-wlan-eintragen) · [WireGuard](#von-unterwegs-mit-wireguard) · [Alle 7 Tage erneuern](#alle-7-tage-erneuern) · [Wenn etwas nicht klappt](#wenn-etwas-nicht-klappt)

## Was du brauchst

- ein iPhone mit iOS 17 oder neuer
- einen Mac mit Xcode 16 oder neuer (kostenlos im App Store)
- deine Apple-ID, ein bezahltes Entwicklerkonto ist nicht nötig
- ein USB-Kabel für das iPhone
- ein Babyphone mit der **Firmware für die App**

> **Noch nicht nutzbar:** Die App braucht eine Firmware mit App-Anbindung (ab Version 4.6.0, für Bild, Akku, WLAN-Suche und WireGuard ab 4.7.0). Die ist in diesem Projekt **noch nicht veröffentlicht**. Die Firmware aus der [Hauptanleitung](README.md) ist nur für Home Assistant und lässt sich mit der App nicht koppeln. Du kannst die App schon bauen, aber noch nicht damit überwachen.

Die App gibt es nicht im App Store. Du baust sie mit Xcode selbst, das dauert beim ersten Mal etwa eine halbe Stunde.

## App installieren

### 1. Projekt herunterladen

Klick auf der [Hauptseite](README.md) auf den grünen Knopf **Code** und dann auf **Download ZIP**. Öffne die Datei auf dem Mac mit einem Doppelklick.

### 2. Apple-ID in Xcode eintragen

1. Öffne Xcode. Beim ersten Start lädt es noch Teile nach, nimm dabei **iOS** mit.
2. Öffne oben im Menü **Xcode > Settings > Accounts**.
3. Klick auf **+**, wähle **Apple Account** und melde dich an.

### 3. Projekt öffnen und dein Team wählen

1. Öffne im heruntergeladenen Ordner `ios` die Datei `Babyphone.xcodeproj`.
2. Klick links ganz oben auf das blaue Symbol **Babyphone**.
3. Wähle in der Mitte unter **Targets** den Eintrag **Babyphone** und oben **Signing & Capabilities**.
4. Wähle bei **Team** deinen Namen mit dem Zusatz *(Personal Team)*.
5. Mach dasselbe beim Eintrag **BabyphoneWidget**. Das ist die Anzeige auf dem Sperrbildschirm.

Eine eigene Bundle-ID musst du nicht eintragen, sie entsteht aus deinem Team.

### 4. Aufs iPhone bringen

1. Schließ das iPhone per Kabel an und entsperre es. Tippe auf **Vertrauen**, wenn es fragt.
2. Wähle in Xcode oben in der Mitte dein iPhone aus und klick auf **▶**.
3. Beim ersten Mal verlangt das iPhone den Entwicklermodus: **Einstellungen > Datenschutz & Sicherheit > Entwicklermodus** einschalten, das iPhone startet neu. Danach noch einmal auf **▶** klicken.
4. Sagt das iPhone „Nicht vertrauenswürdiger Entwickler“: **Einstellungen > Allgemein > VPN & Geräteverwaltung** öffnen, deine Apple-ID antippen und **Vertrauen** wählen.

Die App heißt auf dem iPhone **Babyphone**.

## Babyphone koppeln

Beim Koppeln lernen sich iPhone und Babyphone über Bluetooth kennen. Danach ist die Verbindung verschlüsselt, und fremde iPhones können nicht mithören. Jedes iPhone koppelst du einmal.

1. **Einstecken:** Steck das Babyphone ein und leg das iPhone daneben. Zum Koppeln hast du danach 10 Minuten Zeit.
2. **App öffnen** und auf **Es steckt** tippen. Erlaube Bluetooth, das lokale Netzwerk und Mitteilungen, wenn das iPhone danach fragt. Ohne diese Erlaubnis funktioniert es nicht.
3. **Verbinden:** Die App zeigt „Babyphone gefunden“ und dazu die Kennung. So weißt du bei mehreren, welches es ist. Tippe auf **Verbinden**.
4. **Taste drücken:** Steht dort „Drück am Babyphone auf OK“, drück einmal kurz auf die Taste **OK** am Gehäuse. Ohne Gehäuse ist das die Taste **BOOT** auf der Platine. Danach geht es von selbst weiter.
5. **WLAN wählen:** Nimm das WLAN, in dem auch dein iPhone ist, und gib das Passwort ein. Du kannst es auch aus der App **Passwörter** kopieren und mit **Einsetzen** einfügen. Das Babyphone kann nur WLAN mit 2,4 GHz.
6. **Namen geben**, zum Beispiel „Kinderzimmer“.
7. **Probealarm:** Klatsch ein paar Mal. Die App zeigt dir, ob alles ankommt.

| Gefunden | OK drücken | WLAN wählen | Passwort |
| --- | --- | --- | --- |
| <img src="bilder-ios/koppeln-gefunden.png" alt="Babyphone gefunden mit Kennung, Schaltfläche Verbinden" width="200"> | <img src="bilder-ios/koppeln-ok.png" alt="Drück am Babyphone auf OK" width="200"> | <img src="bilder-ios/koppeln-wlan.png" alt="Liste der gefundenen WLANs" width="200"> | <img src="bilder-ios/koppeln-passwort.png" alt="Passwort eintippen oder aus der App Passwörter einsetzen" width="200"> |

**Zweites iPhone:** Installiere die App auch dort und wiederhole die Schritte. Steckt das Babyphone schon länger, zieh es kurz ab und steck es wieder ein.

**Zweites Babyphone:** Tippe auf der Hauptseite oben auf den Namen und dann auf **Babyphone hinzufügen**.

## So benutzt du die App

| Live mithören | Geräusch | Elternstation | iPhone auf lautlos |
| --- | --- | --- | --- |
| <img src="bilder-ios/live-mithoeren.png" alt="Du hörst mit, Lautstärke und Knopf Live mithören beenden" width="200"> | <img src="bilder-ios/geraeusch.png" alt="Geräusch, orange Seite, 79 dB" width="200"> | <img src="bilder-ios/elternstation.png" alt="Hinweis: Wohnzimmer ist gerade Elternstation und überwacht nicht" width="200"> | <img src="bilder-ios/hinweis-lautlos.png" alt="Hinweis: Dein iPhone steht auf lautlos, darunter Probealarm" width="200"> |

- **Alles ruhig** heißt: Verbunden, und es ist leise. Bei einem Geräusch wird die Seite orange.
- **Live mithören** spielt den Ton aus dem Zimmer ab. Die Überwachung läuft auch ohne.
- **Mehrere Babyphones:** Tippe oben auf den Namen. Dort siehst du bei jedem, ob es verbunden ist, und schaltest die Überwachung ein oder aus. Live mithören geht immer nur bei einem.
- **Akku:** Hat das Babyphone oder eine verbundene Elternstation einen Akku, siehst du den Stand auf der Hauptseite. Bei 20 % und bei 10 % kommt eine Mitteilung.
- **Elternstation:** Ist eines deiner Geräte mit Display gerade Elternstation, steht das groß auf der Seite. Sein Mikrofon ist dann aus, es überwacht also nicht. Soll es wieder überwachen, stell es am Gerät auf **Babyphone** um.
- **Zu leise?** Steht dein iPhone auf lautlos oder ist es sehr leise, weist dich die App darauf hin. Das geht nur, solange sie offen ist und überwacht. Mit dem **Probealarm** hörst du, ob es laut genug ist.
- **Einstellungen:** Oben steht die Liste deiner Babyphones. Tippe auf eines, um nur dieses einzustellen. Darunter steht, was für alle gilt: die Lautstärke und der Hinweis beim Einstecken.

  <img src="bilder-ios/einstellungen.png" alt="Einstellungen: Liste der Babyphones, Babyphone hinzufügen, Lautstärke, Hinweis beim Einstecken" width="240">

- **Wann soll es sich melden?** stellst du beim jeweiligen Babyphone ein, vom leisen Laut bis zum lauten Weinen. Mit dem Regler geht es bis 100 dB. Ab 90 dB warnt die App, denn dann meldet es sich fast nie.
- **Überwachung beenden:** mit dem Ein/Aus-Zeichen unten rechts. Danach kommen keine Mitteilungen mehr.

### Bild einstellen

1. Öffne die **Einstellungen**, tippe auf dein Babyphone und dann auf **Bild**.
2. Wähle ein eigenes Foto oder eines der zehn Beispielbilder.
3. Schieb es zurecht und tippe auf **Speichern**.

<img src="bilder-ios/bild-zuschneiden.png" alt="Ausschnitt wählen, Fuchs als Beispielbild" width="240">

Das Bild steht dann neben dem Namen, in Home Assistant und als Hintergrund auf dem runden Display. Gespeichert wird es nur im Babyphone, auf den gekoppelten iPhones und in deinem Home Assistant. Zum Ändern muss das iPhone über WLAN verbunden sein.

### Weiteres WLAN eintragen

Das Babyphone merkt sich bis zu 6 WLANs und nimmt von selbst das richtige. Öffne die **Einstellungen**, tippe auf dein Babyphone und dann auf **Gespeicherte WLANs**. Dort gibt es zwei Wege:

- **WLANs scannen** zeigt, was das Babyphone an seinem Platz empfängt. Such deines aus und gib das Passwort ein.
- **Namen selbst eingeben** ist für einen anderen Ort, zum Beispiel vor der Fahrt zu den Großeltern. Achte auf die genaue Schreibweise.

<img src="bilder-ios/wlans.png" alt="Seite WLANs mit WLANs scannen und Namen selbst eingeben" width="240">

Ist das Babyphone schon dort und findet kein WLAN, nimm dort **WLAN neu einrichten**. Das geht über Bluetooth.

### Von unterwegs mit WireGuard

Mit WireGuard erreicht das Babyphone dein Home Assistant auch aus einem fremden WLAN. Was das ist und was du dafür brauchst, steht in der [Hauptanleitung](README.md#von-unterwegs-mit-wireguard-vorschau).

1. Lege in deinem WireGuard-Server einen neuen Client nur für das Babyphone an.
2. Öffne in der App die **Einstellungen**, tippe auf dein Babyphone, dann auf **Von unterwegs (WireGuard)** und auf **QR-Code scannen**. Du kannst den Code auch aus deinen Fotos nehmen oder den Text einfügen.
3. Warte 10 bis 30 Sekunden. Die App zeigt dir bei jedem Schritt, was gerade passiert.

<img src="bilder-ios/von-unterwegs.png" alt="Von unterwegs: Schritte mit Fortschritt, Schalter WireGuard, Tunnel" width="240">

Danach schaltest du WireGuard auf derselben Seite ein und aus.

**Heimnetze:** Dort wählst du auch bis zu 6 WLANs, in denen WireGuard aus bleibt, zum Beispiel dein WLAN zu Hause. In allen anderen geht der Tunnel von selbst an. Im Heimnetz steht bei *Tunnel* dann **Pausiert im Heimnetz**.

<img src="bilder-ios/heimnetze.png" alt="Von unterwegs: Tunnel pausiert im Heimnetz, Schalter für das WLAN Zuhause" width="240">

### Für die Nacht

**Am sichersten:** Leg das iPhone ans Ladekabel, lass die App offen, schalte **Display anlassen** ein und tippe auf **Abdunkeln**. So läuft alles über das WLAN.

**Mit gesperrtem iPhone** erlaubt iOS der App keine WLAN-Verbindung. Dann meldet sich das Babyphone nur über Bluetooth, also nur in der Nähe. Durch Wände sind das oft nur wenige Meter. Reicht es nicht, kommt die Mitteilung „Überwachung pausiert“ oder „Keine Verbindung“.

<img src="bilder-ios/abgedunkelt.png" alt="Abgedunkelter Bildschirm mit Uhrzeit und Alles ruhig" width="240">

- Wisch die App nicht nach oben weg, sonst endet die Überwachung.
- Ist das iPhone stumm oder läuft ein Fokus wie „Nicht stören“, hörst du auch die Mitteilungen nicht.

## Alle 7 Tage erneuern

Mit einer kostenlosen Apple-ID läuft jede selbst installierte App [nach 7 Tagen ab](https://developer.apple.com/support/compare-memberships/). Sie startet dann nicht mehr, **auch nicht nachts**. Schau also rechtzeitig nach. Außerdem erlaubt Apple damit höchstens 3 solche Apps je iPhone. Mit einem bezahlten Entwicklerkonto hält die App ein Jahr.

Kopplung, Namen und Einstellungen bleiben beim Erneuern erhalten, solange du die App vorher nicht löschst.

### Weg 1: Von Hand mit Xcode

iPhone anschließen, Projekt öffnen und auf **▶** klicken. Das genügt.

### Weg 2: Automatisch mit dem Babyphone-Erneuerer

Der Babyphone-Erneuerer ist eine kleine App für den Mac. Sie erneuert die iPhone-App von selbst, bevor sie abläuft.

<img src="bilder-ios/erneuerer.png" alt="Fenster des Babyphone-Erneuerers auf dem Mac" width="480">

> **Danach die App wieder öffnen!** Beim Erneuern wird die App auf dem iPhone beendet. Sie überwacht erst wieder, wenn du sie öffnest.

**Das brauchst du:** macOS 15 oder neuer und Xcode mit deiner Apple-ID. Die Babyphone-App muss schon einmal mit Xcode auf dem iPhone installiert worden sein, siehe [App installieren](#app-installieren).

**Einrichten:**

1. Öffne auf dem Mac das Programm **Terminal**. Tippe `cd ` mit einem Leerzeichen dahinter, zieh den heruntergeladenen Projektordner ins Fenster und drück die Eingabetaste.
2. Gib `sh mac-app/bauen.sh` ein und drück die Eingabetaste.
3. Zieh die fertige App aus dem Ordner `mac-app/build` in den Ordner **Programme** und öffne sie.
4. Wähle den Projektordner aus, füge dein iPhone hinzu und schalte den Schalter ein. Die Liste **Einrichtung** zeigt, was noch fehlt.

**So arbeitet er:**

- Er prüft jeden Tag stündlich zwischen 12 und 18 Uhr und erneuert, wenn die App keine 4 Tage mehr gilt. Dafür muss der Mac an und angemeldet sein, das iPhone im selben WLAN, entsperrt und ohne VPN.
- Läuft die App gerade auf dem iPhone, wartet er. Sind es weniger als 2 Tage, erneuert er ab 16 Uhr trotzdem.
- Klappt es nicht, meldet der Mac das höchstens einmal am Tag. Unter 2 Tagen steht „DRINGEND“ davor.
- Hast du eine neue Fassung der App heruntergeladen, fragt er vorher nach. Erst nach **Übernehmen** benutzt er sie.

### Weg 3: SideStore

[SideStore](https://sidestore.io) ist eine App aus einem anderen Projekt. Sie erneuert selbst installierte Apps direkt auf dem iPhone, ohne Mac. Einmalig brauchst du trotzdem einen Computer.

1. **Datei bauen:** Dafür brauchst du die App als IPA-Datei. Öffne auf dem Mac das Programm **Terminal**, tippe `cd ` mit einem Leerzeichen dahinter, zieh den Ordner `ios` ins Fenster und drück die Eingabetaste. Füge dann diese Zeilen ein:

   ```sh
   xcodebuild -project Babyphone.xcodeproj -scheme Babyphone -configuration Release \
     -sdk iphoneos -derivedDataPath build CODE_SIGNING_ALLOWED=NO build
   mkdir -p build/Payload
   cp -R build/Build/Products/Release-iphoneos/Babyphone.app build/Payload/
   (cd build && zip -qry Babyphone.ipa Payload)
   ```

   Die fertige Datei liegt dann in `ios/build/Babyphone.ipa`.
2. **SideStore installieren:** Folge der [Anleitung von SideStore](https://docs.sidestore.io/docs/installation/prerequisites).
3. **App hinzufügen:** Schick die IPA-Datei zum Beispiel per AirDrop ans iPhone, schalte das VPN von SideStore ein und füge sie in SideStore unter **My Apps** hinzu.

Gut zu wissen:

- Beim Installieren und Erneuern muss das VPN von SideStore an sein. Ein anderes VPN ist in der Zeit aus.
- SideStore zählt selbst als eine der 3 Apps.
- Erneuere tagsüber und nicht, während die App überwacht.
- Bleib bei einem Weg. Die App aus Xcode und die aus SideStore können zwei getrennte Apps sein, dann kommen Mitteilungen doppelt.
- Diesen Weg haben wir mit der aktuellen App noch nicht ausprobiert.

## Wenn etwas nicht klappt

| Problem | Lösung |
| --- | --- |
| Die App findet kein Babyphone | Ist Bluetooth an und für die App erlaubt? Halte das iPhone direkt daneben. Zieh das Babyphone kurz ab und steck es wieder ein. |
| „Zum Koppeln ist es zu spät“ | Die 10 Minuten sind vorbei. Neu einstecken, dann einmal kurz auf OK drücken. |
| Nach dem Druck auf OK passiert nichts | Der Druck gilt 2 Minuten und für ein Gerät. Drück noch einmal. |
| Dein WLAN steht nicht in der Liste | Das Babyphone kann nur 2,4 GHz. Bei manchen Routern hat dieses Netz einen eigenen Namen. |
| „Keine Verbindung“, obwohl das Babyphone leuchtet | Ist das iPhone im selben WLAN? Schalte ein VPN auf dem iPhone testweise aus. Erlaube unter **Einstellungen > Datenschutz & Sicherheit > Lokales Netzwerk** die App Babyphone. |
| „Die Software auf dem Babyphone ist zu alt“ | Spiel zuerst die neue Firmware auf das Babyphone. |
| Die App startet nicht mehr | Die 7 Tage sind um, siehe [Alle 7 Tage erneuern](#alle-7-tage-erneuern). |
| Xcode meldet „No account“ oder „requires a development team“ | Team bei **Babyphone** und bei **BabyphoneWidget** wählen, siehe Schritt 3. |

## Stand der Tests

Diese Anleitung gehört zu App 4.6.1. Sie läuft auf einem echten iPhone, aber noch nicht jede neue Funktion ist dort erprobt. Dazu gehören der Hinweis bei lautlosem iPhone, die Suche nach WLANs und die Heimnetze. Die Bilder zeigen erfundene Namen, einige stammen aus der Fassung davor.

## Für Neugierige

- Die App ist in Swift geschrieben und braucht keine fremden Bibliotheken. Die Verschlüsselung nutzt Apples CryptoKit.
- WLAN kommt zuerst, Bluetooth springt ein. Pro Babyphone gibt es eine Verbindung.
- Der Quelltext der iPhone-App liegt in [`ios`](ios), der des Erneuerers in [`mac-app`](mac-app).
- Die Schrift Gabarito steht unter der [SIL Open Font License](ios/Shared/Fonts/OFL.txt). Der übrige Code steht unter der [Lizenz des Projekts](LICENSE).
