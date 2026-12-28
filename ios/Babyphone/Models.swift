import Foundation

/// Ein gekoppeltes Babyphone. `name` ist sein eindeutiger Gerätename, z. B. "babyphone-a1b2c3".
struct Babyphone: Codable, Identifiable, Equatable {
    var name: String
    var title: String
    var lastHost: String?
    /// Ist die dauerhafte Bluetooth-Verbindung im Babyphone eingeschaltet? nil: Seine Firmware kennt sie nicht.
    var bluetooth: Bool?
    var id: String { name }
}

/// Eine Zeile aus GET /events
struct EventLine: Decodable {
    let type: String
    // hello
    let boot: String?
    let name: String?
    let version: String?
    // sound
    let id: Int?
    let age_ms: Double?
    // sound und level
    let db: Double?
    // level
    let sound: Bool?
    let threshold: Double?
    let gate: Bool?
    let listeners: Int?
    let mic: String?
    let ble: Bool?
    /// Wie es um das WLAN des Babyphones steht. Fehlt bei Firmware vor 4.5.0.
    let wifi: String?
}

/// Das Feld `wifi` aus der Pegelzeile
enum WifiState: String {
    case ok, connecting, notSetUp = "none", notFound = "not_found", password, failed

    /// Einen Wert, den diese App noch nicht kennt, behandelt sie wie „kommt nicht ins WLAN“
    init(line: String) { self = Self(rawValue: line) ?? .failed }

    /// Gespeichert ist ein WLAN, aber es klappt nicht
    var isOutage: Bool { [.notFound, .password, .failed].contains(self) }

    var hint: String? {
        switch self {
        case .ok, .connecting: nil
        case .notSetUp: "Nur über Bluetooth verbunden. Im Babyphone ist kein WLAN gespeichert."
        case .notFound: "Nur über Bluetooth verbunden. Keins der gespeicherten WLANs ist in Reichweite."
        case .password: "Nur über Bluetooth verbunden. Die WLAN-Anmeldung klappt nicht, prüfe Passwort und Empfang."
        case .failed: "Nur über Bluetooth verbunden. Das Babyphone kommt nicht ins WLAN."
        }
    }
}

struct WifiList: Decodable {
    let current: String
    let networks: [String]
    /// Was das Babyphone beim letzten Verbinden um sich herum gesehen hat. Fehlt bei Firmware vor 4.3.0.
    let found: [String]?
}

struct HistoryEntry: Codable, Identifiable {
    enum Kind: String, Codable { case sound, offline, online, mic, unstable }
    var id = UUID()
    let kind: Kind
    let date: Date
    var db: Double?
}

/// Zählt kurze Abbrüche, die für die Warnung "Keine Verbindung" zu schnell wieder vorbei sind
struct Dropouts {
    private var times: [Date] = []
    private var reported = false

    /// true, wenn jetzt gewarnt werden soll: beim dritten Abbruch in 10 Minuten, dann erst wieder nach 10 ruhigen Minuten
    mutating func add(_ now: Date) -> Bool {
        times.removeAll { now.timeIntervalSince($0) > 600 }
        if times.isEmpty { reported = false }
        times.append(now)
        guard times.count >= 3, !reported else { return false }
        reported = true
        return true
    }
}

/// Die drei Stufen zur Auswahl. Dazwischen gibt es einen eigenen Wert.
enum Sensitivity: String, CaseIterable, Identifiable {
    case any = "Jeder Laut", cry = "Quengeln und Weinen", loud = "Nur lautes Weinen"
    var id: String { rawValue }

    /// Ab dieser Lautstärke am Mikrofon wird gemeldet
    var threshold: Double {
        switch self {
        case .any: 50
        case .cry: 60
        case .loud: 70
        }
    }

    init?(threshold: Double) {
        guard let match = Self.allCases.first(where: { abs($0.threshold - threshold) < 0.5 }) else { return nil }
        self = match
    }
}
