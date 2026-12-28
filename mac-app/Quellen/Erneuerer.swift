import Foundation

enum Erneuerer {
    private static let ausgelassen: Set = ["build-ipa", "xcuserdata", ".DS_Store"]
    private static let profile = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Developer/Xcode/UserData/Provisioning Profiles")
    private static let nichtErreichbar = "Das iPhone war nicht erreichbar. Es muss im selben WLAN sein (VPN aus) oder am Kabel hängen."

    // MARK: Quellen übernehmen

    /// Der Hintergrundlauf baut aus einer geprüften Kopie. So landet nie eine halbfertige Änderung auf dem iPhone.
    static func uebernehmen(_ projekt: URL) throws {
        guard Werkzeug.xcode != nil else { throw Fehler("Xcode fehlt. Lade es aus dem App Store und öffne es einmal.") }
        let r = Werkzeug.xcodebuild(argumente(projekt.appendingPathComponent("ios"), "Pruefung") + ["CODE_SIGNING_ALLOWED=NO", "build"])
        guard r.code == 0 else {
            Speicher.notieren("Prüfen fehlgeschlagen: " + kurz(r.text))
            if r.text.lowercased().contains("license") { throw Fehler("Öffne Xcode einmal und bestätige die Lizenz.") }
            if r.text.contains("is not installed") { throw Fehler("In Xcode fehlt iOS. Lade es in Xcode unter Settings > Components.") }
            throw Fehler("Die Babyphone-App lässt sich gerade nicht bauen. Es bleibt beim bisherigen Stand.")
        }
        guard let fd = Speicher.sperre("lauf.lock", warten: false) else { throw Fehler("Gerade läuft ein Erneuern. Versuch es in ein paar Minuten noch einmal.") }
        defer { close(fd) }
        let fm = FileManager.default, neu = Speicher.basis.appendingPathComponent("quelle.neu")
        try? fm.removeItem(at: neu)
        for datei in dateien(projekt.appendingPathComponent("ios")) {
            let ziel = neu.appendingPathComponent(datei)
            try fm.createDirectory(at: ziel.deletingLastPathComponent(), withIntermediateDirectories: true)
            try fm.copyItem(at: projekt.appendingPathComponent("ios/" + datei), to: ziel)
        }
        try? fm.removeItem(at: Speicher.quelle)
        try fm.moveItem(at: neu, to: Speicher.quelle)
    }

    static func veraltet(_ projekt: URL) -> Bool {
        let neu = projekt.appendingPathComponent("ios"), a = dateien(neu)
        return a != dateien(Speicher.quelle) || a.contains {
            !FileManager.default.contentsEqual(atPath: neu.appendingPathComponent($0).path, andPath: Speicher.quelle.appendingPathComponent($0).path)
        }
    }

    private static func dateien(_ wurzel: URL) -> Set<String> {
        let e = FileManager.default.enumerator(atPath: wurzel.path)
        var liste = Set<String>()
        while let pfad = e?.nextObject() as? String {
            if !ausgelassen.isDisjoint(with: pfad.components(separatedBy: "/")) { continue }
            if e?.fileAttributes?[.type] as? FileAttributeType == .typeRegular { liste.insert(pfad) }
        }
        return liste
    }

    // MARK: Bauen

    private static func argumente(_ ios: URL, _ ordner: String) -> [String] {
        ["-project", ios.appendingPathComponent("Babyphone.xcodeproj").path, "-scheme", "Babyphone", "-configuration", "Release",
         "-destination", "generic/platform=iOS", "-derivedDataPath", Speicher.bau.appendingPathComponent(ordner).path]
    }

    private static func teamArgument(_ team: String?) -> [String] { team.map { ["DEVELOPMENT_TEAM=\($0)"] } ?? [] }

    private static func kurz(_ text: String) -> String {
        let fehler = text.components(separatedBy: "\n").filter { $0.contains("error:") }.prefix(5).map { $0.trimmingCharacters(in: .whitespaces) }
        return fehler.isEmpty ? String(text.suffix(400)) : fehler.joined(separator: " | ")
    }

    private static func profil(_ url: URL) -> (bis: Date, geraete: [String], app: String)? {
        guard let d = Werkzeug.starte("/usr/bin/security", ["cms", "-D", "-i", url.path]).text.data(using: .utf8),
              let p = try? PropertyListSerialization.propertyList(from: d, format: nil) as? [String: Any],
              let bis = p["ExpirationDate"] as? Date else { return nil }
        let app = ((p["Entitlements"] as? [String: Any])?["application-identifier"] as? String ?? "").split(separator: ".", maxSplits: 1).last.map(String.init) ?? ""
        return (bis, p["ProvisionedDevices"] as? [String] ?? [], app)
    }

    /// Profile der App und ihrer Widgets, nie die anderer Projekte
    private static func eigeneProfile(_ kennung: String) -> [(datei: URL, app: String)] {
        let alle = (try? FileManager.default.contentsOfDirectory(at: profile, includingPropertiesForKeys: nil)) ?? []
        return alle.filter { $0.pathExtension == "mobileprovision" }.compactMap { url in
            guard let app = profil(url)?.app, Regeln.gehoertDazu(app, app: kennung) else { return nil }
            return (url, app)
        }
    }

    struct Gebaut {
        var app: URL
        var version: Version
        var bis: Date
        var teile: [(kennung: String, bis: Date, geraete: [String])]
        func enthaelt(_ udid: String) -> Bool { teile.allSatisfy { $0.geraete.contains(udid) } }
    }

    /// Alle signierten Teile stehen in der gebauten App selbst: die App und jede Erweiterung darin
    static func untersuche(_ app: URL, _ haupt: String) throws -> Gebaut {
        let innen = FileManager.default.enumerator(at: app, includingPropertiesForKeys: nil)?.compactMap { $0 as? URL } ?? []
        var teile: [(kennung: String, bis: Date, geraete: [String])] = []
        for teil in [app] + innen.filter({ ["appex", "app"].contains($0.pathExtension) }) {
            guard let kennung = info(teil)["CFBundleIdentifier"] as? String, Regeln.gehoertDazu(kennung, app: haupt) else {
                throw Fehler("In der gebauten App steckt ein fremder Teil: \(teil.lastPathComponent).")
            }
            guard let p = profil(teil.appendingPathComponent("embedded.mobileprovision")), p.app == kennung || p.app.hasSuffix("*") else {
                throw Fehler("\(teil.lastPathComponent) hat keine passende Signatur.")
            }
            teile.append((kennung, p.bis, p.geraete))
        }
        let i = info(app)
        return Gebaut(app: app, version: Version(version: i["CFBundleShortVersionString"] as? String ?? "0", build: i["CFBundleVersion"] as? String ?? "0"),
                      bis: Regeln.fruehestes(teile.map(\.bis))!, teile: teile)
    }

    private static func info(_ teil: URL) -> [String: Any] {
        (try? PropertyListSerialization.propertyList(from: Data(contentsOf: teil.appendingPathComponent("Info.plist")), format: nil)) as? [String: Any] ?? [:]
    }

    struct Quelle {
        var version: Version
        /// Bundle-ID der App. Im Projekt steckt darin das Team, deshalb rechnet Xcode sie aus.
        var kennung: String
    }

    /// Version und Bundle-ID der übernommenen Quellen, ohne zu bauen
    static func leseQuelle(team: String?) throws -> Quelle {
        let r = Werkzeug.xcodebuild(["-project", Speicher.quelle.appendingPathComponent("Babyphone.xcodeproj").path, "-target", "Babyphone",
                                     "-configuration", "Release"] + teamArgument(team) + ["-showBuildSettings"], sekunden: 90)
        guard r.code == 0, let v = Regeln.wert("MARKETING_VERSION", in: r.text), let kennung = Regeln.wert("PRODUCT_BUNDLE_IDENTIFIER", in: r.text) else {
            Speicher.notieren("Projekt nicht lesbar: " + kurz(r.text))
            throw Fehler("Das Projekt der Babyphone-App ließ sich nicht lesen. Einzelheiten stehen im Protokoll.")
        }
        return Quelle(version: Version(version: v, build: Regeln.wert("CURRENT_PROJECT_VERSION", in: r.text) ?? "0"), kennung: kennung)
    }

    /// Eine ältere App könnte die Daten der neueren nicht lesen, deshalb kommt sie nie darüber
    static func pruefeVersion(_ neu: Version, _ kennung: String, _ g: Geraet) throws {
        switch Werkzeug.installiert(g.udid, kennung) {
        case .nichtErreichbar: throw Fehler(nichtErreichbar)
        case .fehlt: return
        case .da(let alt):
            if Regeln.aelter(neu, als: alt) {
                throw Fehler("Auf dem iPhone ist die neuere Version \(alt.text), der Mac hat noch \(neu.text). Klicke in Babyphone-Erneuerer auf „Übernehmen“ oder wähle den Ordner der neuen Version.")
            }
        }
    }

    /// Xcode verwendet ein vorhandenes Profil bis zum Ablauf weiter. Für frische 7 Tage wird es deshalb so lange beiseitegelegt.
    static func bauen(team: String?, kennung: String, frisch: Bool = true) throws -> Gebaut {
        let fm = FileManager.default, ablage = Speicher.bau.appendingPathComponent("alte-profile")
        try? fm.createDirectory(at: ablage, withIntermediateDirectories: true)
        var verschoben: [(ablage: URL, ort: URL, app: String)] = []
        if frisch {
            for alt in eigeneProfile(kennung) {
                let ziel = ablage.appendingPathComponent(alt.datei.lastPathComponent)
                try? fm.removeItem(at: ziel)
                if (try? fm.moveItem(at: alt.datei, to: ziel)) != nil { verschoben.append((ziel, alt.datei, alt.app)) }
            }
        }
        // Hat Xcode für einen Teil kein neues geholt, kommt dessen altes zurück
        defer {
            let neue = Set(eigeneProfile(kennung).map(\.app))
            for v in verschoben where !neue.contains(v.app) { try? fm.moveItem(at: v.ablage, to: v.ort) }
        }
        let r = Werkzeug.xcodebuild(argumente(Speicher.quelle, "DerivedData") + teamArgument(team) + ["-allowProvisioningUpdates", "build"])
        guard r.code == 0 else {
            let grund = kurz(r.text)
            Speicher.notieren("Bauen fehlgeschlagen: " + grund)
            if grund.lowercased().contains("maximum app id") || grund.lowercased().contains("app id limit") {
                throw Fehler("Apple erlaubt mit kostenlosem Account nur 10 neue App-Kennungen in 7 Tagen. Der nächste Versuch klappt erst in ein paar Tagen.")
            }
            if ["account", "sign", "provision", "certificate", "team"].contains(where: grund.lowercased().contains) {
                throw Fehler("Xcode konnte die App nicht signieren. Öffne Xcode und prüfe unter Settings > Accounts deine Anmeldung.")
            }
            throw Fehler("Die App ließ sich nicht bauen. Einzelheiten stehen im Protokoll.")
        }
        let app = Speicher.bau.appendingPathComponent("DerivedData/Build/Products/Release-iphoneos/Babyphone.app")
        return try untersuche(app, kennung)
    }

    private static func installieren(_ app: URL, _ g: Geraet) throws {
        let r = Werkzeug.devicectl(["device", "install", "app", "--device", g.udid, app.path], sekunden: 240)
        guard r.code != 0 else { return }
        Speicher.notieren("Installieren auf \(g.name) fehlgeschlagen: " + String(r.text.replacingOccurrences(of: "\n", with: " ").suffix(600)))
        throw Fehler(r.text.lowercased().contains("locked") ? "Das iPhone war gesperrt. Entsperre es, dann klappt der nächste Versuch." : nichtErreichbar)
    }

    // MARK: Lauf

    /// Gibt das Ergebnis in einem Satz zurück. melden bekommt Titel und Text, höchstens einmal am Tag je iPhone.
    @discardableResult
    static func lauf(jetzt: Bool, melden: (String, String) -> Void) -> String {
        guard let fd = Speicher.sperre("lauf.lock", warten: false) else { return "Gerade läuft schon ein Erneuern." }
        defer { close(fd) }
        let e = Speicher.lesen()
        guard jetzt || e.an else { return "Ausgeschaltet." }
        var ergebnisse: [String] = [], gebaut: Gebaut?, quelle: Quelle?
        for g in e.geraete {
            let rest = e.restTage(g.udid), stunde = Calendar.current.component(.hour, from: Date())
            func problem(_ grund: String) {
                let zeile = "\(g.name): \(grund)"
                Speicher.notieren(zeile + " " + Regeln.restText(rest))
                ergebnisse.append(zeile)
                let f = DateFormatter(); f.dateFormat = "yyyy-MM-dd"
                let heute = f.string(from: Date())
                guard !jetzt, e.stand[g.udid]?.gemeldet != heute else { return }
                Speicher.aendern { $0.stand[g.udid, default: Stand()].gemeldet = heute }
                melden(((rest ?? 0) < Regeln.dringendAb ? "DRINGEND: " : "") + "Babyphone-App nicht erneuert", "\(g.name): \(Regeln.restText(rest)) \(grund)")
            }
            switch Regeln.schritt(restTage: rest ?? 0, stunde: stunde, jetzt: jetzt, laeuft: { Werkzeug.appLaeuft(g.udid) }) {
            case .nichts: ergebnisse.append("\(g.name): nichts zu tun.")
            case .warten:
                Speicher.notieren("\(g.name): Die App läuft gerade, später noch einmal.")
                ergebnisse.append("\(g.name): wartet, weil die App gerade läuft.")
            case .nichtErreichbar: problem(nichtErreichbar)
            case .macWarAus: problem("Der Mac war tagsüber aus. Lass ihn morgen zwischen 12 und 18 Uhr an.")
            case .erneuern:
                do {
                    // Vor dem Bauen, damit ein veralteter Stand nicht stündlich neue Profile holt
                    let q = try quelle ?? leseQuelle(team: e.team)
                    quelle = q
                    try pruefeVersion(gebaut?.version ?? q.version, q.kennung, g)
                    let b = try gebaut ?? bauen(team: e.team, kennung: q.kennung)
                    gebaut = b
                    guard jetzt || b.bis.timeIntervalSinceNow > Regeln.erneuernAb * 86400 else { throw Fehler("Xcode hat keine frische Signatur geholt. Öffne Xcode und prüfe unter Settings > Accounts deine Anmeldung.") }
                    guard b.enthaelt(g.udid) else { throw Fehler("Dieses iPhone ist noch nicht registriert. Installiere die App einmal per Kabel mit Xcode.") }
                    // Das Bauen dauert ein paar Minuten, deshalb direkt vor dem Installieren noch einmal nachsehen
                    let nochmal = Regeln.schritt(restTage: rest ?? 0, stunde: stunde, jetzt: jetzt, laeuft: { Werkzeug.appLaeuft(g.udid) })
                    if nochmal == .warten {
                        Speicher.notieren("\(g.name): Die App wurde inzwischen geöffnet, später noch einmal.")
                        ergebnisse.append("\(g.name): wartet, weil die App gerade läuft.")
                        continue
                    }
                    try pruefeVersion(b.version, q.kennung, g)
                    try installieren(b.app, g)
                    Speicher.aendern { $0.stand[g.udid] = Stand(giltBis: b.bis) }
                    let text = "\(g.name): erneuert, gilt bis \(b.bis.formatted(date: .numeric, time: .shortened))."
                    Speicher.notieren(text)
                    ergebnisse.append(text)
                } catch { problem(error.localizedDescription) }
            }
        }
        let text = ergebnisse.isEmpty ? "Kein iPhone ausgewählt." : ergebnisse.joined(separator: "\n")
        Speicher.aendern { $0.letzterLauf = Date(); $0.letztesErgebnis = text }
        return text
    }
}
