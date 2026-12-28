// Bauen und starten, im Ordner mac-app (BABYPHONE_HOME hält alles von den echten Daten fern):
//   T=$(mktemp -d); swiftc -swift-version 5 Quellen/{Erneuerer,Regeln,Speicher,Werkzeug}.swift Tests/main.swift -o $T/tests && BABYPHONE_HOME=$T $T/tests
// Mit --kennung <Projektordner> am Ende: prüft, ob sich die Bundle-ID aus dem Projekt lesen lässt.
import Foundation

var fehler = 0
func pruefe(_ name: String, _ ok: Bool) { print(ok ? "ok  " : "FEHLER", name); if !ok { fehler += 1 } }
func s(_ rest: Double, _ h: Int, _ laeuft: Bool?, jetzt: Bool = false) -> Regeln.Schritt { Regeln.schritt(restTage: rest, stunde: h, jetzt: jetzt) { laeuft } }

if CommandLine.arguments.contains("--kennung") {
    do {
        try Erneuerer.uebernehmen(Regeln.projekt(CommandLine.arguments.last!)!)
        for team in [nil, "ABCDE12345"] as [String?] {
            let q = try Erneuerer.leseQuelle(team: team)
            print("Team", team ?? "-", "| Version", q.version.text, "|", q.kennung)
            pruefe("Bundle-ID ohne offene Variable", !q.kennung.contains("$") && (team == nil || q.kennung.hasSuffix(team!)))
        }
    } catch { print("FEHLER", error.localizedDescription); exit(1) }
    exit(fehler == 0 ? 0 : 1)
}

if CommandLine.arguments.contains("--trocken") {
    // Signiert bauen wie im echten Lauf, aber nichts installieren und das vorhandene Profil behalten
    let team = Werkzeug.teams().first?.id
    do {
        try Erneuerer.uebernehmen(Regeln.projekt(CommandLine.arguments.last!)!)
        let quelle = try Erneuerer.leseQuelle(team: team)
        let b = try Erneuerer.bauen(team: team, kennung: quelle.kennung, frisch: CommandLine.arguments.contains("--frisch"))
        print("signiert gebaut:", b.app.path)
        print("Version", b.version.text, "Quellen", quelle.version.text, "gilt bis", b.bis, "Team gefunden:", team != nil)
        b.teile.forEach { print("  Teil", $0.kennung, $0.bis, "iPhones:", $0.geraete.count) }
        for t in Werkzeug.telefone() ?? [] {
            print("installiert:", Werkzeug.installiert(t.geraet.udid, quelle.kennung), "App läuft:", Werkzeug.appLaeuft(t.geraet.udid) as Any)
            do { try Erneuerer.pruefeVersion(b.version, quelle.kennung, t.geraet); print("Version darf installiert werden") } catch { print("abgelehnt:", error.localizedDescription) }
            do { try Erneuerer.pruefeVersion(Version(version: "0.9", build: "1"), quelle.kennung, t.geraet); print("FEHLER 0.9 erlaubt") } catch { print("0.9 abgelehnt:", error.localizedDescription) }
        }
        let t = Werkzeug.telefone() ?? []
        print("iPhones:", t.count, "bereit:", t.filter(\.bereit).count, "im Profil:", t.filter { b.enthaelt($0.geraet.udid) }.count)
    } catch { print("FEHLER", error.localizedDescription); exit(1) }
    exit(0)
}

pruefe("6 Tage: nichts", s(6, 12, false) == .nichts)
pruefe("genau 4 Tage: nichts", s(4, 12, false) == .nichts)
pruefe("3 Tage: erneuern", s(3, 12, false) == .erneuern)
pruefe("3 Tage, App läuft: warten", s(3, 17, true) == .warten)
pruefe("1 Tag, App läuft, 15 Uhr: warten", s(1, 15, true) == .warten)
pruefe("1 Tag, App läuft, 16 Uhr: erneuern", s(1, 16, true) == .erneuern)
pruefe("abgelaufen: erneuern", s(-1, 12, false) == .erneuern)
pruefe("nachts: nichts", s(3, 22, false) == .nichts && s(1, 3, false) == .nichts && s(1, 8, false) == .nichts)
pruefe("abends unter 2 Tagen: melden", s(1.5, 20, false) == .macWarAus && s(1.5, 18, false) == .macWarAus)
pruefe("nicht erreichbar", s(3, 12, nil) == .nichtErreichbar)
pruefe("von Hand: auch nachts und bei laufender App", s(6, 23, true, jetzt: true) == .erneuern && s(6, 23, nil, jetzt: true) == .nichtErreichbar)
var gefragt = false
_ = Regeln.schritt(restTage: 6, stunde: 12) { gefragt = true; return false }
pruefe("iPhone wird ohne Grund nicht gefragt", !gefragt)

let app = "com.example.babyphoneABCDE12345"
func v(_ a: String, _ b: String = "1") -> Version { Version(version: a, build: b) }
pruefe("ältere Version erkannt", Regeln.aelter(v("1.0"), als: v("4.0.0", "2")) && Regeln.aelter(v("4.0.0", "1"), als: v("4.0.0", "2")) && Regeln.aelter(v("4.9"), als: v("4.10")))
pruefe("gleich oder neuer erlaubt", !Regeln.aelter(v("4.0.0", "2"), als: v("4.0.0", "2")) && !Regeln.aelter(v("4.0"), als: v("4.0.0")) && !Regeln.aelter(v("4.1"), als: v("4.0.9", "7")))
let jetztZeit = Date()
pruefe("frühester Ablauf zählt", Regeln.fruehestes([jetztZeit + 700, jetztZeit + 300, jetztZeit + 500]) == jetztZeit + 300 && Regeln.fruehestes([jetztZeit]) == jetztZeit && Regeln.fruehestes([]) == nil)
pruefe("nur eigene Kennungen", Regeln.gehoertDazu(app, app: app) && Regeln.gehoertDazu(app + ".widget", app: app) && !Regeln.gehoertDazu(app + "-anders", app: app) && !Regeln.gehoertDazu("com.example.waage", app: app))

let werte = "Build settings for action build and target Babyphone:\n    DEVELOPMENT_TEAM = ABCDE12345\n    MARKETING_VERSION = 4.1.1\n    PRODUCT_BUNDLE_IDENTIFIER = \(app)\n"
pruefe("Werte aus Xcode gelesen", Regeln.wert("PRODUCT_BUNDLE_IDENTIFIER", in: werte) == app && Regeln.wert("MARKETING_VERSION", in: werte) == "4.1.1" && Regeln.wert("BUNDLE_IDENTIFIER", in: werte) == nil)

var k = Calendar(identifier: .gregorian); k.timeZone = TimeZone(identifier: "Europe/Berlin")!
func t(_ d: Int, _ h: Int, _ m: Int) -> Date { k.date(from: DateComponents(year: 2026, month: 12, day: d, hour: h, minute: m))! }
pruefe("nächste Prüfung", Regeln.naechstePruefung(nach: t(24, 9, 0), kalender: k) == t(24, 12, 10) && Regeln.naechstePruefung(nach: t(24, 13, 30), kalender: k) == t(24, 14, 10) && Regeln.naechstePruefung(nach: t(24, 21, 0), kalender: k) == t(25, 12, 10))
pruefe("Restlaufzeit", Regeln.restText(3.6) == "Noch 3 Tage." && Regeln.restText(1.2) == "Noch 1 Tag." && Regeln.restText(-1) == "Die App ist abgelaufen." && Regeln.restText(nil) == "Restlaufzeit unbekannt.")

let fm = FileManager.default, wurzel = fm.temporaryDirectory.appendingPathComponent("Mein Ordner ü \(UUID().uuidString)").standardizedFileURL
try fm.createDirectory(at: wurzel.appendingPathComponent("ios/Babyphone.xcodeproj"), withIntermediateDirectories: true)
fm.createFile(atPath: wurzel.appendingPathComponent("ios/Babyphone.xcodeproj/project.pbxproj").path, contents: Data())
pruefe("Pfad mit Leerzeichen und Umlaut", Regeln.projekt(" \(wurzel.path)\n")?.path == wurzel.path)
pruefe("Unterordner ios gewählt", Regeln.projekt(wurzel.path + "/ios")?.path == wurzel.path)
pruefe("falsche Pfade", Regeln.projekt("") == nil && Regeln.projekt("/tmp") == nil && Regeln.projekt("/gibt/es/nicht") == nil)

// Fehlerfall mit einem iPhone, das es nicht gibt: höchstens eine Mitteilung am Tag, Datum bleibt
Speicher.aendern { $0.an = true; $0.geraete = [Geraet(name: "Test", udid: "00000000-0000000000000000")]; $0.stand = ["00000000-0000000000000000": Stand(giltBis: Date().addingTimeInterval(1.5 * 86400))] }
var texte: [(String, String)] = []
let stunde = Calendar.current.component(.hour, from: Date())
Erneuerer.lauf(jetzt: false) { texte.append(($0, $1)) }
Erneuerer.lauf(jetzt: false) { texte.append(($0, $1)) }
if stunde >= 9 {
    pruefe("eine dringende Mitteilung trotz zwei Läufen", texte.count == 1 && texte[0].0.hasPrefix("DRINGEND"))
    print("     ", texte.first ?? ("", ""))
}
pruefe("Datum unverändert", (Speicher.lesen().restTage("00000000-0000000000000000") ?? 0) > 1.4)
pruefe("ausgeschaltet: kein Lauf", { Speicher.aendern { $0.an = false }; return Erneuerer.lauf(jetzt: false) { _, _ in } == "Ausgeschaltet." }())
print(fehler == 0 ? "Alles in Ordnung" : "\(fehler) Fehler")
exit(fehler == 0 ? 0 : 1)
