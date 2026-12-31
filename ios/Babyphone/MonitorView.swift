import SwiftUI

/// Wie es gerade steht. Bestimmt Farben und Worte der Hauptseite.
enum Mood: Equatable {
    case calm, sound, listening, searching, lost, mic, off
    /// Das Gerät ist gerade Elternstation und nimmt keine Verbindung an
    case parent

    struct Look {
        let sky: Color, ink: Color, moon: Color, back: Color, front: Color, button: Color, buttonInk: Color
        /// Schrift auf dem vorderen Hügel
        let ground: Color
    }

    func look(day: Bool) -> Look {
        switch self {
        case .calm, .searching:
            day ? Look(sky: .butter, ink: .ink, moon: .white, back: Color(rgb: 0x8E9BEB), front: .hill, button: .butter, buttonInk: .ink, ground: .white)
                : Look(sky: .night, ink: .white, moon: .butter, back: .farHill, front: .hill, button: .butter, buttonInk: .ink, ground: .white)
        case .sound: Look(sky: .alarm, ink: .ink, moon: .butter, back: .alarmHill, front: .ink, button: .butter, buttonInk: .ink, ground: .white)
        case .listening: Look(sky: .hill, ink: .white, moon: .butter, back: Color(rgb: 0x2F3987), front: .night, button: .white, buttonInk: .ink, ground: .white)
        case .lost, .mic: Look(sky: .danger, ink: .white, moon: .clear, back: Color(rgb: 0xA31A23), front: Color(rgb: 0x8A121B), button: .white, buttonInk: Color(rgb: 0x8A121B), ground: .white)
        case .off, .parent: Look(sky: .dark, ink: .muted, moon: .farHill, back: Color(rgb: 0x11152F), front: .night, button: .butter, buttonInk: .ink, ground: .white)
        }
    }

    var isFlat: Bool { [.lost, .mic, .off, .searching, .parent].contains(self) }
}

/// Hält Hinweise lesbar, wenn sie über Mond oder Hügel liegen
private struct NoteCard: ViewModifier {
    let sky: Color
    func body(content: Content) -> some View {
        content.padding(14).background(sky.opacity(0.94), in: .rect(cornerRadius: 18))
    }
}

struct MonitorView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.scenePhase) private var phase
    @Environment(\.colorScheme) private var scheme
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.dynamicTypeSize) private var typeSize
    let openSetup: () -> Void

    @State private var showHistory = false
    @State private var showSettings = false
    @State private var askOff = false
    @State private var showDevices = false
    @State private var showProbe = false
    @State private var notificationsAllowed = true

    var body: some View {
        // Zeiten wie "seit 5 Minuten" und das Ende von "gerade eben" brauchen einen Takt
        TimelineView(.periodic(from: .now, by: 1)) { context in
            let mood = mood(at: context.date)
            let noisy = monitor.isNoisy(at: context.date)
            let noisyNames = monitor.noisyNames(at: context.date)
            let urgent = urgentOthers(at: context.date)
            screen(mood, noisy: noisy, now: context.date)
                .animation(reduceMotion ? nil : .easeInOut(duration: 0.35), value: mood)
                .onChange(of: mood) { _, new in announce(new) }
                .onChange(of: monitor.micFailed) { _, failed in
                    // Beim Mithören ändert sich die Überschrift nicht, also hier ansagen
                    if failed, mood == .listening { AccessibilityNotification.Announcement(title(.mic)).post() }
                }
                .onChange(of: monitor.wifiHint) { _, hint in
                    if let hint { AccessibilityNotification.Announcement(hint).post() }
                }
                .onChange(of: noisyNames) { _, new in monitor.dimSoundsOver(except: new) }
                .onChange(of: urgent.map { "\($0.watch.title): \($0.status.text)" }) { old, new in
                    let fresh = new.filter { !old.contains($0) }
                    if !fresh.isEmpty { AccessibilityNotification.Announcement(fresh.joined(separator: ". ")).post() }
                }
        }
        .sheet(isPresented: $showHistory) { HistoryView() }
        .sheet(isPresented: $showSettings) {
            SettingsView {
                showSettings = false
                addAfterSheet()
            }
        }
        .sheet(isPresented: $askOff) { OffSheet() }
        .sheet(isPresented: $showProbe) {
            ProbePage(skip: "Schließen") { showProbe = false }.environment(\.colorScheme, .dark)
        }
        .task(id: phase == .active && !monitor.running.isEmpty) {
            guard phase == .active, !monitor.running.isEmpty else { return }
            monitor.ringer.restart()
            while !Task.isCancelled {
                monitor.ringer.check(isListening: monitor.isListening)
                try? await Task.sleep(for: .seconds(monitor.isDimmed ? 30 : 3))
            }
        }
        .sheet(isPresented: $showDevices) {
            DevicesView {
                showDevices = false
                addAfterSheet()
            }
        }
        // Nach dem Tippen auf eine Mitteilung gehört das offene Blatt noch zum vorigen Babyphone
        .onChange(of: monitor.selectedName) {
            showHistory = false
            if !monitor.keepsSettings { showSettings = false }
            askOff = false
            showDevices = false
            showProbe = false
        }
        .onChange(of: showHistory || showSettings || askOff || showDevices || showProbe, initial: true) { _, open in monitor.hasSheet = open }
        // Auch beim Zurückkommen aus den iOS-Einstellungen neu prüfen
        .task(id: "\(monitor.link) \(phase)") { notificationsAllowed = await Notifier.shared.isAllowed() }
        #if DEBUG
        .onAppear {
            switch UserDefaults.standard.string(forKey: "simScreen") {
            case "history": showHistory = true
            case "settings": showSettings = true
            case "off": askOff = true
            case "devices": showDevices = true
            default: break
            }
        }
        #endif
    }

    /// Erst schließen lassen, dann das nächste Blatt zeigen
    private func addAfterSheet() {
        Task {
            try? await Task.sleep(for: .milliseconds(600))
            openSetup()
        }
    }

    private func mood(at now: Date) -> Mood {
        if monitor.link == .off, monitor.shownStation != nil { return .parent }
        return switch monitor.link {
        case .off: .off
        case .searching: .searching
        case .lost: .lost
        case .connected:
            // Ein gemeldetes Geräusch geht vor, auch wenn das Mikrofon gerade nichts liefert (z. B. Testgeräusch der Taste)
            if monitor.hasJustReported(at: now), !monitor.isListening { .sound }
            // Mithören geht vor, sonst sähe man es nicht und könnte es nicht beenden. Die Warnung steht dann in notes(_:look:).
            else if monitor.isListening { .listening }
            else if monitor.micFailed { .mic }
            else if monitor.soundNow { .sound }
            else { .calm }
        }
    }

    /// VoiceOver sagt an, wenn sich etwas Wichtiges ändert
    private func announce(_ mood: Mood) {
        guard mood != .searching else { return }
        AccessibilityNotification.Announcement(title(mood)).post()
    }

    private func screen(_ mood: Mood, noisy: Bool, now: Date) -> some View {
        let look = mood.look(day: scheme == .light)
        return VStack(spacing: 0) {
            topBar(look)
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    // Bei sehr großer Schrift läge die Warnung sonst unter dem sichtbaren Rand
                    if typeSize.isAccessibilitySize { micWarning(mood) }
                    ForEach(urgentOthers(at: now), id: \.watch.name) { OthersNote(watch: $0.watch, status: $0.status) }
                    status(mood, now: now)
                    notes(mood, look: look)
                }
                .padding(.horizontal, 24)
                .padding(.top, 18)
            }
            .scrollBounceBehavior(.basedOnSize)
            controls(mood, noisy: noisy, look: look)
        }
        // Unter der schwarzen Fläche darf VoiceOver nichts mehr finden
        .accessibilityHidden(monitor.isDimmed && monitor.staysDark(at: now))
        .foregroundStyle(look.ink)
        .background { Scenery(mood: mood, look: look).ignoresSafeArea().accessibilityHidden(true) }
        .overlay { if monitor.isDimmed { DimView(isCalm: monitor.staysDark(at: now), title: dimTitle(mood)) } }
        .statusBarHidden(monitor.isDimmed)
        .persistentSystemOverlays(monitor.isDimmed ? .hidden : .automatic)
    }

    // MARK: Oben

    private func topBar(_ look: Mood.Look) -> some View {
        HStack(spacing: 8) {
            if !monitor.devices.isEmpty {
                Button { showDevices = true } label: {
                    HStack(spacing: 7) {
                        if let image = monitor.portrait { Portrait(image: image).padding(.trailing, 3) }
                        Text(name)
                        Image(systemName: "chevron.down").font(.system(size: 13, weight: .bold))
                    }
                    .frame(minHeight: 44)
                    .contentShape(.rect)
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Babyphone wählen oder hinzufügen")
                .accessibilityValue(name)
            } else {
                Text(name)
            }
            Spacer()
            RoundButton(name: "Verlauf", symbol: "moon.stars", ink: look.ink) { showHistory = true }
            RoundButton(name: "Einstellungen", symbol: "slider.horizontal.3", ink: look.ink) { showSettings = true }
        }
        .font(.app(18, bold: true))
        .foregroundStyle(look.ink)
        .lineLimit(1)
        .padding(.leading, 24)
        .padding(.trailing, 20)
        .padding(.top, 6)
        .dynamicTypeSize(...DynamicTypeSize.accessibility2)
    }

    private var name: String { monitor.device?.title ?? "Babyphone" }

    /// Andere überwachte Babyphones, bei denen gerade etwas ist
    private func urgentOthers(at now: Date) -> [(watch: Watch, status: Watch.Status)] {
        monitor.others.map { (watch: $0, status: $0.status(at: now)) }.filter { $0.status.isUrgent }
    }

    /// Abgedunkelt steht dort, was überwacht wird
    private func dimTitle(_ mood: Mood) -> String {
        monitor.running.count > 1 ? "\(monitor.running.count) Babyphones werden überwacht" : "\(monitor.running.first?.title ?? name): \(title(mood))"
    }

    // MARK: Zustand

    private func title(_ mood: Mood) -> String {
        switch mood {
        case .calm: "Alles ruhig"
        case .sound: "Geräusch"
        case .listening: "Du hörst mit"
        case .searching: "Verbinde …"
        case .lost: "Keine Verbindung"
        case .mic: "Mikrofon ohne Ton"
        case .off: "Überwachung aus"
        case .parent: "Elternstation"
        }
    }

    private func text(_ mood: Mood, now: Date) -> String {
        switch mood {
        case .calm: return monitor.calmSince.sinceText(now: now)
        case .sound:
            // Andauerndes Geräusch meldet das Babyphone jede Minute neu. Ein älteres gehört nicht zum jetzigen.
            return monitor.hasFreshSound(at: now) ? "Gerade eben, \(name)" : "Gerade ist es laut, \(name)"
        case .listening: return "Der Ton läuft weiter, wenn du das iPhone sperrst."
        case .searching: return "Das dauert meist nur wenige Sekunden."
        case .lost:
            let since = monitor.lostSince.map { "Seit \($0.clock) Uhr kommt nichts an. " } ?? ""
            if let station = monitor.shownStation {
                return since + "„\(name)“ hört wohl als Elternstation bei „\(station.babyTitle)“ zu. Dann überwacht es nicht, und die App kann sich nicht verbinden."
            }
            return since + "Die App sucht weiter."
        case .parent:
            return "„\(name)“ hört gerade bei „\(monitor.shownStation?.babyTitle ?? "einem Babyphone")“ zu. Sein Mikrofon ist aus, deshalb kann sich die App nicht mit ihm verbinden."
        case .mic: return "Das Babyphone ist da, hört aber nichts. Steck es einmal neu ein."
        case .off:
            return "„\(name)“ meldet sich auf diesem iPhone gerade nicht."
                + (monitor.running.isEmpty ? "" : " Überwacht wird: \(monitor.running.map(\.title).formatted(.list(type: .and))).")
        }
    }

    private func status(_ mood: Mood, now: Date) -> some View {
        Headline(title: title(mood), text: text(mood, now: now), size: mood == .off || mood == .parent ? 48 : 58)
            .accessibilityElement(children: .ignore)
            .accessibilityAddTraits([.isHeader, .updatesFrequently])
            .accessibilityLabel("\(name): \(title(mood)). \(text(mood, now: now))")
            .accessibilityValue(mood.isFlat ? "" : "\(Int(monitor.level)) Dezibel, meldet ab \(Int(monitor.threshold))")
    }

    /// Was man wissen oder tun sollte
    @ViewBuilder private func notes(_ mood: Mood, look: Mood.Look) -> some View {
        if mood == .lost {
            VStack(alignment: .leading, spacing: 6) {
                Text("Steckt das Babyphone noch im Strom?")
                Text("Ist das WLAN zu Hause an?")
                if Babyphone.hasDisplay(monitor.device?.name ?? ""), monitor.shownStation == nil { Text("Ist es auf „Elternstation“ gestellt? Dann nimmt es keine Verbindung an.") }
            }
            .font(.app(18, bold: true))
        }
        if !typeSize.isAccessibilitySize { micWarning(mood) }
        if mood == .parent || mood == .lost && monitor.shownStation != nil {
            Text("Soll es selbst überwachen, stell es am Gerät auf „Babyphone“ um.")
                .font(.app(17))
                .fixedSize(horizontal: false, vertical: true)
        }
        ForEach(monitor.batteryNotes) { note in
            Label(note.text, systemImage: note.battery.symbol)
                .font(.app(17, bold: note.battery.isLow || note.battery.isMissing))
                .fixedSize(horizontal: false, vertical: true)
                .accessibilityElement(children: .ignore)
                .accessibilityLabel(note.text)
        }
        if let hint = monitor.wifiHint {
            Button(action: openSetup) {
                Label(hint, systemImage: monitor.wifiIsOutage ? "exclamationmark.triangle.fill" : "wifi.slash")
                    .font(.app(17, bold: monitor.wifiIsOutage))
                    .multilineTextAlignment(.leading)
                    .fixedSize(horizontal: false, vertical: true)
                    .frame(minHeight: 44)
                    .contentShape(.rect)
            }
            .buttonStyle(.plain)
            .accessibilityHint("Öffnet die WLAN-Einrichtung.")
        }
        if let problem = monitor.problem {
            Label(problem, systemImage: "exclamationmark.triangle.fill").font(.app(17, bold: true))
        }
        if !notificationsAllowed, mood != .off {
            VStack(alignment: .leading, spacing: 8) {
                Label("Mitteilungen oder ihr Ton sind aus. Du könntest etwas verpassen.", systemImage: "bell.slash.fill")
                    .font(.app(17, bold: true))
                Button("Mitteilungen erlauben") { openAppSettings() }
                    .font(.app(17, bold: true))
                    .underline()
                    .frame(minHeight: 44)
            }
            .modifier(NoteCard(sky: look.sky))
        }
        if mood != .off, mood != .parent, let hint = ringerHint(mood) {
            VStack(alignment: .leading, spacing: 8) {
                Label(hint, systemImage: monitor.ringer.isSilent ? "bell.slash.fill" : "speaker.wave.1.fill")
                    .font(.app(17, bold: true))
                    .fixedSize(horizontal: false, vertical: true)
                if mood != .listening {
                    Button("Probealarm") { showProbe = true }
                        .font(.app(17, bold: true))
                        .underline()
                        .frame(minHeight: 44)
                }
            }
            .modifier(NoteCard(sky: look.sky))
        }
    }

    /// Lautlos oder zu leise. Beim Mithören kommt der Ton auch lautlos, da zählt nur die Lautstärke.
    private func ringerHint(_ mood: Mood) -> String? {
        let percent = Int(((monitor.ringer.volume ?? 1) * 100).rounded())
        if mood == .listening {
            return monitor.ringer.isQuiet ? "Das iPhone ist sehr leise (\(percent) %). Mach es lauter, sonst hörst du kaum etwas." : nil
        }
        if monitor.ringer.isSilent { return "Dein iPhone steht auf lautlos. Bei einem Geräusch bleibt es stumm." }
        return monitor.ringer.isQuiet ? "Das iPhone ist sehr leise (\(percent) %). Mitteilungen können eine eigene Lautstärke haben. Prüf sie mit dem Probealarm." : nil
    }

    @ViewBuilder private func micWarning(_ mood: Mood) -> some View {
        if mood == .listening, monitor.micFailed {
            Label("Mikrofon ohne Ton. Du hörst deshalb nichts aus dem Zimmer.", systemImage: "exclamationmark.triangle.fill")
                .font(.app(17, bold: true))
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    // MARK: Unten

    private func controls(_ mood: Mood, noisy: Bool, look: Mood.Look) -> some View {
        VStack(spacing: 10) {
            if mood == .listening { volume(look) }
            if !monitor.running.isEmpty { displayRow(look) }
            HStack(spacing: 10) {
                Button(action: { main(mood) }) { Text(action(mood)).lineLimit(1).minimumScaleFactor(0.6) }
                    .buttonStyle(BigButtonStyle(fill: look.button, ink: look.buttonInk))
                if mood == .parent {
                    // Steht es schon wieder auf Babyphone, weiß das die App erst mit der ersten Verbindung
                    RoundButton(name: "Überwachung starten", symbol: "power", ink: look.ground, size: 64) { monitor.start() }
                } else if mood != .off {
                    RoundButton(name: "Überwachung beenden", symbol: "power", ink: look.ground, size: 64) { askOff = true }
                }
            }
        }
        .padding(.horizontal, 20)
        .padding(.top, 8)
        .padding(.bottom, 10)
        .foregroundStyle(look.ground)
        .dynamicTypeSize(...DynamicTypeSize.accessibility2)
    }

    private func action(_ mood: Mood) -> String {
        switch mood {
        case .listening: "Live mithören beenden"
        case .lost: "WLAN neu einrichten"
        case .off: "Überwachung starten"
        case .parent: "„\(monitor.shownStation?.babyTitle ?? "Babyphone")“ zeigen"
        default: "Live mithören"
        }
    }

    private func main(_ mood: Mood) {
        switch mood {
        case .off: monitor.start()
        case .parent: if let baby = monitor.shownStation?.babyName { monitor.select(baby) }
        case .lost: openSetup()
        case .listening: monitor.setListening(false)
        default: monitor.setListening(true)
        }
    }

    private func volume(_ look: Mood.Look) -> some View {
        @Bindable var monitor = monitor
        return HStack(spacing: 14) {
            Text("Lautstärke").font(.app(16, bold: true)).accessibilityHidden(true)
            Slider(value: $monitor.volume, in: 0...30) { Text("Lautstärke") }
                .tint(.butter)
                .accessibilityValue("\(Int(monitor.volume / 30 * 100)) Prozent")
        }
        .padding(.horizontal, 6)
        .frame(minHeight: 44)
    }

    /// Damit niemand in ein Menü muss, der das iPhone neben sich legt
    private func displayRow(_ look: Mood.Look) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            ViewThatFits(in: .horizontal) {
                HStack(spacing: 10) { displayButtons(look) }
                VStack(spacing: 10) { displayButtons(look) }
            }
            Label(lockHint, systemImage: monitor.keepAwake ? "sun.max" : silentWhenLocked.isEmpty ? "lock.open" : "lock")
                .font(.app(15))
                .fixedSize(horizontal: false, vertical: true)
                .padding(.horizontal, 6)
        }
    }

    @ViewBuilder private func displayButtons(_ look: Mood.Look) -> some View {
        Button { monitor.keepAwake.toggle() } label: {
            HStack(spacing: 8) {
                Image(systemName: monitor.keepAwake ? "checkmark.circle.fill" : "circle").font(.system(size: 20, weight: .semibold))
                Text("Display anlassen").lineLimit(1).fixedSize()
            }
            .modifier(Pill(isOn: monitor.keepAwake, ink: look.ground))
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(.isToggle)
        .accessibilityValue(monitor.keepAwake ? "Ein" : "Aus")
        .accessibilityHint("Das Display sperrt sich dann nicht, solange die App offen ist.")

        Button { monitor.dim() } label: {
            HStack(spacing: 8) {
                Image(systemName: "moon.fill").font(.system(size: 17, weight: .semibold))
                Text("Abdunkeln").lineLimit(1).fixedSize()
            }
            .modifier(Pill(isOn: false, ink: look.ground))
        }
        .buttonStyle(.plain)
        .accessibilityHint("Macht das Display fast schwarz und schaltet „Display anlassen“ ein. Die Überwachung läuft weiter. Antippen macht es wieder hell.")
    }

    /// Klartext, was beim Sperren passiert
    private var lockHint: String {
        if monitor.keepAwake { return "Das Display bleibt an, solange die App offen ist. Auch abgedunkelt." }
        let silent = silentWhenLocked
        if silent.isEmpty { return "Sperrst du das iPhone, meldet es sich nur noch, solange du nah am Babyphone bist (Bluetooth)." }
        if silent.count == monitor.running.count { return "Sperrst du das iPhone, kommen keine Meldungen. Lass das Display an." }
        return "Sperrst du das iPhone, kommt von \(silent.map(\.title).formatted(.list(type: .and))) nichts mehr. Lass das Display an."
    }

    /// Überwachte, die sich bei gesperrtem iPhone nicht melden können
    private var silentWhenLocked: [Watch] { monitor.running.filter { !$0.worksWhenLocked } }
}

private struct Pill: ViewModifier {
    let isOn: Bool
    let ink: Color

    func body(content: Content) -> some View {
        content
            .font(.app(17, bold: true))
            .foregroundStyle(isOn ? Color.ink : ink)
            .padding(.horizontal, 14)
            .frame(maxWidth: .infinity, minHeight: 50)
            .background(isOn ? Color.butter : ink.opacity(0.18), in: .capsule)
            .contentShape(.capsule)
    }
}

/// Nacht, Mond und Berge. Der vordere Bergrücken ist die Lautstärke der letzten zwei Minuten.
struct Scenery: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dynamicTypeSize) private var typeSize
    let mood: Mood
    let look: Mood.Look

    /// Hinterer Bergrücken, immer gleich
    private static let farRidge: [Double] = (0...30).map { (i: Int) -> Double in
        let x = Double(i)
        return 0.33 + 0.02 * sin(x / 3.1) + 0.012 * sin(x / 1.3 + 1)
    }

    var body: some View {
        GeometryReader { area in
            let size = area.size
            // 30 dB liegen auf 72 % der Höhe, je dB geht es 0,6 % hinauf
            let y = { (db: Double) -> CGFloat in size.height * (0.72 - (db - 30) * 0.006) }
            let ridge = heights(height: size.height, y: y)
            ZStack(alignment: .topLeading) {
                look.sky
                if !typeSize.isAccessibilitySize, !warningNeedsSpace {
                    moon(size)
                }
                Ridge(heights: Self.farRidge).fill(look.back)
                Ridge(heights: ridge).fill(look.front)
                if !mood.isFlat, mood != .listening, !typeSize.isAccessibilitySize {
                    Path { p in
                        p.move(to: CGPoint(x: 0, y: y(monitor.threshold)))
                        p.addLine(to: CGPoint(x: size.width, y: y(monitor.threshold)))
                    }
                    .stroke(look.ink, style: StrokeStyle(lineWidth: 2, lineCap: .round, dash: [1, 7]))
                    Text("Meldet ab \(Int(monitor.threshold)) dB")
                        .font(.app(15))
                        .foregroundStyle(look.ink)
                        .padding(.horizontal, 8)
                        .padding(.vertical, 2)
                        // Bei hoher Schwelle liegt die Zeile über dem Mond, ohne Hintergrund wäre sie dort nicht zu lesen
                        .background(look.sky, in: .capsule)
                        .offset(x: 16, y: y(monitor.threshold) + 5)
                    let now = max(30, min(90, monitor.level))
                    Circle().fill(look.ink).frame(width: 14, height: 14)
                        .position(x: size.width - 38, y: y(now))
                    Text("\(Int(monitor.level.rounded())) dB")
                        .font(.app(22, bold: true))
                        .monospacedDigit()
                        .foregroundStyle(look.ink)
                        .frame(width: 90, alignment: .trailing)
                        .position(x: size.width - 59, y: min(y(now), y(recentPeak)) - 28)
                }
            }
        }
    }

    /// Mit größerer Schrift reicht die Warnung beim Mithören bis in den Mond und wäre darauf nicht zu lesen
    private var warningNeedsSpace: Bool { mood == .listening && monitor.micFailed && typeSize > .large }

    /// Lautester Wert unter der Beschriftung rechts, damit der Berg sie nicht verdeckt
    private var recentPeak: Double { min(90, monitor.trail.suffix(38).max() ?? 30) }

    private func heights(height: CGFloat, y: (Double) -> CGFloat) -> [Double] {
        guard !mood.isFlat else { return (0...30).map { 0.27 + 0.006 * sin(Double($0) / 4) } }
        let count = Monitor.trailLength
        let trail = monitor.trail
        // Was noch fehlt, ist eine ruhige Linie. Rechts bleibt der letzte Wert bis zum Rand stehen.
        let values = Array(repeating: 34, count: max(0, count - trail.count)) + trail
        let now = values.last ?? 34
        return (values.dropFirst(13) + Array(repeating: now, count: 13)).map { Double(1 - y(max(30, min(90, $0))) / height) }
    }

    private func moon(_ size: CGSize) -> some View {
        let r: CGFloat = mood == .sound ? 66 : 84
        // Beim Mithören ohne Mikrofon steht oben eine Warnung mehr, der Mond macht ihr Platz
        let height = mood == .lost || mood == .mic ? 0.58 : mood == .listening && monitor.micFailed ? 0.51 : 0.45
        let center = CGPoint(x: size.width * 0.41, y: size.height * height)
        return ZStack {
            if mood == .listening {
                ForEach([110, 138, 166], id: \.self) { radius in
                    Circle().trim(from: 0, to: 0.2)
                        .stroke(look.moon, style: StrokeStyle(lineWidth: 7, lineCap: .round))
                        .rotationEffect(.degrees(-36))
                        .frame(width: CGFloat(radius) * 2, height: CGFloat(radius) * 2)
                }
            }
            if mood == .lost || mood == .mic {
                Moon().stroke(.white.opacity(0.8), style: StrokeStyle(lineWidth: 3, lineCap: .round, dash: [2, 9])).frame(width: 2 * r, height: 2 * r)
            } else if look.sky == .butter {
                Circle().fill(look.moon).frame(width: 2 * r, height: 2 * r)
            } else {
                Moon().fill(look.moon).frame(width: 2 * r, height: 2 * r)
            }
        }
        .position(center)
    }
}

/// Fast schwarzes Display. Die App läuft weiter. Antippen macht es hell, ein Geräusch auch.
struct DimView: View {
    @Environment(Monitor.self) private var monitor
    /// Nur dann darf es dunkel bleiben. Auch beim Mithören macht ein Geräusch hell, bei jedem überwachten Babyphone.
    let isCalm: Bool
    let title: String
    @State private var before: CGFloat?
    private static let storeKey = "brightnessBefore"
    var body: some View {
        // ZStack statt Group: Sie bleibt auch leer bestehen, sonst käme die Helligkeit nicht zurück
        ZStack {
            if isCalm {
                Button { monitor.isDimmed = false } label: {
                    TimelineView(.everyMinute) { context in
                        let minute = Calendar.current.component(.minute, from: context.date)
                        VStack(spacing: 14) {
                            Moon().fill(Color.butter).frame(width: 44, height: 44)
                            Text(context.date.clock).font(.app(54, bold: true))
                            Text(title).font(.app(20))
                            if monitor.ringer.isSilent { Label("iPhone ist lautlos", systemImage: "bell.slash.fill").font(.app(18, bold: true)) }
                            Text("Display bleibt an. Antippen macht hell.").font(.app(16))
                        }
                        .multilineTextAlignment(.center)
                        .padding(.horizontal, 24)
                        .foregroundStyle(Color.muted)
                        .opacity(0.42)
                        // Jede Minute etwas anders, damit sich nichts einbrennt
                        .offset(x: CGFloat(minute % 7 - 3) * 8, y: CGFloat(minute % 11 - 5) * 14)
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                        .background(.black)
                    }
                    .contentShape(.rect)
                }
                .buttonStyle(.plain)
                .ignoresSafeArea()
                .accessibilityElement(children: .ignore)
                .accessibilityAddTraits(.isButton)
                .accessibilityLabel("Display ist abgedunkelt. \(title)")
                .accessibilityHint("Macht das Display wieder hell")
                // Ohne Ausblenden: Sonst liegt die Fläche noch kurz über den Knöpfen und schluckt den ersten Tipp
                .transition(.identity)
            }
        }
        .allowsHitTesting(isCalm)
        .onAppear { darken(isCalm) }
        .onChange(of: isCalm) { _, calm in darken(calm) }
        // Kommt auch beim Verlassen der App, denn die Helligkeit gilt für das ganze iPhone
        .onDisappear { darken(false) }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.willResignActiveNotification)) { _ in darken(false) }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in darken(isCalm) }
    }

    private func darken(_ on: Bool) {
        if on, before == nil {
            let old = UIScreen.main.brightness
            before = old
            UserDefaults.standard.set(Double(old), forKey: Self.storeKey)
            UIScreen.main.brightness = 0.01
        } else if !on, before != nil {
            Self.restoreBrightness()
            before = nil
        }
    }

    /// Auch beim Start der App: Wurde sie abgedunkelt beendet, bliebe das iPhone sonst dunkel
    static func restoreBrightness() {
        guard let old = UserDefaults.standard.object(forKey: storeKey) as? Double else { return }
        UIScreen.main.brightness = old
        UserDefaults.standard.removeObject(forKey: storeKey)
    }
}

struct OffSheet: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dynamicTypeSize) private var typeSize
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        ScrollView {
            VStack(spacing: 14) {
                Headline(title: "Überwachung beenden?", text: "Danach meldet sich „\(monitor.device?.title ?? "Babyphone")“ auf diesem iPhone nicht mehr."
                    + (monitor.others.isEmpty ? "" : " Die anderen werden weiter überwacht."), size: 32)
                    .padding(.bottom, 10)
                Button("Weiter überwachen") { dismiss() }
                    .buttonStyle(BigButtonStyle(fill: .ink, ink: .butter))
                Button("Überwachung beenden") {
                    monitor.stop()
                    dismiss()
                }
                .buttonStyle(QuietButtonStyle(ink: .danger))
            }
            .padding(24)
        }
        .scrollBounceBehavior(.basedOnSize)
        .foregroundStyle(Color.ink)
        .presentationDetents(typeSize.isAccessibilitySize ? [.large] : [.height(330), .large])
        .presentationBackground(Color.paper)
        .presentationCornerRadius(36)
    }
}

@MainActor func openAppSettings() {
    if let url = URL(string: UIApplication.openSettingsURLString) { UIApplication.shared.open(url) }
}
