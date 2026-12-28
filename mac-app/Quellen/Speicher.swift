import Foundation

struct Fehler: LocalizedError {
    let text: String
    init(_ text: String) { self.text = text }
    var errorDescription: String? { text }
}

struct Geraet: Codable, Identifiable, Equatable {
    var name: String
    var udid: String
    var id: String { udid }
}

struct Stand: Codable {
    var giltBis: Date?
    var gemeldet: String?
}

struct Einstellungen: Codable {
    var pfad = ""
    var team: String?
    var an = false
    var geraete: [Geraet] = []
    var stand: [String: Stand] = [:]
    var letzterLauf: Date?
    var letztesErgebnis: String?

    func restTage(_ udid: String) -> Double? { stand[udid]?.giltBis.map { $0.timeIntervalSinceNow / 86400 } }
}

/// Dateien der App unter ~/Library. Fenster und Hintergrundlauf teilen sie sich, deshalb wird jede Änderung unter einer Sperre gemacht.
enum Speicher {
    static let name = "Babyphone-Erneuerer"
    static let basis = heim("Application Support")
    static let bau = heim("Caches")
    static let quelle = basis.appendingPathComponent("quelle")
    static let protokoll = basis.appendingPathComponent("protokoll.log")
    private static let datei = basis.appendingPathComponent("einstellungen.json")

    private static func heim(_ ordner: String) -> URL {
        // BABYPHONE_HOME nur für Tests: ein Lauf wie auf einem frischen Mac
        let home = ProcessInfo.processInfo.environment["BABYPHONE_HOME"].map { URL(fileURLWithPath: $0) } ?? FileManager.default.homeDirectoryForCurrentUser
        let url = home.appendingPathComponent("Library/\(ordner)/\(name)")
        try? FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        return url
    }

    static func sperre(_ name: String, warten: Bool) -> Int32? {
        let fd = open(basis.appendingPathComponent(name).path, O_CREAT | O_RDWR | O_CLOEXEC, 0o600)
        guard fd >= 0 else { return nil }
        if flock(fd, LOCK_EX | (warten ? 0 : LOCK_NB)) == 0 { return fd }
        close(fd)
        return nil
    }

    static func lesen() -> Einstellungen {
        let d = JSONDecoder(); d.dateDecodingStrategy = .iso8601
        return (try? d.decode(Einstellungen.self, from: Data(contentsOf: datei))) ?? Einstellungen()
    }

    @discardableResult
    static func aendern(_ tun: (inout Einstellungen) -> Void) -> Einstellungen {
        let fd = sperre("einstellungen.lock", warten: true)
        defer { if let fd { close(fd) } }
        var e = lesen()
        tun(&e)
        let c = JSONEncoder(); c.dateEncodingStrategy = .iso8601; c.outputFormatting = [.prettyPrinted, .sortedKeys]
        try? c.encode(e).write(to: datei, options: .atomic)
        return e
    }

    static func notieren(_ text: String) {
        let f = DateFormatter(); f.dateFormat = "yyyy-MM-dd HH:mm:ss"
        var alt = (try? String(contentsOf: protokoll, encoding: .utf8)) ?? ""
        if alt.utf8.count > 200_000 { alt = String(alt.suffix(50_000)) }
        try? (alt + "\(f.string(from: Date())) \(text)\n").write(to: protokoll, atomically: true, encoding: .utf8)
    }
}
