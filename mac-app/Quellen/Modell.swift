import AppKit
import SwiftUI

@MainActor @Observable
final class Modell {
    enum Zustand { case offen, ok, prueft }

    var e = Speicher.lesen()
    var pfad = ""
    var beschaeftigt: String?
    var fehler: String?
    var veraltet = false
    /// Offene Frage, ob der abweichende Stand aus diesem Ordner übernommen werden soll
    var frageStand: URL?
    var telefone: [Telefon] = []
    var teams: [Team] = []

    var xcode = Zustand.prueft
    var start = Zustand.prueft
    var ios = Zustand.prueft
    var konto = Zustand.prueft
    var iphone = Zustand.prueft
    var mitteilungen = Zustand.prueft
    var hintergrund = Zustand.prueft
    var ordner = Zustand.prueft
    private var prueft = false
    private var iosGeprueft: String?

    init() { pfad = e.pfad }

    var projekt: URL? { Regeln.projekt(pfad) }
    var weitere: [Telefon] { telefone.filter { t in !e.geraete.contains { $0.udid == t.geraet.udid } } }

    private func ausserhalb<T: Sendable>(_ tun: @escaping @Sendable () throws -> T) async throws -> T {
        try await Task.detached(priority: .userInitiated, operation: tun).value
    }

    func pruefen() async {
        guard !prueft else { return }
        prueft = true
        defer { prueft = false }
        e = Speicher.lesen()
        // Nach einem Umzug der App oder einem neuen Stand meldet sie sich selbst wieder an
        if e.an, !Hintergrund.laeuft, !Hintergrund.brauchtFreigabe { try? Hintergrund.an() }
        hintergrund = Hintergrund.laeuft ? .ok : .offen
        mitteilungen = await Mitteilung.status() == .authorized ? .ok : .offen
        let da = Werkzeug.xcode != nil
        xcode = da ? .ok : .offen
        let projekt = projekt, uebernommen = Regeln.projekt(e.pfad)
        // Beim ersten Mal fragt macOS hier nach dem Zugriff, das darf das Fenster nicht anhalten
        let lesbar = try? await ausserhalb { try projekt.map { try Data(contentsOf: $0.appendingPathComponent("ios/Babyphone.xcodeproj/project.pbxproj")).count > 0 } }
        ordner = lesbar == true ? .ok : .offen
        guard da else { start = .offen; ios = .offen; konto = .offen; iphone = .offen; return }
        konto = Werkzeug.konto() ? .ok : .offen
        teams = Werkzeug.teams()
        if e.team == nil || !teams.contains(where: { $0.id == e.team }), let erstes = teams.first { e = Speicher.aendern { $0.team = erstes.id } }
        async let bereit = try? ausserhalb { Werkzeug.xcodeBereit() }
        async let liste = try? ausserhalb { Werkzeug.telefone() }
        async let alt = try? ausserhalb { uebernommen.map(Erneuerer.veraltet) ?? false }
        start = await bereit == true ? .ok : .offen
        if let l = await liste ?? nil { telefone = l }
        iphone = telefone.contains { $0.bereit } ? .ok : .offen
        veraltet = await alt == true && e.an
        if start == .ok, let projekt, iosGeprueft != projekt.path {
            let text = try? await ausserhalb {
                Werkzeug.xcodebuild(["-showdestinations", "-project", projekt.appendingPathComponent("ios/Babyphone.xcodeproj").path, "-scheme", "Babyphone"], sekunden: 60).text
            }
            ios = text?.contains("Any iOS Device") == true && text?.contains("is not installed") == false ? .ok : .offen
            if ios == .ok { iosGeprueft = projekt.path }
        } else if start != .ok || projekt == nil { ios = .offen }
    }

    func ordnerWaehlen() {
        let p = NSOpenPanel()
        p.canChooseDirectories = true; p.canChooseFiles = false
        p.message = "Wähle den Ordner babyphone-esp32"
        p.prompt = "Auswählen"
        if p.runModal() == .OK, let url = p.url { pfad = Regeln.projekt(url.path)?.path ?? url.path; pfadGeaendert() }
    }

    /// Ein neuer Pfad gilt erst, wenn seine App sich bauen lässt
    func pfadGeaendert() {
        Task {
            if e.an, let projekt, projekt.path != e.pfad { await schalten(true) }
            await pruefen()
        }
    }

    /// Eine vorhandene Kopie wird nie still ersetzt: Weicht der Ordner ab, fragt das Fenster nach (uebernehmen == nil).
    func schalten(_ an: Bool, uebernehmen: Bool? = nil) async {
        guard beschaeftigt == nil else { return }
        fehler = nil
        do {
            if an {
                guard let projekt else { throw Fehler("In diesem Ordner liegt kein Babyphone-Projekt. Wähle den Ordner babyphone-esp32.") }
                let kopie = FileManager.default.fileExists(atPath: Speicher.quelle.path)
                beschaeftigt = "Vergleiche den Projektordner …"
                defer { beschaeftigt = nil }
                let anders = try await ausserhalb { !kopie || Erneuerer.veraltet(projekt) }
                if kopie && anders && uebernehmen == nil {
                    frageStand = projekt
                    return
                }
                if anders && (!kopie || uebernehmen == true) {
                    beschaeftigt = "Prüfe, ob sich die Babyphone-App bauen lässt …"
                    try await ausserhalb { try Erneuerer.uebernehmen(projekt) }
                }
                try Hintergrund.an()
                #if !TESTVERSION
                Task { if await Mitteilung.status() == .notDetermined { _ = await Mitteilung.erlauben(); await pruefen() } }
                #endif
                e = Speicher.aendern { $0.pfad = projekt.path; $0.an = true }
                pfad = projekt.path
            } else {
                try Hintergrund.aus()
                e = Speicher.aendern { $0.an = false }
            }
        } catch { fehler = error.localizedDescription }
        await pruefen()
    }

    func jetztErneuern() async {
        fehler = nil
        if !FileManager.default.fileExists(atPath: Speicher.quelle.path) { await schalten(true) }
        guard fehler == nil else { return }
        beschaeftigt = "Erneuere die App. Lass das iPhone in der Nähe …"
        _ = try? await ausserhalb { Erneuerer.lauf(jetzt: true) { _, _ in } }
        beschaeftigt = nil
        await pruefen()
    }

    func hinzufuegen(_ g: Geraet) { e = Speicher.aendern { if !$0.geraete.contains(g) { $0.geraete.append(g) } } }
    func entfernen(_ g: Geraet) { e = Speicher.aendern { $0.geraete.removeAll { $0.udid == g.udid }; $0.stand[g.udid] = nil } }
    func team(_ id: String?) { e = Speicher.aendern { $0.team = id } }

    func oeffnen(_ url: String) { if let u = URL(string: url) { NSWorkspace.shared.open(u) } }

    func xcodeOeffnen() {
        guard let x = Werkzeug.xcode?.components(separatedBy: "/Contents/").first else { return }
        NSWorkspace.shared.openApplication(at: URL(fileURLWithPath: x), configuration: .init())
    }

    func mitteilungenErlauben() {
        Task {
            if await Mitteilung.status() == .notDetermined { _ = await Mitteilung.erlauben() }
            else { oeffnen("x-apple.systempreferences:com.apple.Notifications-Settings.extension") }
            await pruefen()
        }
    }
}
