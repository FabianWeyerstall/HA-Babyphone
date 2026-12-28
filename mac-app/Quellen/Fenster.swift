import ServiceManagement
import SwiftUI

struct Fenster: View {
    @Bindable var m: Modell
    @State private var frage = false

    var body: some View {
        Form {
            if Hintergrund.amFalschenOrt {
                Label("Ziehe diese App zuerst in den Ordner Programme und öffne sie dort noch einmal.", systemImage: "exclamationmark.triangle.fill").foregroundStyle(.orange)
            }
            Section {
                Toggle(isOn: Binding(get: { m.e.an }, set: { an in Task { await m.schalten(an) } })) {
                    Text("Babyphone-App automatisch erneuern").font(.headline)
                    Text(m.e.an ? "Nächste Prüfung: \(Regeln.naechstePruefung(nach: Date()).formatted(date: .abbreviated, time: .shortened))" : "Ausgeschaltet. Die App läuft 7 Tage nach dem letzten Erneuern ab.")
                }
                .disabled(m.beschaeftigt != nil || (!m.e.an && (m.projekt == nil || m.xcode != .ok)))
                HStack {
                    TextField("Projektordner", text: $m.pfad, prompt: Text("Ordner babyphone-esp32")).onSubmit { m.pfadGeaendert() }
                    Button("Auswählen …") { m.ordnerWaehlen() }
                }
                .disabled(m.beschaeftigt != nil)
                if !m.pfad.isEmpty && m.projekt == nil {
                    Text("In diesem Ordner liegt kein Babyphone-Projekt.").foregroundStyle(.red)
                }
                if m.veraltet && m.beschaeftigt == nil {
                    HStack {
                        Text("Im Projektordner liegt ein anderer Stand der App. Erneuert wird weiter mit dem bisherigen.")
                        Spacer()
                        Button("Übernehmen") { Task { await m.schalten(true, uebernehmen: true) } }
                    }
                }
                if let b = m.beschaeftigt { HStack { ProgressView().controlSize(.small); Text(b) } }
                if let f = m.fehler { Label(f, systemImage: "exclamationmark.triangle.fill").foregroundStyle(.red) }
            }

            Section("iPhones") {
                ForEach(m.e.geraete) { g in
                    HStack {
                        VStack(alignment: .leading) {
                            Text(g.name)
                            Text(gueltig(g)).font(.callout).foregroundStyle((m.e.restTage(g.udid) ?? 9) < Regeln.dringendAb ? .red : .secondary)
                        }
                        Spacer()
                        Button("Entfernen") { m.entfernen(g) }
                    }
                }
                ForEach(m.weitere, id: \.geraet.udid) { t in
                    HStack {
                        VStack(alignment: .leading) {
                            Text(t.geraet.name)
                            Text(t.bereit ? "Bereit" : "Entwicklermodus fehlt oder noch nicht gekoppelt").font(.callout).foregroundStyle(.secondary)
                        }
                        Spacer()
                        Button("Hinzufügen") { m.hinzufuegen(t.geraet) }
                    }
                }
                if m.e.geraete.isEmpty && m.weitere.isEmpty {
                    Text("Schließe dein iPhone einmal per Kabel an, entsperre es und tippe auf „Vertrauen“.").foregroundStyle(.secondary)
                }
            }

            Section("Einrichtung") {
                punkt(m.xcode, "Xcode ist installiert", "Kostenlos im App Store, der Download ist groß.", "App Store") { m.oeffnen("macappstore://apps.apple.com/app/id497799835") }
                punkt(m.start, "Xcode ist startbereit", "Xcode einmal öffnen, Lizenz bestätigen und warten, bis es fertig geladen hat.", "Xcode öffnen") { m.xcodeOeffnen() }
                punkt(m.ios, "iOS ist in Xcode geladen", "In Xcode unter Settings > Components die iOS-Plattform laden.", "Xcode öffnen") { m.xcodeOeffnen() }
                punkt(m.konto, "Apple-Account ist in Xcode angemeldet", "In Xcode unter Settings > Accounts mit demselben Apple-Account anmelden wie bisher.", "Xcode öffnen") { m.xcodeOeffnen() }
                if m.teams.count > 1 {
                    Picker("Team", selection: Binding(get: { m.e.team }, set: { m.team($0) })) {
                        ForEach(m.teams) { Text($0.name).tag(Optional($0.id)) }
                    }
                }
                punkt(m.iphone, "iPhone ist gekoppelt, Entwicklermodus ist an", "iPhone per Kabel anschließen und vertrauen. Dann am iPhone: Einstellungen > Datenschutz & Sicherheit > Entwicklermodus.", nil) {}
                punkt(m.ordner, "Zugriff auf den Projektordner", "Wähle oben den Ordner und bestätige die Frage von macOS.", "Freigaben öffnen") { m.oeffnen("x-apple.systempreferences:com.apple.preference.security?Privacy_FilesAndFolders") }
                punkt(m.mitteilungen, "Mitteilungen sind erlaubt", "Damit der Mac Bescheid sagt, wenn das Erneuern nicht klappt.", "Erlauben") { m.mitteilungenErlauben() }
                punkt(m.hintergrund, "Hintergrundlauf ist aktiv", Hintergrund.brauchtFreigabe ? "Schalte Babyphone-Erneuerer unter den Anmeldeobjekten ein." : "Wird mit dem Schalter oben eingerichtet.",
                      Hintergrund.brauchtFreigabe ? "Anmeldeobjekte" : nil) { SMAppService.openSystemSettingsLoginItems() }
            }

            Section("Letzter Lauf") {
                if let wann = m.e.letzterLauf {
                    VStack(alignment: .leading) {
                        Text(wann.formatted(date: .abbreviated, time: .shortened))
                        Text(m.e.letztesErgebnis ?? "").foregroundStyle(.secondary).textSelection(.enabled)
                    }
                } else { Text("Noch keiner").foregroundStyle(.secondary) }
                HStack {
                    Button("Jetzt erneuern …") { frage = true }.disabled(m.beschaeftigt != nil || m.e.geraete.isEmpty || m.projekt == nil)
                    Button("Protokoll anzeigen") { NSWorkspace.shared.open(Speicher.protokoll) }.disabled(!FileManager.default.fileExists(atPath: Speicher.protokoll.path))
                }
            }
        }
        .formStyle(.grouped)
        .frame(minWidth: 560, idealWidth: 600, minHeight: 480, idealHeight: 900)
        .task { while !Task.isCancelled { await m.pruefen(); try? await Task.sleep(for: .seconds(20)) } }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in Task { await m.pruefen() } }
        .alert("Im Projektordner liegt ein anderer Stand der App", isPresented: Binding(get: { m.frageStand != nil }, set: { if !$0 { m.frageStand = nil } })) {
            Button("Beim bisherigen bleiben") { Task { await m.schalten(true, uebernehmen: false) } }.keyboardShortcut(.defaultAction)
            Button("Neuen Stand übernehmen") { Task { await m.schalten(true, uebernehmen: true) } }
        } message: { Text("Womit soll die App auf dem iPhone künftig erneuert werden? Auf dem iPhone ändert sich erst beim nächsten Erneuern etwas. Den neuen Stand kannst du auch später übernehmen.") }
        .confirmationDialog("Jetzt erneuern?", isPresented: $frage) {
            Button("Erneuern") { Task { await m.jetztErneuern() } }
            Button("Abbrechen", role: .cancel) {}
        } message: { Text("Die Babyphone-App auf dem iPhone wird dabei beendet und überwacht nicht mehr. Öffne sie danach wieder.") }
    }

    private func gueltig(_ g: Geraet) -> String {
        guard let bis = m.e.stand[g.udid]?.giltBis, let rest = m.e.restTage(g.udid) else { return "Gültigkeit unbekannt, wird beim nächsten Lauf erneuert" }
        return rest <= 0 ? "Abgelaufen" : "Gültig bis \(bis.formatted(date: .abbreviated, time: .shortened)). \(Regeln.restText(rest))"
    }

    @ViewBuilder
    private func punkt(_ z: Modell.Zustand, _ titel: String, _ hilfe: String, _ knopf: String?, _ tun: @escaping () -> Void) -> some View {
        HStack {
            switch z {
            case .ok: Image(systemName: "checkmark.circle.fill").foregroundStyle(.green).accessibilityLabel("Erledigt")
            case .offen: Image(systemName: "circle").foregroundStyle(.orange).accessibilityLabel("Offen")
            case .prueft: ProgressView().controlSize(.mini).accessibilityLabel("Wird geprüft")
            }
            VStack(alignment: .leading) {
                Text(titel)
                if z == .offen { Text(hilfe).font(.callout).foregroundStyle(.secondary) }
            }
            Spacer()
            if z == .offen, let knopf { Button(knopf, action: tun) }
        }
    }
}
