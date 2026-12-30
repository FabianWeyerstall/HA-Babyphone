import AVFoundation
import CoreImage
import PhotosUI
import SwiftUI

/// GET /wireguard am Babyphone. Schlüssel kommen nie zurück.
struct TunnelStatus: Decodable {
    let configured: Bool
    let on: Bool
    let up: Bool
    let address: String
    let server: String
    /// Adresse von Home Assistant, leer, solange es sich noch nie verbunden hat
    let home: String
    /// WLANs, in denen der Tunnel aus bleibt. Fehlt bei älterer Firmware.
    let homes: [String]?
    /// Gerade in einem davon
    let atHome: Bool?

    enum CodingKeys: String, CodingKey {
        case configured, on, up, address, server, home, homes, atHome = "at_home"
    }
}

/// WireGuard-Zugang des Babyphones: QR-Code scannen, ein- und ausschalten
struct WireGuardView: View {
    @Environment(Monitor.self) private var monitor
    @State private var status: TunnelStatus?
    /// Warum der Stand fehlt. Getrennt von problem, damit der nächste Abruf keine Meldung wegwischt.
    @State private var offline: String?
    @State private var misses = 0
    @State private var wifi: WifiList?
    /// Schon umgeschaltet, aber noch nicht vom Babyphone bestätigt
    @State private var newHomes: [String]?
    @State private var problem: String?
    @State private var busy = false
    @State private var steps = StepList()
    @State private var job: Task<Void, Never>?
    /// Das Babyphone kam nach dem Neustart nicht zurück
    @State private var lost = false
    @State private var scanning = false
    @State private var cameraDenied = false
    @State private var photo: PhotosPickerItem?
    @State private var confirmRemove = false

    var body: some View {
        ScrollViewReader { scroll in
            form.onChange(of: steps.started) { withAnimation { scroll.scrollTo("steps", anchor: .top) } }
        }
    }

    private var form: some View {
        Form {
            if !steps.texts.isEmpty { Section("Was gerade passiert") { StepsView(steps: steps) }.id("steps") }
            if status == nil, monitor.needsWifi {
                WifiNeeded()
            } else if let status {
                // Nur die Bedienung sperren. Was gerade passiert, soll nicht grau sein.
                if status.configured {
                    switchSection(status).disabled(busy)
                    if let homes = status.homes { homeSection(newHomes ?? homes).disabled(busy) }
                }
                accessSection(status).disabled(busy)
            } else if offline == nil {
                ProgressView()
            }
            if let offline, status != nil || !monitor.needsWifi { Text(offline).foregroundStyle(.red) }
            if let problem { Text(problem).foregroundStyle(.red) }
        }
        .font(.app(18))
        .animation(.default, value: steps.current)
        .navigationTitle("Von unterwegs")
        .task {
            // Zeigt von selbst, wenn der Tunnel steht
            while !Task.isCancelled {
                if !busy, status != nil || !monitor.needsWifi, await reload(), lost, !busy {
                    // Es ist doch wieder da, der Hinweis stimmt nicht mehr
                    lost = false
                    steps = StepList()
                }
                try? await Task.sleep(for: .seconds(4))
            }
        }
        .sheet(isPresented: $scanning) {
            ScannerSheet { text in
                scanning = false
                save(text)
            }
        }
        .onChange(of: photo) { _, item in
            guard let item else { return }
            photo = nil
            Task {
                problem = nil
                guard let data = try? await item.loadTransferable(type: Data.self) else {
                    problem = "Das Foto ließ sich nicht laden. Liegt es nur in iCloud, öffne es zuerst in der App Fotos."
                    return
                }
                guard let text = qrText(in: data) else {
                    problem = "Auf dem Bild ist kein QR-Code zu erkennen."
                    return
                }
                save(text)
            }
        }
    }

    private func switchSection(_ status: TunnelStatus) -> some View {
        Section {
            Toggle("WireGuard", isOn: Binding(
                get: { status.on },
                set: { on in run(on ? "WireGuard wird eingeschaltet" : "WireGuard wird ausgeschaltet", tunnel: on) { try await monitor.setTunnel(on) } }
            ))
            if status.on {
                LabeledContent("Tunnel", value: status.up ? "Verbunden" : status.atHome == true ? "Pausiert im Heimnetz" : "Nicht verbunden")
            }
            LabeledContent("Server", value: status.server)
            LabeledContent("Adresse im Tunnel", value: status.address)
        } footer: {
            Text(status.home.isEmpty
                ? "Das Babyphone kennt dein Home Assistant noch nicht. Verbinde es einmal damit, am einfachsten zu Hause. Home Assistant braucht Version 2026.10 oder neuer."
                : "Zu Hause ist es normal, wenn der Tunnel nicht verbunden ist: Viele Router lassen ihn von innen nicht zu.")
                .font(.app(15))
        }
    }

    private func homeSection(_ homes: [String]) -> some View {
        // Auch Heimnetze zeigen, deren WLAN nicht mehr gespeichert ist, sonst ließen sie sich nicht ausschalten
        let saved = wifi?.networks ?? []
        return Section {
            ForEach(saved + homes.filter { !saved.contains($0) }, id: \.self) { name in
                Toggle(isOn: Binding(
                    get: { homes.contains(name) },
                    set: { on in setHomes(on ? homes + [name] : homes.filter { $0 != name }) }
                )) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(name)
                        if name == wifi?.current { Text("Hier ist das Babyphone gerade").font(.app(15)).foregroundStyle(.secondary) }
                    }
                }
            }
        } header: {
            Text("Heimnetze: hier bleibt WireGuard aus").font(.app(16, bold: true)).textCase(nil)
        } footer: {
            Text("Schalte die WLANs ein, in denen das Babyphone Home Assistant direkt erreicht. In allen anderen geht WireGuard von selbst an.").font(.app(15))
        }
    }

    private func setHomes(_ names: [String]) {
        newHomes = names
        busy = true
        problem = nil
        Task {
            do {
                try await monitor.setTunnelHomes(names)
                // Das Babyphone schaltet den Tunnel erst danach um
                try? await Task.sleep(for: .seconds(1))
            } catch LinkError.http(400) {
                problem = "Mehr als 6 Heimnetze gehen nicht."
            } catch {
                problem = "Nicht gespeichert. \(userText(error))"
            }
            await reload()
            newHomes = nil
            busy = false
        }
    }

    private func accessSection(_ status: TunnelStatus) -> some View {
        Section {
            Button("QR-Code scannen", action: scan)
            PhotosPicker("QR-Code aus Fotos nehmen", selection: $photo, matching: .images)
            HStack {
                Text("Text einfügen")
                Spacer()
                PasteButton(payloadType: String.self) { texts in
                    guard let text = texts.first else { return }
                    Task { @MainActor in save(text) }
                }
                .labelStyle(.iconOnly)
                .buttonBorderShape(.capsule)
            }
            if status.configured {
                Button("Zugang löschen", role: .destructive) { confirmRemove = true }
                    .confirmationDialog("WireGuard-Zugang vom Babyphone löschen?", isPresented: $confirmRemove, titleVisibility: .visible) {
                        Button("Löschen", role: .destructive) {
                            run("Zugang wird gelöscht", restarts: true, done: { !$0.configured }) { try await monitor.removeTunnel() }
                        }
                    }
            }
        } header: {
            Text(status.configured ? "Anderer Zugang" : "Zugang eintragen").font(.app(16, bold: true)).textCase(nil)
        } footer: {
            VStack(alignment: .leading, spacing: 8) {
                Text("Damit erreicht das Babyphone Home Assistant auch aus einem fremden WLAN, zum Beispiel bei den Großeltern.")
                Text("Lege in UniFi beim WireGuard-Server einen neuen Client nur für das Babyphone an und scanne dessen QR-Code. Zeigt ihn dieses iPhone selbst, mach ein Bildschirmfoto und nimm es aus Fotos. Lösche das Foto danach, es enthält den Schlüssel.")
            }
            .font(.app(15))
        }
        .alert("Kein Zugriff auf die Kamera", isPresented: $cameraDenied) {
            Button("Einstellungen öffnen") { openAppSettings() }
            Button("Abbrechen", role: .cancel) {}
        } message: {
            Text("Erlaube der App die Kamera, um den QR-Code zu scannen.")
        }
    }

    private func scan() {
        Task {
            if await AVCaptureDevice.requestAccess(for: .video) { scanning = true } else { cameraDenied = true }
        }
    }

    private func save(_ text: String) {
        guard text.contains("PrivateKey"), text.contains("Endpoint") else {
            problem = "Das ist kein WireGuard-Zugang. Nimm den QR-Code, den UniFi beim Anlegen des Clients zeigt."
            return
        }
        run("Zugang wird ans Babyphone geschickt",
            rejected: "Das Babyphone hat den Zugang nicht angenommen. Es braucht eine IPv4-Adresse und einen Server mit Port.",
            restarts: true, tunnel: true,
            done: { $0.configured && $0.on && text.contains($0.address) && text.contains($0.server) }) { try await monitor.setTunnel(config: text) }
    }

    /// patient: Das Babyphone startet gerade neu und darf fehlen
    @discardableResult
    private func reload(patient: Bool = false) async -> Bool {
        do {
            status = try await monitor.tunnelStatus()
            offline = nil
            misses = 0
            if status?.homes != nil, wifi == nil { wifi = try? await monitor.wifiList() }
            return true
        } catch LinkError.http(404) {
            status = nil
            offline = "Dieses Babyphone hat noch keine Firmware mit WireGuard."
        } catch {
            // Beim Neustart ist es kurz weg, so lange bleibt der letzte Stand stehen
            if patient { return false }
            misses += 1
            if status == nil || misses >= 3 {
                status = nil
                offline = userText(error)
            }
        }
        return false
    }

    private func isUp() async -> Bool {
        _ = await reload(patient: true)
        return status?.up == true
    }

    /// Schickt eine Änderung ans Babyphone und zeigt dabei jeden Schritt.
    /// restarts: Danach startet es neu. tunnel: Zum Schluss auf den Tunnel warten, die Seite ist dabei schon wieder bedienbar.
    private func run(_ first: String, rejected: String? = nil, restarts: Bool = false, tunnel: Bool = false,
                     done: ((TunnelStatus) -> Bool)? = nil, _ work: @escaping () async throws -> Void) {
        job?.cancel()
        busy = true
        lost = false
        problem = nil
        steps = StepList([first] + (restarts ? ["Babyphone startet neu", "Babyphone meldet sich im WLAN zurück"] : [])
            + (tunnel ? ["Tunnel wird aufgebaut"] : []))
        job = Task {
            defer { if !Task.isCancelled { busy = false } }
            do {
                try await work()
                steps.next()
                if restarts {
                    guard await comeBack() else {
                        guard !Task.isCancelled else { return }
                        lost = true
                        steps.stop("Das Babyphone hat sich noch nicht zurückgemeldet. Steckt es im Strom? Sonst zieh es kurz heraus und steck es wieder ein.")
                        await reload()
                        return
                    }
                } else {
                    try? await Task.sleep(for: .milliseconds(500))
                    await reload()
                }
                if let done, let status, !done(status) {
                    return steps.stop("Das Babyphone hat die Änderung nicht gespeichert. Versuche es noch einmal.")
                }
                guard tunnel else { return }
                busy = false
                let start = Date()
                while !Task.isCancelled, Date().timeIntervalSince(start) < 30 {
                    if await isUp() { return steps.next() }
                    if status?.atHome == true {
                        return steps.stop("Das Babyphone ist in einem Heimnetz, dort bleibt der Tunnel aus. In einem anderen WLAN geht er von selbst an.", isProblem: false)
                    }
                    try? await Task.sleep(for: .seconds(2))
                }
                guard !Task.isCancelled else { return }
                steps.stop("Der Tunnel steht noch nicht. Zu Hause ist das normal. Unterwegs verbindet er sich von selbst, sobald das Babyphone im WLAN ist.", isProblem: false)
            } catch LinkError.http(413) {
                steps.stop("Der Zugang kam nicht vollständig an oder ist zu lang. Versuche es noch einmal.")
            } catch LinkError.http(400) where rejected != nil {
                steps.stop(rejected ?? "")
            } catch {
                steps.stop("Vielleicht hat es nicht geklappt. \(userText(error))")
            }
        }
    }

    /// Wartet auf den Neustart. Er beginnt anderthalb Sekunden nach der Antwort und kann zwischen zwei Abfragen liegen.
    private func comeBack() async -> Bool {
        let start = Date()
        var wasAway = false
        while !Task.isCancelled, Date().timeIntervalSince(start) < 60 {
            try? await Task.sleep(for: .seconds(1))
            if await reload(patient: true) {
                guard wasAway || Date().timeIntervalSince(start) > 8 else { continue }
                if !wasAway { steps.next() }
                steps.next()
                return true
            }
            if !wasAway {
                wasAway = true
                steps.next()
            }
        }
        return false
    }
}

/// Was gerade passiert, Schritt für Schritt
struct StepList {
    enum State { case waiting, running, done, stopped, problem }
    private(set) var texts: [String] = []
    /// Der laufende Schritt. So viele wie Texte: alles fertig
    private(set) var current = 0
    private(set) var since = Date()
    let started = Date()
    private(set) var ending: String?
    private(set) var isProblem = false

    init(_ texts: [String] = []) { self.texts = texts }

    var isRunning: Bool { ending == nil && current < texts.count }

    mutating func next() {
        guard isRunning else { return }
        current += 1
        since = Date()
    }

    mutating func stop(_ text: String, isProblem: Bool = true) {
        ending = text
        self.isProblem = isProblem
    }

    func state(_ i: Int) -> State {
        if i < current { return .done }
        if i > current { return .waiting }
        return ending == nil ? .running : isProblem ? .problem : .stopped
    }
}

private struct StepsView: View {
    let steps: StepList

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            ForEach(Array(steps.texts.enumerated()), id: \.offset) { i, text in
                HStack(spacing: 12) {
                    symbol(steps.state(i)).frame(width: 24)
                    Text(text).bold(steps.state(i) == .running).opacity(steps.state(i) == .waiting ? 0.5 : 1)
                    Spacer(minLength: 0)
                    if steps.state(i) == .running {
                        // Zählt sichtbar mit, damit man merkt, dass es weitergeht
                        Text(steps.since, style: .timer).monospacedDigit().foregroundStyle(.secondary)
                            .multilineTextAlignment(.trailing).frame(width: 56, alignment: .trailing)
                            .accessibilityHidden(true)
                    }
                }
                .accessibilityElement(children: .combine)
                .accessibilityValue(spoken(steps.state(i)))
            }
            if let ending = steps.ending { Text(ending).foregroundStyle(steps.isProblem ? .red : .primary) }
            if steps.isRunning, steps.texts.count > 1 {
                Text("Das dauert meist 10 bis 30 Sekunden. Lass das Babyphone so lange am Strom.").font(.app(15))
            }
        }
        .fixedSize(horizontal: false, vertical: true)
        .padding(.vertical, 6)
        .onChange(of: steps.current) { _, now in
            guard now < steps.texts.count else { return AccessibilityNotification.Announcement("Fertig").post() }
            AccessibilityNotification.Announcement(steps.texts[now]).post()
        }
        .onChange(of: steps.ending) { _, text in
            if let text { AccessibilityNotification.Announcement(text).post() }
        }
    }

    @ViewBuilder private func symbol(_ state: StepList.State) -> some View {
        switch state {
        case .waiting: Image(systemName: "circle").opacity(0.4)
        case .running: ProgressView()
        case .done: Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
        case .stopped: Image(systemName: "info.circle.fill")
        case .problem: Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.red)
        }
    }

    private func spoken(_ state: StepList.State) -> String {
        switch state {
        case .waiting: "steht noch aus"
        case .running: "läuft"
        case .done: "erledigt"
        case .stopped: "noch offen"
        case .problem: "nicht geklappt"
        }
    }
}

private func qrText(in data: Data) -> String? {
    guard let image = CIImage(data: data) else { return nil }
    let detector = CIDetector(ofType: CIDetectorTypeQRCode, context: nil, options: [CIDetectorAccuracy: CIDetectorAccuracyHigh])
    return detector?.features(in: image).lazy.compactMap { ($0 as? CIQRCodeFeature)?.messageString }.first
}

private struct ScannerSheet: View {
    @Environment(\.dismiss) private var dismiss
    let found: (String) -> Void

    var body: some View {
        NavigationStack {
            Scanner(found: found)
                .ignoresSafeArea(edges: .bottom)
                .accessibilityLabel("Kamera. Halte sie auf den QR-Code.")
                .navigationTitle("QR-Code scannen")
                .navigationBarTitleDisplayMode(.inline)
                .toolbar { Button("Abbrechen") { dismiss() } }
        }
    }
}

private struct Scanner: UIViewRepresentable {
    let found: (String) -> Void

    func makeCoordinator() -> Coordinator { Coordinator(found: found) }

    func makeUIView(context: Context) -> Preview {
        let view = Preview()
        view.backgroundColor = .black
        let session = context.coordinator.session
        let output = AVCaptureMetadataOutput()
        guard let camera = AVCaptureDevice.default(for: .video), let input = try? AVCaptureDeviceInput(device: camera),
              session.canAddInput(input), session.canAddOutput(output) else { return view }
        session.addInput(input)
        session.addOutput(output)
        output.setMetadataObjectsDelegate(context.coordinator, queue: .main)
        output.metadataObjectTypes = [.qr]
        view.video.session = session
        view.video.videoGravity = .resizeAspectFill
        // startRunning wartet auf die Kamera und darf die Oberfläche nicht aufhalten
        DispatchQueue.global(qos: .userInitiated).async { session.startRunning() }
        return view
    }

    func updateUIView(_ view: Preview, context: Context) {}

    static func dismantleUIView(_ view: Preview, coordinator: Coordinator) {
        let session = coordinator.session
        DispatchQueue.global(qos: .userInitiated).async { session.stopRunning() }
    }

    final class Preview: UIView {
        override class var layerClass: AnyClass { AVCaptureVideoPreviewLayer.self }
        var video: AVCaptureVideoPreviewLayer { layer as! AVCaptureVideoPreviewLayer }
    }

    final class Coordinator: NSObject, AVCaptureMetadataOutputObjectsDelegate {
        let session = AVCaptureSession()
        private var found: ((String) -> Void)?

        init(found: @escaping (String) -> Void) { self.found = found }

        func metadataOutput(_ output: AVCaptureMetadataOutput, didOutput objects: [AVMetadataObject], from connection: AVCaptureConnection) {
            guard let text = objects.lazy.compactMap({ ($0 as? AVMetadataMachineReadableCodeObject)?.stringValue }).first, let found else { return }
            self.found = nil  // nur einmal melden
            found(text)
        }
    }
}
