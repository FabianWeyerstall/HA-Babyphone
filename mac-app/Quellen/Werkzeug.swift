import Foundation

struct Team: Identifiable, Hashable {
    let id: String
    let name: String
}

struct Telefon {
    let geraet: Geraet
    let bereit: Bool     // gekoppelt und Entwicklermodus an
}

/// Aufrufe von Xcode und seinen Werkzeugen
enum Werkzeug {
    static func starte(_ programm: String, _ args: [String], sekunden: Double = 120) -> (code: Int32, text: String) {
        let ausgabe = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        FileManager.default.createFile(atPath: ausgabe.path, contents: nil)
        defer { try? FileManager.default.removeItem(at: ausgabe) }
        guard let ziel = try? FileHandle(forWritingTo: ausgabe) else { return (1, "") }
        let p = Process()
        p.executableURL = URL(fileURLWithPath: programm)
        p.arguments = args
        p.standardOutput = ziel; p.standardError = ziel; p.standardInput = FileHandle.nullDevice
        var env = ProcessInfo.processInfo.environment
        env["DEVELOPER_DIR"] = xcode
        p.environment = env
        let fertig = DispatchSemaphore(value: 0)
        p.terminationHandler = { _ in fertig.signal() }
        do { try p.run() } catch { return (127, error.localizedDescription) }
        if fertig.wait(timeout: .now() + sekunden) == .timedOut {
            p.terminate()
            if fertig.wait(timeout: .now() + 5) == .timedOut { kill(p.processIdentifier, SIGKILL) }
            return (124, "Zeit abgelaufen")
        }
        return (p.terminationStatus, (try? String(decoding: Data(contentsOf: ausgabe), as: UTF8.self)) ?? "")
    }

    /// Findet Xcode auch dann, wenn nur die Kommandozeilen-Werkzeuge ausgewählt sind. So braucht es kein Administrator-Passwort für xcode-select.
    static var xcode: String? {
        let gewaehlt = (try? FileManager.default.destinationOfSymbolicLink(atPath: "/var/db/xcode_select_link")) ?? ""
        return [gewaehlt, "/Applications/Xcode.app/Contents/Developer", NSHomeDirectory() + "/Applications/Xcode.app/Contents/Developer"].first {
            $0.contains(".app/") && FileManager.default.isExecutableFile(atPath: $0 + "/usr/bin/xcodebuild")
        }
    }

    static func xcodebuild(_ args: [String], sekunden: Double = 900) -> (code: Int32, text: String) {
        guard let xcode else { return (127, "Xcode fehlt") }
        return starte(xcode + "/usr/bin/xcodebuild", args, sekunden: sekunden)
    }

    static func devicectl(_ args: [String], sekunden: Double = 60) -> (code: Int32, text: String) {
        guard xcode != nil else { return (127, "Xcode fehlt") }
        return starte("/usr/bin/xcrun", ["devicectl"] + args, sekunden: sekunden)
    }

    static func xcodeBereit() -> Bool { xcodebuild(["-checkFirstLaunchStatus"], sekunden: 30).code == 0 }

    private static func xcodeWert(_ schluessel: String) -> [String: Any] {
        CFPreferencesAppSynchronize("com.apple.dt.Xcode" as CFString)
        return CFPreferencesCopyAppValue(schluessel as CFString, "com.apple.dt.Xcode" as CFString) as? [String: Any] ?? [:]
    }

    static func konto() -> Bool { xcodeWert("DVTDeveloperAccountManagerAppleIDLists").values.contains { !(($0 as? [Any]) ?? []).isEmpty } }

    static func teams() -> [Team] {
        let alle = xcodeWert("IDEProvisioningTeamByIdentifier").values.flatMap { $0 as? [[String: Any]] ?? [] }
        return Set(alle.compactMap { t in (t["teamID"] as? String).map { Team(id: $0, name: t["teamName"] as? String ?? $0) } }).sorted { $0.name < $1.name }
    }

    static func telefone() -> [Telefon]? {
        guard let json = json(["list", "devices"], sekunden: 30) else { return nil }
        let liste = (json["result"] as? [String: Any])?["devices"] as? [[String: Any]] ?? []
        return liste.compactMap { d in
            let h = d["hardwareProperties"] as? [String: Any] ?? [:], p = d["deviceProperties"] as? [String: Any] ?? [:], c = d["connectionProperties"] as? [String: Any] ?? [:]
            guard h["deviceType"] as? String == "iPhone", h["reality"] as? String != "simulated", let udid = h["udid"] as? String else { return nil }
            return Telefon(geraet: Geraet(name: p["name"] as? String ?? "iPhone", udid: udid),
                           bereit: c["pairingState"] as? String == "paired" && p["developerModeStatus"] as? String == "enabled")
        }
    }

    /// nil, wenn das iPhone nicht erreichbar ist. Ein laufendes Widget (…/Babyphone.app/PlugIns/…) zählt nicht.
    static func appLaeuft(_ udid: String) -> Bool? {
        guard let j = json(["device", "info", "processes", "--device", udid], sekunden: 60),
              let liste = (j["result"] as? [String: Any])?["runningProcesses"] as? [[String: Any]] else { return nil }
        return liste.contains { ($0["executable"] as? String ?? "").contains("/Babyphone.app/Babyphone") }
    }

    enum Installiert { case nichtErreichbar, fehlt, da(Version) }

    static func installiert(_ udid: String, _ kennung: String) -> Installiert {
        guard let j = json(["device", "info", "apps", "--device", udid, "--bundle-id", kennung], sekunden: 60),
              let liste = (j["result"] as? [String: Any])?["apps"] as? [[String: Any]] else { return .nichtErreichbar }
        guard let a = liste.first(where: { $0["bundleIdentifier"] as? String == kennung }) else { return .fehlt }
        return .da(Version(version: a["version"] as? String ?? "0", build: a["bundleVersion"] as? String ?? "0"))
    }

    private static func json(_ args: [String], sekunden: Double) -> [String: Any]? {
        let datei = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".json")
        defer { try? FileManager.default.removeItem(at: datei) }
        guard devicectl(args + ["--json-output", datei.path], sekunden: sekunden).code == 0, let d = try? Data(contentsOf: datei) else { return nil }
        return try? JSONSerialization.jsonObject(with: d) as? [String: Any]
    }
}
