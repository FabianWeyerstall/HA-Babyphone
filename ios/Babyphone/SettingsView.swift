import SwiftUI

struct SettingsView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dismiss) private var dismiss
    let openSetup: () -> Void

    @State private var title = ""
    @State private var name: String?
    @FocusState private var titleFocused: Bool
    @State private var confirmRemove = false
    @State private var confirmClear = false
    @State private var showProbe = false
    @State private var locationAllowed = Notifier.shared.locationAllowed

    var body: some View {
        @Bindable var monitor = monitor
        NavigationStack {
            Form {
                Section {
                    TextField("Name", text: $title)
                        .font(.app(20, bold: true))
                        .focused($titleFocused)
                        .submitLabel(.done)
                        .onSubmit(saveTitle)
                        .onChange(of: titleFocused) { _, focused in if !focused { saveTitle() } }
                        .accessibilityLabel("Name des Babyphones")
                } header: {
                    head("Name")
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
                    head("Meldungen")
                } footer: {
                    if monitor.link == .off { foot("Die Überwachung ist aus. Starte sie auf der Hauptseite, dann kannst du hier alles einstellen.") }
                }

                if let bluetooth = monitor.device?.bluetooth {
                    Section {
                        Toggle("Melden bei gesperrtem iPhone", isOn: Binding(
                            get: { bluetooth },
                            set: { on in Task { await monitor.setBluetooth(on) } }
                        ))
                        .disabled(monitor.link != .connected || monitor.viaBluetooth)
                    } footer: {
                        foot(monitor.viaBluetooth
                            ? "Das iPhone ist gerade über Bluetooth verbunden. Umschalten kannst du, sobald iPhone und Babyphone im selben WLAN sind."
                            : "Läuft über Bluetooth und gilt für alle iPhones, die dieses Babyphone nutzen. Das reicht weniger weit als WLAN. Wischst du die App weg, kommen keine Meldungen.")
                    }
                }

                Section {
                    LabeledContent("Lautstärke") {
                        Slider(value: $monitor.volume, in: 0...30) { Text("Lautstärke") }
                            .accessibilityValue("\(Int(monitor.volume / 30 * 100)) Prozent")
                    }
                    Toggle("Rauschen ausblenden", isOn: Binding(
                        get: { monitor.gate },
                        set: { on in Task { await monitor.setGate(on) } }
                    ))
                    .disabled(monitor.link != .connected)
                } header: {
                    head("Mithören")
                } footer: {
                    foot("„Rauschen ausblenden“ schaltet den Ton stumm, solange es im Zimmer leise ist.")
                }

                Section {
                    if monitor.link == .connected, !monitor.viaBluetooth {
                        NavigationLink("Gespeicherte WLANs") { WifiListView() }
                    }
                    if monitor.device?.bluetooth == true {
                        NavigationLink("Bluetooth-Reichweite testen") { RangeView() }
                            .disabled(monitor.link == .off)
                    }
                    Button("WLAN einrichten oder Babyphone hinzufügen", action: openSetup)
                } header: {
                    head("Verbindung")
                } footer: {
                    foot("Das Babyphone merkt sich bis zu 6 WLANs und nimmt von selbst das richtige.")
                }

                Section {
                    if locationAllowed {
                        LabeledContent("Hinweis beim Einstecken", value: "Ein")
                    } else {
                        Button("Hinweis beim Einstecken erlauben") {
                            if Notifier.shared.canAskForLocation { Notifier.shared.requestLocationPermission() } else { openAppSettings() }
                        }
                    }
                } footer: {
                    foot("Steckst du ein Babyphone in deiner Nähe ein, bekommst du eine Mitteilung. Dafür braucht iOS die Standortfreigabe. Die App speichert keinen Standort.")
                }
                // Nach der Frage von iOS und beim Zurückkommen aus den Einstellungen
                .onReceive(NotificationCenter.default.publisher(for: Notifier.locationChanged)) { _ in locationAllowed = Notifier.shared.locationAllowed }

                Section {
                    Button("Verlauf löschen", role: .destructive) { confirmClear = true }
                        .confirmationDialog("Verlauf von „\(monitor.device?.title ?? "Babyphone")“ löschen?", isPresented: $confirmClear, titleVisibility: .visible) {
                            Button("Löschen", role: .destructive) { monitor.clearHistory() }
                        }
                    Button("Babyphone entfernen", role: .destructive) { confirmRemove = true }
                        .confirmationDialog("„\(monitor.device?.title ?? "Babyphone")“ von diesem iPhone entfernen?", isPresented: $confirmRemove, titleVisibility: .visible) {
                            Button("Entfernen", role: .destructive) {
                                name = nil
                                monitor.removeDevice()
                                dismiss()
                            }
                        }
                } footer: {
                    if let device = monitor.device { foot("Kennung: \(device.name)") }
                }
            }
            .font(.app(18))
            .navigationTitle("Einstellungen")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                Button("Fertig") {
                    saveTitle()
                    dismiss()
                }
                .font(.app(18, bold: true))
            }
        }
        .tint(Color.accentColor)
        .sheet(isPresented: $showProbe) {
            ProbePage(skip: "Schließen") { showProbe = false }.environment(\.colorScheme, .dark)
        }
        .onAppear {
            guard name == nil else { return }
            name = monitor.device?.name
            title = monitor.device?.title ?? ""
        }
        .onDisappear(perform: saveTitle)
    }

    private func head(_ text: String) -> some View { Text(text).font(.app(16, bold: true)).textCase(nil) }
    private func foot(_ text: String) -> some View { Text(text).font(.app(15)) }

    /// Beim Bestätigen, Verlassen des Feldes und Schließen
    private func saveTitle() {
        guard let name else { return }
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
                Slider(value: $slider, in: 35...85, step: 1) { Text("Melden ab") } onEditingChanged: { editing in
                    if !editing { monitor.setThreshold(slider) }
                }
                .tint(.butter)
                .accessibilityValue("\(Int(slider)) Dezibel")
                .frame(minHeight: 44)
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

    /// Beim letzten Verbinden gesehen, aber noch nicht gespeichert. Jeder Name nur einmal, auch wenn mehrere Router gleich heißen.
    private var nearby: [String] {
        var seen = Set(list?.networks ?? [])
        // Mit Ersatzzeichen käme beim Babyphone ein falscher Name an
        return (list?.found ?? []).filter { !$0.isEmpty && !$0.contains("\u{FFFD}") && seen.insert($0).inserted }
    }

    var body: some View {
        ScrollViewReader { page in
            form.onChange(of: passwordFocused) { _, focused in
                guard focused else { return }
                // Erst wenn die Tastatur steht, sonst verdeckt sie „Einsetzen“ und „Hinzufügen“
                Task {
                    try? await Task.sleep(for: .milliseconds(450))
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
            if !nearby.isEmpty {
                Section {
                    ForEach(nearby, id: \.self) { name in
                        Button {
                            ssid = name
                            password = ""
                            passwordFocused = true
                        } label: {
                            HStack {
                                Text(name)
                                Spacer()
                                if name == ssid { Image(systemName: "checkmark").fontWeight(.bold) }
                            }
                            .contentShape(.rect)
                        }
                        .accessibilityAddTraits(name == ssid ? .isSelected : [])
                    }
                } header: {
                    Text("WLANs in der Nähe des Babyphones")
                }
            }
            Section {
                TextField("Name des WLANs", text: $ssid)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                SecureField("Passwort", text: $password)
                    .textContentType(.password)
                    .focused($passwordFocused)
                PastePassword(password: $password)
                Button("WLAN hinzufügen") {
                    // Ab Firmware 4.5.0 lehnt das Babyphone ein anderes Passwort für das gerade benutzte WLAN ab
                    run(rejected: ssid == list?.current
                        ? "Das Babyphone ist gerade mit diesem WLAN verbunden, das gespeicherte Passwort stimmt also. Es wurde nichts geändert."
                        : "Das Babyphone hat das WLAN nicht angenommen. Prüfe Name und Passwort.") {
                        try await monitor.addWifi(ssid, password: password)
                        ssid = ""
                        password = ""
                    }
                }
                .disabled(ssid.isEmpty || (!password.isEmpty && password.count < 8))
                .id("add")
            } header: {
                Text("Weiteres WLAN")
            } footer: {
                VStack(alignment: .leading, spacing: 8) {
                    Text(PastePassword.hint)
                    Text("Zum Beispiel das WLAN bei den Großeltern. Achte auf die genaue Schreibweise. Das Babyphone kann nur WLANs mit 2,4 GHz. Gibt es dein WLAN zweimal, nimm das ohne „5G“ oder „5 GHz“ im Namen.")
                }
            }
            if let problem { Text(problem).foregroundStyle(.red).id("problem") }
        }
        .font(.app(18))
        .navigationTitle("WLANs")
        .task { await reload() }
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
