import Foundation
import ServiceManagement
import UserNotifications

/// Der stündliche Lauf ist ein LaunchAgent, der diese App mit --lauf startet.
/// SMAppService wäre einfacher, startet eine nur lokal signierte App aber nicht (OS_REASON_CODESIGNING).
enum Hintergrund {
    #if TESTVERSION
    static let label = "com.example.babyphone-erneuerer.test"
    #else
    static let label = "com.example.babyphone-erneuerer.lauf"
    #endif
    private static let ziel = "gui/\(getuid())"
    private static let datei = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/LaunchAgents/\(label).plist")
    private static var programm: String { Bundle.main.executablePath ?? "" }

    private static func launchctl(_ args: String...) -> (code: Int32, text: String) { Werkzeug.starte("/bin/launchctl", args, sekunden: 20) }

    /// Eingeschaltet, geladen und zeigt auf diese App
    static var laeuft: Bool {
        guard let p = NSDictionary(contentsOf: datei), (p["ProgramArguments"] as? [String])?.first == programm else { return false }
        return !brauchtFreigabe && launchctl("print", "\(ziel)/\(label)").code == 0
    }
    /// In den Anmeldeobjekten ausgeschaltet
    static var brauchtFreigabe: Bool { FileManager.default.fileExists(atPath: datei.path) && SMAppService.statusForLegacyPlist(at: datei) == .requiresApproval }
    /// Aus dem Download-Ordner startet macOS neue Apps von einem wechselnden Ort, dort ginge die Anmeldung wieder verloren
    static var amFalschenOrt: Bool { Bundle.main.bundlePath.contains("/AppTranslocation/") }

    static func an() throws {
        if amFalschenOrt { throw Fehler("Ziehe die App zuerst in den Ordner Programme und öffne sie dort.") }
        if laeuft { return }
        let plist: [String: Any] = [
            "Label": label, "ProgramArguments": [programm, "--lauf"], "ProcessType": "Background",
            "AssociatedBundleIdentifiers": [Bundle.main.bundleIdentifier ?? ""],
            "StartCalendarInterval": Regeln.laeufe.map { ["Hour": $0, "Minute": Regeln.minute] }
        ]
        try FileManager.default.createDirectory(at: datei.deletingLastPathComponent(), withIntermediateDirectories: true)
        try PropertyListSerialization.data(fromPropertyList: plist, format: .xml, options: 0).write(to: datei, options: .atomic)
        _ = launchctl("bootout", "\(ziel)/\(label)")
        _ = launchctl("enable", "\(ziel)/\(label)")
        let r = launchctl("bootstrap", ziel, datei.path)
        guard r.code == 0 || brauchtFreigabe else { throw Fehler("macOS hat den Hintergrundlauf nicht angenommen: \(r.text.prefix(200))") }
    }

    static func aus() throws {
        _ = launchctl("bootout", "\(ziel)/\(label)")
        if FileManager.default.fileExists(atPath: datei.path) { try FileManager.default.removeItem(at: datei) }
    }
}

enum Mitteilung {
    static func status() async -> UNAuthorizationStatus { await UNUserNotificationCenter.current().notificationSettings().authorizationStatus }

    static func erlauben() async -> Bool { (try? await UNUserNotificationCenter.current().requestAuthorization(options: [.alert, .sound])) ?? false }

    static func senden(_ titel: String, _ text: String) async {
        if await status() == .authorized {
            let c = UNMutableNotificationContent()
            c.title = titel; c.body = text; c.sound = .default
            if (try? await UNUserNotificationCenter.current().add(UNNotificationRequest(identifier: UUID().uuidString, content: c, trigger: nil))) != nil { return }
        }
        // Ohne Erlaubnis für diese App: über den Skripteditor, die Texte gehen als Argumente hinein
        _ = Werkzeug.starte("/usr/bin/osascript", ["-e", "on run a", "-e", "display notification (item 2 of a) with title (item 1 of a)", "-e", "end run", titel, text])
    }
}
