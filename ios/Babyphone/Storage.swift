import Foundation
import Security

/// Gekoppelte Geräte und Verlauf in UserDefaults, Zugriffsschlüssel im Schlüsselbund
enum Storage {
    private static var defaults: UserDefaults { .standard }

    static func load<T: Decodable>(_ type: T.Type, _ key: String) -> T? {
        defaults.data(forKey: key).flatMap { try? JSONDecoder().decode(type, from: $0) }
    }

    static func save<T: Encodable>(_ value: T, _ key: String) {
        defaults.set(try? JSONEncoder().encode(value), forKey: key)
    }

    /// Zufällige Kennung dieses iPhones, 8 Hexzeichen. Damit gibt das Babyphone (ab Firmware 4.3.0) den Platz einer hängen
    /// gebliebenen alten Verbindung derselben App frei.
    /// Im Schlüsselbund und nur für dieses Gerät: Aus einem Backup hätte sonst ein zweites iPhone dieselbe Kennung.
    static let appID: String = {
        defaults.removeObject(forKey: "appID")  // lag früher hier, der Wert kann schon kopiert sein
        let item: [CFString: Any] = [kSecClass: kSecClassGenericPassword, kSecAttrService: "babyphone-app", kSecAttrAccount: "appID"]
        var out: CFTypeRef?
        let status = SecItemCopyMatching(item.merging([kSecReturnData: true]) { $1 } as CFDictionary, &out)
        if status == errSecSuccess, let data = out as? Data, let id = String(data: data, encoding: .utf8) { return id }
        let id = String(format: "%08x", UInt32.random(in: 1...UInt32.max))
        // Gerade nicht lesbar: Die neue Kennung gilt nur für diesen Lauf, die gespeicherte bleibt unberührt
        guard status == errSecItemNotFound else { return id }
        SecItemAdd(item.merging([
            kSecValueData: Data(id.utf8),
            kSecAttrAccessible: kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly,
        ]) { $1 } as CFDictionary, nil)
        return id
    }()

    private static func query(_ name: String) -> [CFString: Any] {
        [kSecClass: kSecClassGenericPassword, kSecAttrService: "babyphone-key", kSecAttrAccount: name]
    }

    static func setKey(_ key: String?, for name: String) {
        SecItemDelete(query(name) as CFDictionary)
        guard let key else { return }
        var item = query(name)
        item[kSecValueData] = Data(key.utf8)
        // Auch bei gesperrtem iPhone lesbar, sonst scheitert das Neuverbinden in der Nacht
        item[kSecAttrAccessible] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        SecItemAdd(item as CFDictionary, nil)
    }

    static func key(for name: String) -> String? {
        var item = query(name)
        item[kSecReturnData] = true
        var out: CFTypeRef?
        guard SecItemCopyMatching(item as CFDictionary, &out) == errSecSuccess, let data = out as? Data else { return nil }
        return String(data: data, encoding: .utf8)
    }
}

/// Gespeicherte Werte eines Babyphones. Der Schlüssel trägt seinen Namen.
struct DeviceStore {
    let name: String
    private static var defaults: UserDefaults { .standard }
    private static let keys = ["boot", "lastEvent", "startedAt", "lostSince", "outageLogged", "wifiOutageKnown", "wifiWarned",
                               "offlineDue", "offlineShown", "offlineBluetooth", "paused", "history", "batteryStages", "pictureVersion"]

    func key(_ key: String) -> String { "\(key)@\(name)" }
    func value<T>(_ key: String) -> T? { Self.defaults.object(forKey: self.key(key)) as? T }
    func bool(_ key: String) -> Bool { value(key) ?? false }
    func set(_ value: Any?, _ key: String) { Self.defaults.set(value, forKey: self.key(key)) }
    /// Kopie des Bildes, damit es auch ohne WLAN zu sehen ist
    private var pictureFile: URL { .applicationSupportDirectory.appending(path: "bilder/\(name).jpg") }
    var picture: Data? {
        get { try? Data(contentsOf: pictureFile) }
        nonmutating set {
            guard let newValue else { return _ = try? FileManager.default.removeItem(at: pictureFile) }
            try? FileManager.default.createDirectory(at: pictureFile.deletingLastPathComponent(), withIntermediateDirectories: true)
            try? newValue.write(to: pictureFile, options: .atomic)
        }
    }
    func removeAll() {
        picture = nil
        for key in Self.keys { Self.defaults.removeObject(forKey: self.key(key)) }
    }

    /// Bis 4.0.6 gab es alles nur einmal. Es gehört dem Babyphone, das damals ausgewählt war.
    @MainActor static func migrate(to name: String?) {
        guard !defaults.bool(forKey: "perDevice") else { return }
        defaults.set(true, forKey: "perDevice")
        guard let name else { return }
        let store = DeviceStore(name: name)
        // Die geplanten Warnungen trugen noch keinen Namen und werden gelöscht. Ob schon eine erschienen ist, zählt aber weiter.
        if let due = defaults.object(forKey: "offlineDue") as? Date, due <= Date() { defaults.set(true, forKey: "offlineShown") }
        defaults.removeObject(forKey: "offlineDue")
        defaults.removeObject(forKey: "monitoring")
        for key in keys {
            guard let old = defaults.object(forKey: key) else { continue }
            store.set(old, key)
            defaults.removeObject(forKey: key)
        }
        NightLog.migrate(to: name)
        if defaults.object(forKey: "monitored") == nil { defaults.set([name], forKey: "monitored") }
    }
}
