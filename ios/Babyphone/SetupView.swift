import SwiftUI

/// Einrichtung per Bluetooth: finden, koppeln, WLAN wählen, ausprobieren. Dient auch für ein neues WLAN an einem anderen Ort.
/// Jede Seite stellt genau eine Frage.
struct SetupView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dismiss) private var dismiss
    @Environment(\.dynamicTypeSize) private var typeSize

    private enum Step: String { case plug, search, pairing, button, closed, wifi, password, connecting, naming, test, done }
    @State private var step: Step
    @State private var manual = false
    @State private var ssid = ""
    @State private var password = ""
    @State private var message: String?
    @State private var name = ""
    @State private var newName: String?
    @State private var title = ""
    @State private var isParent = false
    @State private var withoutWifi = false
    @State private var unlocking = false
    /// Zuletzt ging der gespeicherte Schlüssel hinaus, nicht die Bitte ums Koppeln
    @State private var askedWithKey = false
    /// Nach einem Druck auf OK noch einmal ums Koppeln gebeten
    @State private var askedAfterPress = false
    /// Das Babyphone hat das Koppeln bestätigt, es fehlt nur noch der Rest der Einrichtung
    @State private var isPaired = false
    /// Schon gekoppelt: Dann geht es hier um ein neues WLAN, auch wenn es gerade in einem ist
    @State private var wantsNewWifi = false
    /// Wohin es geht, sobald das Babyphone Bluetooth dauerhaft erlaubt hat
    @State private var afterLive: Step = .wifi
    @State private var searchedFor = 0
    @FocusState private var fieldFocused: Bool
    @State private var showPassword = false

    private var ble: BluetoothLink { monitor.bluetooth }

    init(isFirst: Bool) {
        _step = State(initialValue: isFirst ? .search : .plug)
    }

    var body: some View {
        content
            .id(step)
            // Bei sehr großer Schrift bekommt das Kreuz eine eigene Zeile, sonst stößt die Überschrift daran
            .safeAreaInset(edge: .top, spacing: 0) {
                if typeSize.isAccessibilitySize { closeButton.frame(maxWidth: .infinity, alignment: .trailing) }
            }
            .overlay(alignment: .topTrailing) {
                if !typeSize.isAccessibilitySize { closeButton }
            }
            .environment(\.colorScheme, .dark)
            .task { await run() }
            .onDisappear { ble.disconnect() }
            .onChange(of: ble.isReady) { _, ready in
                if ready, step == .pairing { ble.pair() }
            }
            .onChange(of: ble.status) { _, status in
                if let status { handle(status) }
            }
            .onChange(of: ble.problem) { _, problem in
                guard let problem, [.pairing, .button, .wifi, .password, .connecting].contains(step) else { return }
                message = step == .button && ble.power == .poweredOn
                    ? "Die Verbindung ist abgerissen, bevor auf OK gedrückt wurde. Versuche es noch einmal." : problem
                step = .search
            }
    }

    @ViewBuilder private var closeButton: some View {
        // Der Probealarm hat mit „Überspringen“ und „Weiter“ schon seinen Ausgang, und auf Orange wäre das Kreuz kaum zu sehen
        if step != .done, step != .test {
            RoundButton(name: "Abbrechen", symbol: "xmark", ink: step == .plug ? .ink : .white) { finish() }
                .padding(.trailing, 20)
                .padding(.top, 6)
        }
    }

    @ViewBuilder private var content: some View {
        switch step {
        case .plug: PlugPage(title: "Ist das Babyphone eingesteckt?", action: "Ja, es steckt", isInSetup: true) { step = .search }
        case .search: search
        case .pairing: waiting("Verbinde …", "Lass das iPhone kurz neben dem Babyphone liegen.")
        case .button: pressButton
        case .closed: tooLate
        case .wifi: wifi
        case .password: passwordPage
        case .connecting: waiting(withoutWifi ? "Gleich fertig …" : "Es geht ins WLAN …", withoutWifi ? nil : "Das Babyphone meldet sich bei „\(ssid)“ an. Das dauert bis zu einer halben Minute.")
        case .naming: naming
        case .test: ProbePage(skip: "Überspringen") { step = .done }
        case .done: done
        }
    }

    private func run() async {
        #if DEBUG
        // Der Simulator hat kein Bluetooth: -simFound 1 zeigt Geräte, -simStep wifi springt auf eine Seite
        let d = UserDefaults.standard
        if let sim = d.string(forKey: "simStep").flatMap(Step.init(rawValue:)) {
            name = monitor.device?.name ?? "babyphone-simulator"
            ssid = "Zuhause"
            ble.simulateFound(max(0, d.integer(forKey: "simFound")))
            step = sim
            if sim == .search { while !Task.isCancelled { try? await Task.sleep(for: .seconds(1)); searchedFor += 1 } }
            return
        }
        #endif
        ble.start()
        ble.scan(fast: true)
        var waited = 0, tick = 0
        while !Task.isCancelled {
            try? await Task.sleep(for: .seconds(1))
            tick += 1
            if step == .search {
                searchedFor += 1
                ble.dropStale()
            }
            if step != .pairing { waited = 0 }
            // Falls eine Bluetooth-Benachrichtigung verloren geht. Die WLAN-Liste wächst, solange die Auswahl offen ist.
            guard tick % 4 == 0 else { continue }
            if step == .wifi { ble.refreshNetworks() }
            if [.wifi, .connecting, .pairing, .button].contains(step) { ble.refreshStatus() }
            waited = step == .pairing && ble.isReady ? waited + 1 : 0
            if waited >= 2, ble.needsButton, !isPaired {
                waited = 0
                waitForButton()
            }
            if waited > 4 { back("Das Babyphone antwortet nicht. Versuche es noch einmal.") }
        }
    }

    private func back(_ text: String) {
        message = text
        ble.disconnect()
        step = .search
    }

    // MARK: Finden

    /// Das nächste zuerst
    private var found: [BluetoothLink.Found] { ble.found.sorted { $0.strength > $1.strength } }

    @ViewBuilder private var search: some View {
        if ble.isDenied {
            Page(sky: .hill) { hills } content: {
                Headline(title: "Bluetooth ist nicht erlaubt", text: "Damit findet das iPhone dein Babyphone. Schalte in den Einstellungen „Bluetooth“ für diese App ein.")
            } actions: {
                Button("Einstellungen öffnen") { openAppSettings() }.buttonStyle(BigButtonStyle())
            }
        } else if ble.power == .poweredOff {
            Page(sky: .hill) { hills } content: {
                Headline(title: "Schalte Bluetooth ein", text: "Wische oben rechts nach unten und tippe auf das Bluetooth-Zeichen. Danach geht es hier von selbst weiter.")
            } actions: { EmptyView() }
        } else if found.isEmpty || searchedFor < 3 {
            Page(sky: .hill) { hills } content: {
                Headline(title: "Suche dein Babyphone …", text: "Halte das iPhone in die Nähe.")
                ProgressView().controlSize(.large).tint(.white)
                if let message { note(message) }
                if searchedFor > 15 {
                    note("Noch nichts gefunden. Zieh das Babyphone kurz ab, steck es wieder ein und warte einen Moment.")
                }
            } actions: { EmptyView() }
        } else if found.count == 1, let only = found.first {
            Page(sky: .hill) { hills } content: {
                Headline(title: "Babyphone gefunden", text: known(only.name).map { "Es ist „\($0)“, schon mit diesem iPhone gekoppelt. Tippe auf Verbinden, um sein WLAN zu ändern." }
                    ?? "Es ist neu. Tippe auf Verbinden, die App führt dich durch den Rest.")
                Text("Kennung: \(Self.mark(only.name))").font(.app(20, bold: true))
                if let message { note(message) }
                DeviceDrawing().frame(width: 190, height: 190).frame(maxWidth: .infinity).accessibilityHidden(true)
            } actions: {
                Button("Verbinden") { connect(only) }.buttonStyle(BigButtonStyle())
            }
        } else {
            Page(sky: .hill) { hills } content: {
                Headline(title: "Welches ist deins?", text: "Es sind mehrere in der Nähe. Halte das iPhone direkt neben deins, dann steht es oben.", size: 40)
                    .padding(.trailing, 50)
                if let message { note(message) }
                VStack(spacing: 10) {
                    ForEach(found) { item in
                        ChoiceRow(title: known(item.name) ?? "Neu: \(Self.mark(item.name))",
                                  detail: item.id == found.first?.id ? "Am nächsten" : known(item.name) == nil ? nil : Self.mark(item.name), isOn: false) { connect(item) }
                    }
                }
            } actions: { EmptyView() }
        }
    }

    private var hills: some View { Hills(back: Color(rgb: 0x2F3987), front: .night) }

    private func note(_ text: String) -> some View {
        Text(text)
            .font(.app(17, bold: true))
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(16)
            .background(.white.opacity(0.16), in: .rect(cornerRadius: 20))
    }

    /// Das Ende des Gerätenamens, z. B. "a1b2c3". Displays zeigen es beim Koppeln an, und es steht in den Einstellungen.
    private static func mark(_ name: String) -> String { String(name.split(separator: "-").last ?? "") }

    private func known(_ name: String) -> String? { monitor.devices.first { $0.name == name }?.title }

    private func connect(_ item: BluetoothLink.Found) {
        message = nil
        name = item.name
        unlocking = false
        askedWithKey = false
        askedAfterPress = false
        isPaired = false
        wantsNewWifi = false
        step = .pairing
        ble.connect(item.id)
    }

    private func waiting(_ title: String, _ text: String?) -> some View {
        Page(sky: .hill) { hills } content: {
            Headline(title: title, text: text)
                .padding(.trailing, 50)
            ProgressView().controlSize(.large).tint(.white)
        } actions: { EmptyView() }
    }

    // MARK: Taste am Babyphone

    private static let pressTitle = "Drück am Babyphone auf OK"
    private static let pressText = "Einmal kurz drücken, dann geht es hier von selbst weiter."

    private var pressButton: some View {
        Page(sky: .hill) { hills } content: {
            Headline(title: Self.pressTitle, text: Self.pressText)
                .padding(.trailing, 50)
            ProgressView().controlSize(.large).tint(.white)
            Text("Ohne Gehäuse heißt die Taste auf der Platine BOOT.").font(.app(16))
        } actions: { EmptyView() }
        .onAppear { AccessibilityNotification.Announcement("\(Self.pressTitle). \(Self.pressText)").post() }
    }

    private var tooLate: some View {
        Page(sky: .hill) { hills } content: {
            Headline(title: "Zum Koppeln ist es zu spät", text: isParent
                ? "Zieh die Elternstation kurz ab und steck sie wieder ein."
                : "Zieh das Babyphone kurz ab und steck es wieder ein. Drück dann einmal kurz auf OK.")
                .padding(.trailing, 50)
        } actions: {
            Button("Neu suchen") {
                searchedFor = 0
                step = .search
            }
            .buttonStyle(BigButtonStyle())
        }
    }

    /// Je Druck genau einmal. Lehnt das Babyphone wieder ab, wartet die Seite auf den nächsten.
    private func pairAfterPress() {
        askedAfterPress = true
        askedWithKey = false
        step = .pairing
        ble.pair()
    }

    /// Keine Antwort: Das Babyphone richtet gerade ein anderes Gerät ein und übergeht die Bitte. Verbunden bleiben und warten.
    private func waitForButton() {
        step = .button
        // Kam die Erlaubnis schon vorher, meldet sie sich nicht noch einmal. Nur einmal, sonst ginge es im Kreis.
        if !askedAfterPress, let status = ble.status, status.state == "ready" { handle(status) }
    }

    private func pairingClosed(_ status: BluetoothStatus) {
        isParent = status.role == "parent"
        ble.disconnect()
        step = .closed
    }

    /// Ohne Koppeln geht es nicht weiter: Was fehlt noch?
    private func pairingDenied(_ status: BluetoothStatus) {
        switch status.pair {
        case "button": step = .button
        case "closed": pairingClosed(status)
        // Gedrückt, während noch der alte Schlüssel geprüft wurde
        case "open" where step == .button || askedWithKey: pairAfterPress()
        default: back("Zieh das Babyphone kurz ab, steck es wieder ein und versuche es noch einmal.")
        }
    }

    // MARK: WLAN

    private var wifi: some View {
        Page(sky: .hill) { Color.clear } content: {
            Headline(title: "Welches WLAN?", text: "Nimm das, in dem auch dein iPhone ist.")
                .padding(.trailing, 50)
            if let message { note(message) }
            VStack(spacing: 10) {
                ForEach(ble.networks, id: \.self) { network in
                    ChoiceRow(title: network, isOn: false) { choose(network) }
                }
                if ble.networks.isEmpty {
                    HStack(spacing: 12) {
                        ProgressView().tint(.white)
                        Text("Suche WLANs …").font(.app(18))
                    }
                    .frame(maxWidth: .infinity, minHeight: 60, alignment: .leading)
                }
                ChoiceRow(title: "Anderes WLAN …", isOn: false) { choose(nil) }
            }
            Text("Hier stehen nur WLANs mit 2,4 GHz, andere kann das Babyphone nicht.").font(.app(16))
        } actions: {
            if !isParent {
                Button("Ohne WLAN, nur Bluetooth") {
                    withoutWifi = true
                    message = nil
                    step = .connecting
                    ble.allowLive()
                }
                .buttonStyle(QuietButtonStyle())
            }
        }
    }

    private func choose(_ network: String?) {
        manual = network == nil
        ssid = network ?? ""
        password = ""
        message = nil
        step = .password
    }

    private var passwordPage: some View {
        Page(sky: .hill, fieldMargin: 28) { Color.clear } content: {
            Headline(title: manual ? "Anderes WLAN" : "Passwort für „\(ssid)“", text: "Tippe es ein oder hole es aus der App „Passwörter“.", size: 38)
                .padding(.trailing, 50)
            if let message { note(message) }
            // Vor dem Feld: Darunter läge es hinter der Tastatur
            PastePassword(password: $password)
                .font(.app(17))
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(16)
                .background(.white.opacity(0.16), in: .rect(cornerRadius: 20))
            VStack(spacing: 12) {
                if manual {
                    TextField("Name des WLANs", text: $ssid, prompt: Text("Name des WLANs").foregroundStyle(Color(rgb: 0x5B6190)))
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .modifier(FieldLook())
                }
                // Verdecktes Feld: Daran erkennt iOS ein Passwort und zeigt über der Tastatur den Schlüssel zu „Passwörter“
                HStack(spacing: 4) {
                    Group {
                        if showPassword {
                            TextField("Passwort", text: $password, prompt: Text("Passwort").foregroundStyle(Color(rgb: 0x5B6190)))
                        } else {
                            SecureField("Passwort", text: $password, prompt: Text("Passwort").foregroundStyle(Color(rgb: 0x5B6190)))
                        }
                    }
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .textContentType(.password)
                    .focused($fieldFocused)
                    .submitLabel(.go)
                    .onSubmit { if canSend { sendWifi() } }
                    Button(showPassword ? "Passwort verbergen" : "Passwort zeigen", systemImage: showPassword ? "eye.slash" : "eye") { showPassword.toggle() }
                        .labelStyle(.iconOnly)
                        .frame(width: 44, height: 44)
                        .contentShape(.rect)
                }
                .modifier(FieldLook())
            }
            if !password.isEmpty, password.count < 8 { Text("Ein WLAN-Passwort hat mindestens 8 Zeichen.").font(.app(16)) }
        } actions: {
            Button("Verbinden", action: sendWifi).buttonStyle(BigButtonStyle()).disabled(!canSend)
            // Beim Tippen weg, sonst bleibt über der Tastatur zu wenig Platz für das Feld
            if !fieldFocused { Button("Anderes WLAN wählen") { step = .wifi }.buttonStyle(QuietButtonStyle()) }
        }
    }

    private var canSend: Bool { !ssid.isEmpty && (password.isEmpty || password.count >= 8) }

    private func sendWifi() {
        message = nil
        withoutWifi = false
        step = .connecting
        ble.setWifi(ssid: ssid, password: password)
    }

    // MARK: Name

    private var naming: some View {
        Page(sky: .hill) { Color.clear } content: {
            Headline(title: "Wo steht es?", text: "So heißt es dann auch in den Mitteilungen.")
                .padding(.trailing, 50)
            TextField("Name", text: $title, prompt: Text("Eigener Name").foregroundStyle(Color(rgb: 0x5B6190)))
                .submitLabel(.done)
                .onSubmit(saveName)
                .modifier(FieldLook())
            VStack(spacing: 10) {
                ForEach(["Kinderzimmer", "Schlafzimmer", "Oma & Opa"], id: \.self) { suggestion in
                    ChoiceRow(title: suggestion, isOn: title == suggestion) { title = suggestion }
                }
            }
        } actions: {
            Button("Weiter", action: saveName).buttonStyle(BigButtonStyle())
        }
    }

    private func saveName() {
        monitor.rename(name, to: title)
        toTest()
    }

    /// Ab hier braucht es die Einrichtungsverbindung nicht mehr
    private func toTest() {
        ble.disconnect()
        step = .test
    }

    // MARK: Fertig

    @ViewBuilder private var done: some View {
        if isParent {
            Page(sky: .hill) { hills } content: {
                Headline(title: "Fertig", text: "Die Elternstation kennt jetzt das WLAN „\(ssid)“. Alles Weitere stellst du auf ihrem Display ein.")
            } actions: {
                Button("Schließen", action: finish).buttonStyle(BigButtonStyle())
            }
        } else {
            Page(sky: .night) { Hills(back: .farHill, front: .hill, height: 0.2) } content: {
                Headline(title: "Bereit für die Nacht", text: "Zwei Wege, je nachdem wie du schläfst:")
                way("sun.max.fill", "Am sichersten", "Leg das iPhone neben dich, lass das Display an und dunkle es ab. Beides geht direkt auf der Hauptseite.")
                way("lock.fill", "iPhone gesperrt", monitor.worksWhenLocked
                    ? "Es meldet sich über Bluetooth, solange du nah genug am Babyphone bist. Reißt die Verbindung ab, bekommst du eine Warnung. Wisch die App nicht weg."
                    : "Dann kommen keine Meldungen an. Lass das Display an.")
            } actions: {
                Button("Los geht’s", action: finish).buttonStyle(BigButtonStyle())
                if !Notifier.shared.locationAllowed {
                    Button("Mitteilung, wenn ich es einstecke") {
                        Notifier.shared.requestLocationPermission()
                        finish()
                    }
                    .buttonStyle(QuietButtonStyle())
                    .accessibilityHint("iOS fragt dafür nach deinem Standort. Die App speichert ihn nicht.")
                    Text("iOS fragt dafür nach deinem Standort. Die App speichert ihn nicht.")
                        .font(.app(15))
                        .multilineTextAlignment(.center)
                        .accessibilityHidden(true)
                }
            }
        }
    }

    private func way(_ symbol: String, _ title: String, _ text: String) -> some View {
        HStack(alignment: .top, spacing: 16) {
            Image(systemName: symbol).font(.system(size: 24)).foregroundStyle(Color.butter).frame(width: 32).accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 4) {
                Text(title).font(.app(20, bold: true))
                Text(text).font(.app(18)).fixedSize(horizontal: false, vertical: true)
            }
        }
        .accessibilityElement(children: .combine)
    }

    // MARK: Antworten des Babyphones

    /// Ein neues Babyphone bekommt noch einen Namen, ein bekanntes behält seinen
    private func afterWifi() {
        if newName == name {
            step = .naming
        } else if ![.test, .done].contains(step) {
            toTest()
        }
    }

    private func handle(_ status: BluetoothStatus) {
        switch status.state {
        case "paired":
            guard step == .pairing || step == .button, let key = status.key else { return }
            isPaired = true
            name = status.name
            isParent = status.role == "parent"
            if isParent {
                // Die Elternstation braucht nur das WLAN, sie ist selbst kein Babyphone
                Storage.setKey(key, for: name)
                step = .wifi
                return
            }
            step = .pairing  // auch wenn die Antwort erst auf der Seite mit der Taste ankommt
            if !monitor.devices.contains(where: { $0.name == status.name }) { newName = status.name }
            monitor.add(name: status.name, key: key, host: status.ip.isEmpty ? nil : status.ip)
            rememberID()
            afterLive = status.wifi.isEmpty ? .wifi : .naming
            ble.allowLive()  // damit es sich auch bei gesperrtem iPhone melden kann
        case "open":
            // Schon gekoppelt: Der gespeicherte Schlüssel gilt weiter
            guard step == .pairing || step == .button else { return }
            wantsNewWifi = true
            if !isParent { rememberID() }
            step = .wifi
        case "denied":
            if step == .pairing, !unlocking, let key = Storage.key(for: status.name) {
                name = status.name
                isParent = status.role == "parent"
                unlocking = true
                askedWithKey = true
                ble.unlock(key: key)
            } else if step == .pairing || step == .button {
                pairingDenied(status)
            } else if status.pair == nil || step == .connecting {
                back("Zieh das Babyphone kurz ab, steck es wieder ein und versuche es noch einmal.")
            }  // sonst galt es einem anderen iPhone, das gerade auch koppeln will
        case "ready" where step == .button:
            if status.pair == "open" { pairAfterPress() } else if status.pair == "closed" { pairingClosed(status) }
        case "ready" where step == .pairing && askedAfterPress && status.pair == "button":
            step = .button  // Die Antwort ging verloren, der Druck ist verbraucht
        case "invalid" where step == .pairing && !ble.needsButton, "outdated":
            back("Das Babyphone hat eine ältere Software, die nicht zu dieser App passt. Es braucht zuerst ein Update.")
        case "ready" where step == .wifi && !isParent && !wantsNewWifi && !status.wifi.isEmpty:
            afterWifi()  // hat sich kurz nach dem Einstecken doch noch mit einem bekannten WLAN verbunden
        case "connected":
            guard step == .connecting else { return }
            guard !isParent else {
                step = .done
                return
            }
            monitor.add(name: name, key: Storage.key(for: name) ?? "", host: status.ip.isEmpty ? nil : status.ip)
            afterWifi()
        // Meldungen gehen an alle verbundenen iPhones, auch wenn sie nur einem gelten. Ohne WLAN fragt auch ein bekanntes iPhone danach.
        case "live" where isPaired || (step == .connecting && withoutWifi):
            monitor.bluetoothAllowed(for: name)
            if step == .connecting, withoutWifi {
                afterWifi()
            } else if step == .pairing {
                if afterLive == .wifi { step = .wifi } else { afterWifi() }
            }
        case "saved":
            guard step == .connecting else { return }
            if isParent { step = .done } else { afterWifi() }
        case "failed":
            guard step == .connecting else { return }
            message = "Das hat nicht geklappt. Stimmt das Passwort?"
            step = .password
        case "invalid" where step == .connecting:
            message = "Name oder Passwort sind nicht gültig."
            step = .password
        default:
            break
        }
    }

    private func rememberID() {
        if let id = ble.connectedID { LiveLink.remember(name, id) }
    }

    private func finish() {
        ble.disconnect()
        dismiss()
        monitor.startSaved()
    }
}

private struct FieldLook: ViewModifier {
    func body(content: Content) -> some View {
        content
            .font(.app(20, bold: true))
            .foregroundStyle(Color.ink)
            .padding(.horizontal, 20)
            .frame(minHeight: 60)
            .background(.white, in: .rect(cornerRadius: 20))
            .environment(\.colorScheme, .light)
    }
}

// MARK: Einstecken

/// Erste Seite: zeigt, was zu tun ist. Es gibt nichts auszuwählen.
struct PlugPage: View {
    let title: String
    let action: String
    var isInSetup = false
    let next: () -> Void
    @Environment(\.dynamicTypeSize) private var typeSize

    var body: some View {
        Page(sky: .butter, ink: .ink) { Color.clear } content: {
            Headline(title: title, text: "Leg dein iPhone daneben. Den Rest macht die App mit dir zusammen.", size: 48)
                .padding(.trailing, isInSetup && !typeSize.isAccessibilitySize ? 50 : 0)
            if !typeSize.isAccessibilitySize {
                PlugDrawing()
                    .aspectRatio(1.05, contentMode: .fit)
                    .frame(maxWidth: 380)
                    .frame(maxWidth: .infinity)
                    .accessibilityHidden(true)
            }
        } actions: {
            Button(action, action: next).buttonStyle(BigButtonStyle(fill: .ink, ink: .butter))
        }
    }
}

/// Das Babyphone mit seinem Mond
struct DeviceDrawing: View {
    var body: some View {
        GeometryReader { area in
            let s = min(area.size.width, area.size.height)
            ZStack {
                RoundedRectangle(cornerRadius: s * 0.26, style: .continuous).fill(.white)
                Moon().fill(Color.hill).frame(width: s * 0.44, height: s * 0.44)
            }
            .frame(width: s, height: s)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }
}

/// Steckdose mit Netzteil, Kabel zum Babyphone, iPhone daneben
private struct PlugDrawing: View {
    var body: some View {
        GeometryReader { area in
            let w = area.size.width, h = area.size.height
            ZStack(alignment: .topLeading) {
                // Tisch
                Capsule().fill(Color.ink).frame(width: w, height: h * 0.025).offset(y: h * 0.93)
                // Steckdose und Netzteil
                RoundedRectangle(cornerRadius: w * 0.05, style: .continuous).fill(.white)
                    .frame(width: w * 0.3, height: w * 0.3).offset(x: w * 0.02, y: h * 0.04)
                Circle().stroke(Color.ink.opacity(0.16), lineWidth: 3)
                    .frame(width: w * 0.23, height: w * 0.23).offset(x: w * 0.055, y: h * 0.04 + w * 0.035)
                RoundedRectangle(cornerRadius: w * 0.03, style: .continuous).fill(Color.ink)
                    .frame(width: w * 0.13, height: w * 0.16).offset(x: w * 0.105, y: h * 0.04 + w * 0.07)
                // Kabel
                Path { p in
                    p.move(to: CGPoint(x: w * 0.17, y: h * 0.04 + w * 0.22))
                    p.addCurve(to: CGPoint(x: w * 0.24, y: h * 0.8), control1: CGPoint(x: w * 0.17, y: h * 0.62), control2: CGPoint(x: -w * 0.04, y: h * 0.82))
                }
                .stroke(Color.ink, style: StrokeStyle(lineWidth: 6, lineCap: .round))
                // Babyphone
                DeviceDrawing().frame(width: w * 0.36, height: w * 0.36).offset(x: w * 0.23, y: h * 0.93 - w * 0.36)
                // iPhone
                RoundedRectangle(cornerRadius: w * 0.055, style: .continuous).fill(Color.ink)
                    .frame(width: w * 0.28, height: w * 0.56).offset(x: w * 0.68, y: h * 0.93 - w * 0.56)
                RoundedRectangle(cornerRadius: w * 0.04, style: .continuous).fill(Color.hill)
                    .frame(width: w * 0.25, height: w * 0.53).offset(x: w * 0.695, y: h * 0.93 - w * 0.545)
                Moon().fill(Color.butter).frame(width: w * 0.12, height: w * 0.12).offset(x: w * 0.76, y: h * 0.93 - w * 0.36)
            }
        }
    }
}

// MARK: Probealarm

/// Klatschen und sehen, dass die Meldung wirklich ankommt
struct ProbePage: View {
    @Environment(Monitor.self) private var monitor
    let skip: String
    let done: () -> Void
    @State private var began = Date()
    @State private var allowed = true
    @State private var isSlow = false

    private var heard: HistoryEntry? { monitor.lastSound.flatMap { $0.date > began ? $0 : nil } }

    var body: some View {
        Page(sky: heard == nil ? .night : .alarm, ink: heard == nil ? .white : .ink) {
            Hills(back: heard == nil ? .farHill : .alarmHill, front: heard == nil ? .hill : .ink)
        } content: {
            if let heard {
                Headline(title: "Es funktioniert", text: "Das Babyphone hat \(Int(heard.db ?? 0)) dB gehört." + (allowed ? " Eben kam dazu ein Ton und oben eine Mitteilung. " + (monitor.worksWhenLocked ? "Genauso meldet es sich, wenn das iPhone gesperrt ist und du in der Nähe bist." : "Genauso meldet es sich, solange die App offen ist.") : ""))
            } else if monitor.link == .off {
                Headline(title: "Überwachung aus", text: "Die Überwachung ist aus, es kommt keine Mitteilung. Schalte sie ein, dann kannst du den Alarm ausprobieren.")
            } else if monitor.link != .connected {
                Headline(title: "Verbinde …", text: "Gleich kannst du den Alarm ausprobieren.")
                ProgressView().controlSize(.large).tint(.white)
            } else {
                Headline(title: "Klatsch ein paar Mal", text: "Wird es ein paar Mal kurz hintereinander laut, meldet sich „\(monitor.device?.title ?? "Babyphone")“: Bei offener App hörst du einen Ton, sonst kommt eine Mitteilung.")
                Text("Gerade \(Int(monitor.level.rounded())) dB, meldet ab \(Int(monitor.threshold)) dB")
                    .font(.app(20, bold: true))
                    .monospacedDigit()
                if isSlow { Text("Noch nichts gehört. Geh näher an das Babyphone oder klatsch lauter.").font(.app(18)) }
            }
            if !allowed {
                VStack(alignment: .leading, spacing: 8) {
                    Label("Mitteilungen sind nicht erlaubt. Ohne sie bleibt das iPhone bei einem Geräusch still.", systemImage: "bell.slash.fill")
                    Button("Mitteilungen erlauben") { openAppSettings() }.underline().frame(minHeight: 44)
                }
                .font(.app(17, bold: true))
            }
        } actions: {
            if heard != nil {
                Button("Weiter", action: done).buttonStyle(BigButtonStyle(fill: .butter))
            } else {
                if monitor.link == .off {
                    Button("Überwachung einschalten") {
                        monitor.start()
                        began = Date()
                    }
                    .buttonStyle(BigButtonStyle())
                }
                Button(skip, action: done).buttonStyle(QuietButtonStyle())
            }
        }
        .task {
            allowed = await Notifier.shared.requestPermission()
            monitor.startSaved()
            began = Date()
        }
        // Zählt erst, wenn das Klatschen auch ankommen kann
        .task(id: monitor.link == .connected) {
            isSlow = false
            guard monitor.link == .connected else { return }
            try? await Task.sleep(for: .seconds(20))
            if !Task.isCancelled { isSlow = true }
        }
        .onChange(of: heard?.id) { _, id in
            if id != nil { AccessibilityNotification.Announcement("Es funktioniert").post() }
        }
    }
}
