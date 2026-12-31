import SwiftUI

/// Erste Seite: alle Babyphones und was für alle gilt. Antippen öffnet die Einstellungen eines Babyphones.
struct SettingsView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dismiss) private var dismiss
    let openSetup: () -> Void

    @State private var path: [String] = []
    @State private var presenceOn = Notifier.shared.presenceOn

    var body: some View {
        @Bindable var monitor = monitor
        NavigationStack(path: $path) {
            Form {
                Section {
                    ForEach(monitor.devices, id: \.name) { device in
                        Button {
                            monitor.select(device.name, inSettings: true)
                            path = [device.name]
                        } label: {
                            HStack {
                                VStack(alignment: .leading, spacing: 2) {
                                    Text(device.title).font(.app(20, bold: true))
                                    Text(device.name).font(.app(15)).foregroundStyle(.secondary)
                                }
                                Spacer()
                                Image(systemName: "chevron.right").font(.system(size: 14, weight: .semibold)).foregroundStyle(.tertiary)
                                    .accessibilityHidden(true)
                            }
                            .contentShape(.rect)
                        }
                        .foregroundStyle(.primary)
                        .accessibilityElement(children: .combine)
                        .accessibilityHint("Öffnet die Einstellungen dieses Babyphones.")
                    }
                    Button("Babyphone hinzufügen", systemImage: "plus", action: openSetup)
                } header: {
                    settingsHead("Deine Babyphones")
                }

                Section {
                    LabeledContent("Lautstärke") {
                        Slider(value: $monitor.volume, in: 0...30) { Text("Lautstärke") }
                            .accessibilityValue("\(Int(monitor.volume / 30 * 100)) Prozent")
                    }
                } header: {
                    settingsHead("Live mithören")
                } footer: {
                    settingsFoot("Gilt für alle Babyphones auf diesem iPhone.")
                }

                Section {
                    Toggle("Hinweis beim Einstecken", isOn: Binding(
                        get: { presenceOn },
                        set: { on in
                            // Einmal abgelehnt fragt iOS nicht noch einmal
                            if on, !Notifier.shared.locationAllowed, !Notifier.shared.canAskForLocation { openAppSettings() }
                            Notifier.shared.setPresence(on)
                            presenceOn = Notifier.shared.presenceOn
                        }
                    ))
                } header: {
                    settingsHead("Mitteilungen")
                } footer: {
                    settingsFoot("Steckst du ein Babyphone in deiner Nähe ein, bekommst du eine Mitteilung. Dafür braucht iOS die Standortfreigabe. Die App speichert keinen Standort.")
                }
                // Nach der Frage von iOS und beim Zurückkommen aus den Einstellungen
                .onReceive(NotificationCenter.default.publisher(for: Notifier.locationChanged)) { _ in presenceOn = Notifier.shared.presenceOn }
            }
            .font(.app(18))
            .navigationTitle("Einstellungen")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { Button("Fertig") { dismiss() }.font(.app(18, bold: true)) }
            .navigationDestination(for: String.self) { name in
                DeviceSettingsView(name: name, openSetup: openSetup, close: { dismiss() })
            }
        }
        .tint(Color.accentColor)
    }
}

private func settingsHead(_ text: String) -> some View { Text(text).font(.app(16, bold: true)).textCase(nil) }
private func settingsFoot(_ text: String) -> some View { Text(text).font(.app(15)) }

/// Einstellungen eines Babyphones. Es ist dabei auch auf der Hauptseite ausgewählt.
private struct DeviceSettingsView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dismiss) private var dismiss
    let name: String
    let openSetup: () -> Void
    let close: () -> Void

    @State private var title = ""
    @State private var removed = false
    @FocusState private var titleFocused: Bool
    @State private var confirmRemove = false
    @State private var confirmClear = false
    @State private var showProbe = false

    var body: some View {
        Form {
            Section {
                TextField("Name", text: $title)
                    .font(.app(20, bold: true))
                    .focused($titleFocused)
                    .submitLabel(.done)
                    .onSubmit(saveTitle)
                    .onChange(of: titleFocused) { _, focused in if !focused { saveTitle() } }
                    .accessibilityLabel("Name des Babyphones")
                NavigationLink("Bild") { PictureView() }
            } header: {
                settingsHead("Name und Bild")
            }

            Section {
                NavigationLink {
                    SensitivityView()
                } label: {
                    LabeledContent("Wann soll es sich melden?", value: Sensitivity(threshold: monitor.threshold)?.rawValue ?? "Ab \(Int(monitor.threshold)) dB")
                }
                .disabled(monitor.link != .connected)
                Button("Probealarm") { showProbe = true }
            } header: {
                settingsHead("Meldungen")
            } footer: {
                if let station = monitor.shownStation {
                    settingsFoot("Das Gerät ist gerade Elternstation. Es gelten die Einstellungen von „\(station.babyTitle)“.")
                } else if monitor.link == .off { settingsFoot("Die Überwachung ist aus. Starte sie auf der Hauptseite, dann kannst du hier alles einstellen.") }
            }

            if let bluetooth = monitor.device?.bluetooth {
                Section {
                    Toggle("Melden bei gesperrtem iPhone", isOn: Binding(
                        get: { bluetooth },
                        set: { on in Task { await monitor.setBluetooth(on) } }
                    ))
                } footer: {
                    settingsFoot(monitor.viaBluetooth
                        ? "Das iPhone ist gerade über Bluetooth verbunden. Umschalten kannst du, sobald iPhone und Babyphone im selben WLAN sind."
                        : "Läuft über Bluetooth und gilt für alle iPhones, die dieses Babyphone nutzen. Das reicht weniger weit als WLAN. Wischst du die App weg, kommen keine Meldungen.")
                }
            }

            Section {
                Toggle("Rauschen ausblenden", isOn: Binding(
                    get: { monitor.gate },
                    set: { on in Task { await monitor.setGate(on) } }
                ))
                .disabled(monitor.link != .connected)
            } header: {
                settingsHead("Live mithören")
            } footer: {
                settingsFoot("„Rauschen ausblenden“ schaltet den Ton stumm, solange es im Zimmer leise ist. Hörst du trotzdem Rauschen, tippe oben unter „Wann soll es sich melden?“ auf „An das Zimmer anpassen“.")
            }

            Section {
                if monitor.link == .connected, !monitor.viaBluetooth {
                    NavigationLink("Gespeicherte WLANs") { WifiListView() }
                }
                // Bleibt stehen, sonst ginge die Seite zu, wenn das Babyphone nach dem Speichern neu startet
                NavigationLink("Von unterwegs (WireGuard)") { WireGuardView() }
                if monitor.device?.bluetooth == true {
                    NavigationLink("Bluetooth-Reichweite testen") { RangeView() }
                        .disabled(monitor.link == .off)
                }
                Button("WLAN neu einrichten", action: openSetup)
            } header: {
                settingsHead("Verbindung")
            } footer: {
                settingsFoot("Das Babyphone merkt sich bis zu 6 WLANs und nimmt von selbst das richtige.")
            }

            Section {
                Button("Verlauf löschen", role: .destructive) { confirmClear = true }
                    .confirmationDialog("Verlauf von „\(monitor.device?.title ?? "Babyphone")“ löschen?", isPresented: $confirmClear, titleVisibility: .visible) {
                        Button("Löschen", role: .destructive) { monitor.clearHistory() }
                    }
                Button("Babyphone entfernen", role: .destructive) { confirmRemove = true }
                    .confirmationDialog("„\(monitor.device?.title ?? "Babyphone")“ von diesem iPhone entfernen?", isPresented: $confirmRemove, titleVisibility: .visible) {
                        Button("Entfernen", role: .destructive) {
                            removed = true
                            monitor.removeDevice()
                            dismiss()
                        }
                    }
            } footer: {
                settingsFoot("Kennung: \(name)")
            }
        }
        .font(.app(18))
        .navigationTitle(monitor.devices.first { $0.name == name }?.title ?? "Babyphone")
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            Button("Fertig") {
                saveTitle()
                close()
            }
            .font(.app(18, bold: true))
        }
        .sheet(isPresented: $showProbe) {
            ProbePage(skip: "Schließen") { showProbe = false }.environment(\.colorScheme, .dark)
        }
        .onAppear {
            guard title.isEmpty else { return }
            title = monitor.device?.title ?? ""
        }
        .onDisappear(perform: saveTitle)
    }

    /// Beim Bestätigen, Verlassen des Feldes und Schließen
    private func saveTitle() {
        guard !removed else { return }
        monitor.rename(name, to: title)
        title = monitor.devices.first { $0.name == name }?.title ?? title
    }
}

/// Wann es sich melden soll. Zeigt, was das für die letzte Nacht geheißen hätte.
struct SensitivityView: View {
    @Environment(Monitor.self) private var monitor
    @State private var slider = 60.0
    @State private var measuring = false

    var body: some View {
        Page(sky: .night) { Color.clear } content: {
            Headline(title: "Wann soll es sich melden?", size: 40)
            VStack(spacing: 10) {
                ForEach(Sensitivity.allCases) { choice in
                    ChoiceRow(title: choice.rawValue, detail: "ab \(Int(choice.threshold)) dB", isOn: Sensitivity(threshold: monitor.threshold) == choice) {
                        slider = choice.threshold
                        monitor.setThreshold(choice.threshold)
                    }
                }
            }
            if let count = monitor.night?.alerts(above: slider) {
                Text(count == 0 ? "In den letzten 24 Stunden wäre das keine Meldung gewesen."
                    : count == 1 ? "In den letzten 24 Stunden wäre das eine Meldung gewesen."
                    : "In den letzten 24 Stunden wären das etwa \(count) Meldungen gewesen.")
                    .font(.app(19, bold: true))
            }
            VStack(alignment: .leading, spacing: 6) {
                Text("Genauer: ab \(Int(slider)) dB").font(.app(18, bold: true)).accessibilityHidden(true)
                Slider(value: $slider, in: 35...100, step: 1) { Text("Melden ab") } onEditingChanged: { editing in
                    if !editing { monitor.setThreshold(slider) }
                }
                .tint(.butter)
                .accessibilityValue("\(Int(slider)) Dezibel")
                .frame(minHeight: 44)
                if slider >= 90 {
                    Label("Damit meldet es fast nie. Selbst lautes Weinen kann darunter bleiben.", systemImage: "exclamationmark.triangle.fill")
                        .font(.app(17, bold: true))
                        .fixedSize(horizontal: false, vertical: true)
                }
                Text("Gerade ist es \(Int(monitor.level.rounded())) dB laut. Die Werte sind ungefähr: Flüstern hat etwa 30 Dezibel (dB), Reden 60. Die Einstellung gilt für alle iPhones, die dieses Babyphone nutzen.")
                    .font(.app(16))
            }
            if let problem = monitor.problem { Text(problem).font(.app(17, bold: true)) }
        } actions: {
            Button(measuring ? "Bitte 10 Sekunden leise sein …" : "An das Zimmer anpassen") {
                measuring = true
                Task {
                    await monitor.measureQuiet()
                    try? await Task.sleep(for: .seconds(12))
                    measuring = false
                    slider = monitor.threshold
                }
            }
            .buttonStyle(BigButtonStyle(fill: .white.opacity(0.16), ink: .white))
            .disabled(measuring)
        }
        .toolbarBackground(.hidden, for: .navigationBar)
        .toolbarColorScheme(.dark, for: .navigationBar)
        .onAppear { slider = monitor.threshold }
    }
}

struct WifiListView: View {
    @Environment(Monitor.self) private var monitor
    @State private var list: WifiList?
    @State private var problem: String?
    @State private var ssid = ""
    @State private var password = ""
    @FocusState private var passwordFocused: Bool
    @FocusState private var nameFocused: Bool
    /// Name von Hand statt aus der Liste, für ein WLAN an einem anderen Ort
    @State private var manual = false
    @State private var scanning = false
    @State private var scanned = false

    /// Zuletzt gesehen, aber noch nicht gespeichert. Jeder Name nur einmal, auch wenn mehrere Router gleich heißen.
    private var nearby: [String] {
        var seen = Set(list?.networks ?? [])
        // Mit Ersatzzeichen käme beim Babyphone ein falscher Name an
        return (list?.found ?? []).filter { !$0.isEmpty && !$0.contains("\u{FFFD}") && seen.insert($0).inserted }
    }

    var body: some View {
        ScrollViewReader { page in
            // Erst wenn die Tastatur steht, sonst verdeckt sie „Einsetzen“ und „Hinzufügen“. Eine feste Wartezeit reicht nicht immer.
            form.onReceive(NotificationCenter.default.publisher(for: UIResponder.keyboardDidShowNotification)) { _ in
                Task {
                    try? await Task.sleep(for: .milliseconds(100))
                    withAnimation { page.scrollTo("add", anchor: .bottom) }
                }
            }
            .onChange(of: problem) { _, new in
                guard let new else { return }
                // Die Meldung steht ganz unten und läge sonst hinter der Tastatur
                UIApplication.shared.sendAction(#selector(UIResponder.resignFirstResponder), to: nil, from: nil, for: nil)
                AccessibilityNotification.Announcement(new).post()
                Task {
                    try? await Task.sleep(for: .milliseconds(450))
                    withAnimation { page.scrollTo("problem", anchor: .bottom) }
                }
            }
        }
    }

    private var form: some View {
        Form {
            Section {
                if let list {
                    ForEach(list.networks, id: \.self) { name in
                        HStack {
                            Text(name)
                            Spacer()
                            if name == list.current { Text("verbunden").foregroundStyle(.secondary) }
                        }
                        // Das WLAN, in dem es gerade hängt, nicht aus Versehen löschen
                        .deleteDisabled(name == list.current)
                    }
                    .onDelete { rows in
                        let names = rows.map { list.networks[$0] }
                        run { for n in names { try await monitor.removeWifi(n) } }
                    }
                } else if problem == nil {
                    ProgressView()
                }
            }
            Section {
                if list?.scan != nil {
                    Button(action: scan) {
                        HStack {
                            Label("WLANs scannen", systemImage: "wifi")
                            Spacer()
                            if scanning { ProgressView() }
                        }
                    }
                    .disabled(scanning)
                }
                if scanning { Text("Das Babyphone sucht. Das dauert ein paar Sekunden, der Ton kann dabei kurz stocken.").font(.app(16)) }
                ForEach(nearby, id: \.self) { name in
                    Button {
                        manual = false
                        ssid = name
                        password = ""
                        passwordFocused = true
                    } label: {
                        HStack {
                            Text(name)
                            Spacer()
                            if !manual, name == ssid { Image(systemName: "checkmark").fontWeight(.bold) }
                        }
                        .contentShape(.rect)
                    }
                    .foregroundStyle(.primary)
                    .accessibilityAddTraits(!manual && name == ssid ? .isSelected : [])
                }
                if scanned, !scanning, nearby.isEmpty { Text("Kein weiteres WLAN gefunden.") }
                Button {
                    manual = true
                    ssid = ""
                    password = ""
                    nameFocused = true
                } label: {
                    Label("Namen selbst eingeben", systemImage: "keyboard")
                }
            } header: {
                Text("Weiteres WLAN")
            } footer: {
                if let list, list.scan == nil {
                    Text("Scannen kann dieses Babyphone erst mit neuerer Firmware. Gib den Namen des WLANs selbst ein. Es kann nur WLANs mit 2,4 GHz.")
                } else {
                    Text("Scannen zeigt, was das Babyphone dort empfängt, wo es gerade steht. Für einen anderen Ort, zum Beispiel bei den Großeltern, gib den Namen selbst ein. Das Babyphone kann nur WLANs mit 2,4 GHz.")
                }
            }
            if manual || !ssid.isEmpty { addSection }
            if let problem { Text(problem).foregroundStyle(.red).id("problem") }
        }
        .font(.app(18))
        .navigationTitle("WLANs")
        .task { await reload() }
    }

    private var addSection: some View {
        Section {
            if manual {
                TextField("Name des WLANs", text: $ssid)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .focused($nameFocused)
                    .submitLabel(.next)
                    .onSubmit { passwordFocused = true }
            }
            SecureField("Passwort", text: $password)
                .textContentType(.password)
                .focused($passwordFocused)
            PastePassword(password: $password)
                .font(.app(16))
            Button("WLAN hinzufügen") {
                // Ab Firmware 4.5.0 lehnt das Babyphone ein anderes Passwort für das gerade benutzte WLAN ab
                run(rejected: ssid == list?.current
                    ? "Das Babyphone ist gerade mit diesem WLAN verbunden, das gespeicherte Passwort stimmt also. Es wurde nichts geändert."
                    : "Das Babyphone hat das WLAN nicht angenommen. Prüfe Name und Passwort.") {
                    try await monitor.addWifi(ssid, password: password)
                    ssid = ""
                    password = ""
                    manual = false
                }
            }
            .disabled(ssid.isEmpty || (!password.isEmpty && password.count < 8))
            .id("add")
        } header: {
            Text(manual ? "WLAN eingeben" : "Passwort für „\(ssid)“").textCase(nil)
        } footer: {
            if manual { Text("Achte auf die genaue Schreibweise. Gibt es das WLAN zweimal, nimm das ohne „5G“ oder „5 GHz“ im Namen.") }
        }
    }

    /// Lässt das Babyphone suchen und wartet auf das Ergebnis
    private func scan() {
        scanning = true
        problem = nil
        Task {
            defer { scanning = false }
            do {
                let before = list?.scan ?? 0
                try await monitor.scanWifi()
                for _ in 0..<15 {
                    try await Task.sleep(for: .seconds(1))
                    // Beim Suchen kann eine Antwort ausbleiben
                    guard let now = try? await monitor.wifiList() else { continue }
                    list = now
                    if now.scan ?? 0 != before {
                        scanned = true
                        let count = nearby.count
                        AccessibilityNotification.Announcement(count == 0 ? "Kein weiteres WLAN gefunden" : count == 1 ? "1 WLAN gefunden" : "\(count) WLANs gefunden").post()
                        return
                    }
                }
                problem = "Die Suche hat nicht geklappt. Versuche es noch einmal oder gib den Namen selbst ein."
            } catch {
                problem = "Die Suche hat nicht geklappt. \(userText(error))"
            }
        }
    }

    private func reload() async {
        do { list = try await monitor.wifiList() } catch { problem = userText(error) }
    }

    private func run(rejected: String? = nil, _ work: @escaping () async throws -> Void) {
        Task {
            do {
                problem = nil
                try await work()
                try? await Task.sleep(for: .milliseconds(400))
            } catch LinkError.http(400) where rejected != nil {
                problem = rejected
            } catch {
                problem = "Nicht gespeichert. \(userText(error))"
            }
            await reload()
        }
    }
}
