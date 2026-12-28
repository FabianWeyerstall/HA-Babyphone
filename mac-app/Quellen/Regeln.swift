import Foundation

struct Version: Equatable {
    var version: String
    var build: String
    var text: String { "\(version) (\(build))" }
}

/// Wann erneuert wird. Reine Logik, geprüft in Tests/main.swift.
enum Regeln {
    static let erneuernAb = 4.0      // Tage
    static let dringendAb = 2.0
    static let fenster = 9..<18
    static let laeufe = 12...17      // jeweils zur 10. Minute, wie im Zeitplan der App
    static let minute = 10

    enum Schritt: Equatable { case nichts, erneuern, warten, nichtErreichbar, macWarAus }

    /// - laeuft: Läuft die Babyphone-App gerade auf dem iPhone? nil, wenn das iPhone nicht erreichbar ist.
    static func schritt(restTage: Double, stunde: Int, jetzt: Bool = false, laeuft: () -> Bool?) -> Schritt {
        if !jetzt {
            guard restTage < erneuernAb else { return .nichts }
            guard fenster.contains(stunde) else {
                return restTage < dringendAb && stunde >= fenster.upperBound ? .macWarAus : .nichts
            }
        }
        guard let laeuft = laeuft() else { return .nichtErreichbar }
        if laeuft && !jetzt && !(restTage < dringendAb && stunde >= 16) { return .warten }
        return .erneuern
    }

    static func naechstePruefung(nach datum: Date, kalender: Calendar = .current) -> Date {
        laeufe.compactMap { kalender.nextDate(after: datum, matching: DateComponents(hour: $0, minute: minute), matchingPolicy: .nextTime) }.min() ?? datum
    }

    static func restText(_ tage: Double?) -> String {
        guard let tage else { return "Restlaufzeit unbekannt." }
        if tage <= 0 { return "Die App ist abgelaufen." }
        return tage < 2 ? "Noch 1 Tag." : "Noch \(Int(tage)) Tage."
    }

    /// App und Widgets haben je ein eigenes Profil. Läuft eines ab, startet dieser Teil nicht mehr, also zählt das früheste.
    static func fruehestes(_ daten: [Date]) -> Date? { daten.min() }

    /// Ein Wert aus der Ausgabe von xcodebuild -showBuildSettings
    static func wert(_ name: String, in text: String) -> String? {
        text.components(separatedBy: "\n").lazy.map { $0.trimmingCharacters(in: .whitespaces) }.first { $0.hasPrefix(name + " = ") }.map { String($0.dropFirst(name.count + 3)) }
    }

    /// Gehört diese Kennung zur Babyphone-App? Nur solche Profile werden angefasst.
    static func gehoertDazu(_ kennung: String, app: String) -> Bool { kennung == app || kennung.hasPrefix(app + ".") }

    /// Ist a älter als b? Verglichen wird erst die Version, dann die Build-Nummer.
    static func aelter(_ a: Version, als b: Version) -> Bool {
        func teile(_ t: String) -> [Int] { t.split(separator: ".").map { Int($0) ?? 0 } }
        func vergleiche(_ x: String, _ y: String) -> Int {
            let l = teile(x), r = teile(y)
            for i in 0..<max(l.count, r.count) {
                let d = (i < l.count ? l[i] : 0) - (i < r.count ? r[i] : 0)
                if d != 0 { return d }
            }
            return 0
        }
        let v = vergleiche(a.version, b.version)
        return v != 0 ? v < 0 : vergleiche(a.build, b.build) < 0
    }

    /// Der Ordner selbst oder, falls versehentlich "ios" gewählt wurde, der darüber
    static func projekt(_ eingabe: String) -> URL? {
        let text = eingabe.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !text.isEmpty else { return nil }
        let url = URL(fileURLWithPath: (text as NSString).expandingTildeInPath).standardizedFileURL
        return [url, url.deletingLastPathComponent()].first {
            FileManager.default.fileExists(atPath: $0.appendingPathComponent("ios/Babyphone.xcodeproj/project.pbxproj").path)
        }
    }
}
