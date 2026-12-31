import Foundation

/// Ein gekoppeltes Babyphone. `name` ist sein eindeutiger Gerätename, z. B. "babyphone-a1b2c3".
struct Babyphone: Codable, Identifiable, Equatable {
    var name: String
    var title: String
    var lastHost: String?
    /// Frühere Adressen, neueste zuerst: Zu Hause und bei den Großeltern hat es verschiedene
    var olderHosts: [String]?
    /// Ist die dauerhafte Bluetooth-Verbindung im Babyphone eingeschaltet? nil: Seine Firmware kennt sie nicht.
    var bluetooth: Bool?
    var id: String { name }
    /// Kann auch Elternstation sein
    static func hasDisplay(_ name: String) -> Bool { name.hasPrefix("tdisplay-") || name.hasPrefix("babydisplay-") }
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
    let ip: String?
    let sound: Bool?
    let threshold: Double?
    let gate: Bool?
    let listeners: Int?
    let mic: String?
    /// Prüfsumme des Bildes, leer ohne Bild. Fehlt bei Firmware ohne Bilder.
    let pic: String?
    let ble: Bool?
    /// Wie es um das WLAN des Babyphones steht. Fehlt bei Firmware vor 4.5.0.
    let wifi: String?
    // battery
    let list: [DeviceBattery]?
}

/// Akku einer Elternstation, die an diesem Babyphone hängt, oder des Babyphones selbst. Das Babyphone schickt immer alle.
struct DeviceBattery: Decodable, Equatable, Identifiable {
    /// "own": das Babyphone selbst
    let id: String
    /// "rund" oder "quer"
    let kind: String
    /// Prozent. -1: lässt sich gerade nicht messen, beim T-Display am Ladegerät
    let pct: Int
    /// "battery", "charging" oder "missing"
    let pw: String

    static let low = 20, empty = 10

    var isCharging: Bool { pw == "charging" }
    var isMissing: Bool { pw == "missing" }
    var isLow: Bool { pw == "battery" && (0...Self.low).contains(pct) }

    var title: String {
        id == "own" ? "Babyphone" : kind == "quer" ? "Elternstation (T-Display)" : "Elternstation (rundes Display)"
    }

    /// Eine Elternstation nennt als `id` die letzten acht Stellen ihrer Adresse, ihr Gerätename endet auf die letzten sechs
    func belongs(to name: String) -> Bool {
        guard id != "own", let end = name.split(separator: "-").last, end.count == 6 else { return false }
        return id.hasSuffix(end.lowercased())
    }

    var text: String {
        if isMissing { return "Akku fehlt oder ist defekt" }
        let percent = pct < 0 ? "" : "\(pct) %"
        if isCharging { return percent.isEmpty ? "Akku lädt" : "Akku lädt, \(percent)" }
        return percent.isEmpty ? "Akkustand unbekannt" : "Akku \(percent)"
    }

    var symbol: String {
        if isMissing { return "exclamationmark.triangle.fill" }
        if isCharging { return "battery.100percent.bolt" }
        switch pct {
        case ..<13: return "battery.0percent"
        case ..<38: return "battery.25percent"
        case ..<63: return "battery.50percent"
        case ..<88: return "battery.75percent"
        default: return "battery.100percent"
        }
    }

    /// Wovor zuletzt gewarnt wurde: 0 nichts, 1 fast leer (20 %), 2 ans Ladegerät (10 %).
    /// Erst am Ladegerät oder deutlich über der Grenze gilt es als erledigt, sonst käme die Warnung bei schwankender Messung doppelt.
    func stage(after old: Int) -> Int {
        if isCharging || pct >= Self.low + 5 { return 0 }
        guard pw == "battery", pct >= 0 else { return old }
        return max(old, pct <= Self.empty ? 2 : pct <= Self.low ? 1 : 0)
    }
}

/// Ein Display, das gerade Elternstation ist. Es erzählt seinen Akku dem Babyphone, von dort kennt ihn die App.
struct ParentStation: Identifiable {
    let battery: DeviceBattery
    /// Bei welchem Babyphone es zuhört
    let babyName: String
    let babyTitle: String
    /// So heißt es in der App, falls es dort auch gekoppelt ist
    let deviceName: String?
    var id: String { "\(babyName) \(battery.id)" }
}

/// Eine Akkuzeile auf der Hauptseite
struct BatteryNote: Identifiable {
    let id: String
    let battery: DeviceBattery
    let text: String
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
    /// Was das Babyphone zuletzt um sich herum gesehen hat. Fehlt bei Firmware vor 4.3.0.
    let found: [String]?
    /// Steigt nach jeder fertigen Suche. Fehlt bei Firmware, die nicht auf Wunsch suchen kann.
    let scan: Int?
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
