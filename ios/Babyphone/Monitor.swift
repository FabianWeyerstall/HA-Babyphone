import CoreBluetooth
import Foundation
import Observation
import UIKit

/// Was für die ganze App gilt: Geräteliste, Auswahl, welche überwacht werden, Mithören, Display und Hintergrund.
/// Alles zu einem einzelnen Babyphone steht in `Watch`. Die Ansichten zeigen das ausgewählte.
@MainActor
@Observable
final class Monitor {
    typealias Link = Watch.Link

    private(set) var devices: [Babyphone]
    private(set) var selectedName: String? {
        didSet { UserDefaults.standard.set(selectedName, forKey: "selected") }
    }
    /// Diese Babyphones werden überwacht, auch wieder nach dem nächsten Öffnen der App
    private var monitored: Set<String> {
        didSet { UserDefaults.standard.set(monitored.sorted(), forKey: "monitored") }
    }
    /// Zu jedem Gerät genau eine, auch wenn sie gerade nicht läuft
    private var watches: [String: Watch] = [:]

    private(set) var isListening = false
    var volume: Double {
        didSet {
            audio.gain = volume
            UserDefaults.standard.set(volume, forKey: "volume")
        }
    }

    /// Schalter auf der Hauptseite: Das Display sperrt sich nicht, solange die App offen ist
    var keepAwake: Bool {
        didSet {
            UserDefaults.standard.set(keepAwake, forKey: "keepAwake")
            // Ist es gerade wegen einer Meldung hell, soll es danach nicht wieder dunkel werden
            if !keepAwake, isDimmed { isDimmed = false }
            applyKeepAwake()
        }
    }
    /// Abgedunkelt wird nur die Anzeige, alles andere läuft weiter.
    var isDimmed = false {
        didSet { applyKeepAwake() }
    }

    /// Liegt etwas über der Hauptseite? Dann sieht man das Orange bei einem Geräusch nicht, und das Banner muss kommen.
    @ObservationIgnored var hasSheet = false
    /// Das Babyphone wurde in den Einstellungen gewechselt, sie bleiben offen
    @ObservationIgnored private(set) var keepsSettings = false
    @ObservationIgnored var hasSetup = false { didSet { updateScan() } }
    /// Die Auswahl ist offen und zeigt auch, welche nicht überwachten eingeschaltet sind
    @ObservationIgnored var hasPicker = false { didSet { updateScan() } }
    /// Ist die Hauptseite wirklich zu sehen?
    var showsMainPage: Bool { !hasSheet && !hasSetup && !inBackground && !isDimmed }

    let bluetooth = BluetoothLink()
    let discovery = Discovery()
    @ObservationIgnored let linkLog = LinkLog()
    @ObservationIgnored private let audio = AudioOutput()
    @ObservationIgnored private let notifier = Notifier.shared
    @ObservationIgnored private var listenTask: Task<Void, Never>?
    @ObservationIgnored private(set) var inBackground = false
    @ObservationIgnored private var backgroundTask = UIBackgroundTaskIdentifier.invalid
    @ObservationIgnored private var backgroundCheck: Task<Void, Never>?
    var hasBackgroundTask: Bool { backgroundTask != .invalid }
    /// Läuft gerade „Bluetooth-Reichweite testen“?
    private(set) var range: RangeTest?
    @ObservationIgnored private var activity = LiveActivityController()
    /// Steht dieses iPhone auf lautlos oder sehr leise?
    let ringer = RingerCheck()
    @ObservationIgnored private var heardAudio = false
    @ObservationIgnored private var lastVoice = Date()
    @ObservationIgnored private var cleaners: [String: RestoreCleaner] = [:]

    init() {
        let devices = Storage.load([Babyphone].self, "devices") ?? []
        let d = UserDefaults.standard
        let selected = d.string(forKey: "selected")
        DeviceStore.migrate(to: (devices.first { $0.name == selected } ?? devices.first)?.name)
        self.devices = devices
        selectedName = selected
        monitored = Set(d.stringArray(forKey: "monitored") ?? [])
        volume = d.object(forKey: "volume") as? Double ?? 12
        keepAwake = d.bool(forKey: "keepAwake")
        audio.gain = volume
        for device in devices { watches[device.name] = Watch(name: device.name, app: self) }
        #if DEBUG
        // Für Tests mit dem simulierten Babyphone: -simName babyphone-simulator -simKey ... [-simHost 127.0.0.1]
        // Ein zweites mit -simName2 und so weiter
        for n in ["2", ""] {
            if let name = d.string(forKey: "simName" + n), let key = d.string(forKey: "simKey" + n) {
                add(name: name, key: key, host: d.string(forKey: "simHost" + n))
                if d.bool(forKey: "simBluetooth") { remember(bluetooth: true, for: name) }
            }
        }
        #endif
        notifier.isMonitoring = { [weak self] in self?.watches[$0]?.isRunning ?? false }
        notifier.isListeningInForeground = { [weak self] name in
            guard let self, self.watch?.name == name else { return false }
            return self.isListening && self.audio.isAudible && UIApplication.shared.applicationState == .active
        }
        notifier.showsSoundItself = { [weak self] name in
            guard let self, self.watch?.name == name else { return false }
            return !self.hasSheet && !self.hasSetup && !self.isListening
        }
    }

    /// Gleich nach dem Start der App. `restored`: Kennungen der Bluetooth-Verbindungen, wegen denen iOS sie geweckt hat.
    func launched(restored: [String]) {
        notifier.removeOld()
        for watch in watches.values where !monitored.contains(watch.name) { watch.notifier.clearMonitoring() }
        // Auch wenn iOS die App im Hintergrund per Bluetooth weckt, muss die Suche sofort wieder laufen
        if device != nil { bluetooth.start() }
        let live = restored.filter { $0.hasPrefix(LiveLink.restorePrefix) }
        // Verbindungen aus früheren Fassungen oder von Babyphones, die nicht mehr überwacht werden, hielte iOS sonst fest
        let current = Set(monitored.map(LiveLink.restoreID))
        var stale = Set(live).subtracting(current)
        if !UserDefaults.standard.bool(forKey: "oldRestoreCleaned") {
            UserDefaults.standard.set(true, forKey: "oldRestoreCleaned")
            if device != nil { stale.insert(LiveLink.restorePrefix) }
        }
        for id in stale { cleaners[id] = RestoreCleaner(id) }
        // Auch die Suche nach Babyphones in der Nähe weckt die App. Dann läuft sie, und die überwachten sollen es auch.
        if !restored.isEmpty { resumeInBackground() }
    }

    /// Unter derselben Kennung darf es nur eine Bluetooth-Verwaltung geben. Gleich legt LiveLink seine an.
    func releaseCleaner(for name: String) {
        cleaners.removeValue(forKey: LiveLink.restoreID(name))?.release()
    }

    // MARK: Das ausgewählte Babyphone

    var device: Babyphone? { devices.first { $0.name == selectedName } ?? devices.first }
    var watch: Watch? { device.flatMap { watches[$0.name] } }

    var link: Link { watch?.link ?? .off }
    var level: Double { watch?.level ?? 0 }
    var soundNow: Bool { watch?.soundNow ?? false }
    var threshold: Double { watch?.threshold ?? 60 }
    var gate: Bool { watch?.gate ?? false }
    var micFailed: Bool { watch?.micFailed ?? false }
    var history: [HistoryEntry] { watch?.history ?? [] }
    var night: NightLog? { watch?.night }
    var problem: String? { watch?.problem }
    var viaBluetooth: Bool { watch?.viaBluetooth ?? false }
    /// Bild und WireGuard gehen nur über WLAN
    var needsWifi: Bool { link != .connected || viaBluetooth }
    var portrait: UIImage? { watch?.portrait }
    /// Der Akku steht bei dem Gerät, in dem er steckt. Hat das Display hier keine eigene Seite, steht er in der
    /// Geräteliste, und beim Babyphone erst, wenn er schwach ist oder fehlt.
    var batteryNotes: [BatteryNote] {
        guard let watch else { return [] }
        let own = watch.batteries.filter { $0.id == "own" }.map { BatteryNote(id: "own", battery: $0, text: $0.text) }
        let shown = stations.compactMap { station -> BatteryNote? in
            let battery = station.battery
            if station.deviceName == watch.name, watch.link != .connected { return BatteryNote(id: station.id, battery: battery, text: battery.text) }
            guard station.deviceName == nil, station.babyName == watch.name, battery.isLow || battery.isMissing else { return nil }
            return BatteryNote(id: station.id, battery: battery, text: "\(battery.title): \(battery.text)")
        }
        return own + shown
    }
    /// Alle Displays, die gerade Elternstation bei einem Babyphone dieser App sind
    var stations: [ParentStation] {
        allWatches.flatMap { watch in
            watch.batteries.filter { $0.id != "own" }.map { battery in
                ParentStation(battery: battery, babyName: watch.name, babyTitle: watch.title,
                              deviceName: devices.first { battery.belongs(to: $0.name) }?.name)
            }
        }
    }
    /// Ist dieses Gerät gerade Elternstation? Sicher ist das nicht: Das andere Babyphone vergisst sie erst nach 30 Minuten.
    /// Darum darf es nur erklären, warum keine Verbindung besteht, und nie eine Warnung unterdrücken.
    func station(_ name: String) -> ParentStation? {
        guard watches[name]?.link != .connected else { return nil }
        return stations.first { $0.deviceName == name }
    }
    var shownStation: ParentStation? { device.flatMap { station($0.name) } }
    var wifiHint: String? { watch?.wifiHint }
    var wifiIsOutage: Bool { watch?.wifiIsOutage ?? false }
    var trail: [Double] { watch?.trail ?? [] }
    static var trailLength: Int { Watch.trailLength }
    var lastSound: HistoryEntry? { watch?.lastSound }
    var lostSince: Date? { watch?.lostSince }
    var calmSince: Date { watch?.calmSince ?? Date() }
    var worksWhenLocked: Bool { watch?.worksWhenLocked ?? false }
    func isNoisy(at now: Date) -> Bool { watch?.isNoisy(at: now) ?? false }
    func hasJustReported(at now: Date) -> Bool { watch?.hasJustReported(at: now) ?? false }
    func hasFreshSound(at now: Date) -> Bool { watch?.hasFreshSound(at: now) ?? false }
    func clearHistory() { watch?.clearHistory() }

    func setThreshold(_ value: Double) { watch?.setThreshold(value) }
    func setGate(_ on: Bool) async { await watch?.setGate(on) }
    func measureQuiet() async { await watch?.measureQuiet() }
    func setBluetooth(_ on: Bool) async { await watch?.setBluetooth(on) }
    private func current() throws -> Watch {
        guard let watch else { throw LinkError.closed }
        return watch
    }
    func wifiList() async throws -> WifiList { try await current().wifiList() }
    func addWifi(_ ssid: String, password: String) async throws { try await current().addWifi(ssid, password: password) }
    func scanWifi() async throws { try await current().scanWifi() }
    func removeWifi(_ ssid: String) async throws { try await current().removeWifi(ssid) }
    func tunnelStatus() async throws -> TunnelStatus { try await current().tunnelStatus() }
    func setTunnel(config: String) async throws { try await current().setTunnel(config: config) }
    func setTunnel(_ on: Bool) async throws { try await current().setTunnel(on) }
    func setTunnelHomes(_ names: [String]) async throws { try await current().setTunnelHomes(names) }
    func removeTunnel() async throws { try await current().removeTunnel() }
    func picture() async throws -> Data { try await current().picture() }
    func setPicture(_ jpeg: Data) async throws { try await current().setPicture(jpeg) }
    func removePicture() async throws { try await current().removePicture() }

    /// Zeigt ein anderes Babyphone. Welche überwacht werden, ändert sich dadurch nicht.
    /// `inSettings`: Die Einstellungen bleiben dabei offen.
    func select(_ name: String, inSettings: Bool = false) {
        guard name != device?.name, watches[name] != nil else { return }
        setListening(false)
        endRangeTest()
        keepsSettings = inSettings
        selectedName = name
    }

    // MARK: Alle Babyphones

    /// In der Reihenfolge der Geräteliste
    var allWatches: [Watch] { devices.compactMap { watches[$0.name] } }
    var running: [Watch] { allWatches.filter(\.isRunning) }
    /// Überwachte, die gerade nicht auf der Hauptseite sind
    var others: [Watch] { running.filter { $0 !== watch } }

    /// Kann Bluetooth auf diesem iPhone gerade überhaupt etwas melden?
    var bluetoothWorks: Bool {
        !bluetooth.isDenied && ![.poweredOff, .unauthorized, .unsupported].contains(bluetooth.power)
    }

    /// Ist ein Babyphone, das nicht überwacht wird, eingeschaltet? Zählt nur für genau diesen Namen.
    /// Nur das Bluetooth-Signal: Der Eintrag im WLAN kann nach dem Ausstecken noch lange stehen bleiben.
    /// Eine Elternstation (tdisplay-…) sendet dasselbe Einrichtungssignal und ist kein Babyphone.
    func isSeen(_ name: String, at now: Date) -> Bool {
        guard !name.hasPrefix("tdisplay-") else { return false }
        return bluetooth.found.contains { $0.name == name && now.timeIntervalSince($0.seen) < 15 }
    }

    /// Fürs Fehlerprotokoll: welches Babyphone, sobald es mehrere gibt
    func logTag(_ name: String) -> String {
        devices.count > 1 ? ", \(name.split(separator: "-").last ?? "")" : ""
    }

    // MARK: Abdunkeln

    /// Geht immer, auch bei einer Störung, die man gerade gesehen hat
    func dim() {
        for watch in running { watch.rememberForDim() }
        keepAwake = true  // sichtbar am Schalter: Gesperrt wäre es nicht abgedunkelt, sondern aus
        isDimmed = true
    }

    /// Nur, solange bei keinem überwachten etwas Neues ist
    func staysDark(at now: Date) -> Bool { running.allSatisfy { $0.staysDark(at: now) } }

    func noisyNames(at now: Date) -> [String] { running.filter { $0.isNoisy(at: now) }.map(\.name) }

    func dimSoundsOver(except noisy: [String]) {
        for watch in running where !noisy.contains(watch.name) { watch.dimSoundOver() }
    }

    // MARK: App geöffnet, verlassen, von iOS geweckt

    /// Beim Öffnen der App: Bluetooth, Mitteilung beim Einstecken und Überwachung
    func appBecameActive() {
        inBackground = false
        backgroundCheck?.cancel()
        endBackgroundTask()
        for watch in allWatches { watch.appBecameActive() }
        applyKeepAwake()
        activity.allowAgain()
        if !running.isEmpty { refreshActivity() }  // sonst endete sie, kurz bevor startSaved() sie wieder braucht
        discovery.start()
        notifier.clearPresence()
        guard device != nil else { return }
        bluetooth.start()
        bluetooth.scan(fast: needsFastScan)
        notifier.schedulePresence()
        if isListening { audio.ensureRunning() }
    }

    /// Alle überwachten machen weiter, auch wenn sich nur eines gemeldet hat
    private func resumeInBackground() {
        let names = monitored.filter { watches[$0] != nil }
        guard !names.isEmpty else { return }
        inBackground = true
        for name in names { watches[name]?.resumeInBackground() }
    }

    /// Ab hier hält iOS die App bald an. Verbindungen über WLAN enden dann. Über Bluetooth weckt das Babyphone sie wieder.
    /// Nur beim Mithören läuft sie weiter, weil dann wirklich Ton zu hören ist.
    func appWentToBackground() {
        inBackground = true
        isDimmed = false
        endRangeTest()
        applyKeepAwake()
        bluetooth.scan(fast: false)
        guard !running.isEmpty, backgroundTask == .invalid else { return }
        for watch in running { watch.appWentToBackground() }
        // Jedes einzeln prüfen: sofort, wenn Bluetooth steht, sonst nach 18 s, also kurz bevor „Keine Verbindung“ käme
        var open = running
        backgroundTask = UIApplication.shared.beginBackgroundTask { [weak self] in
            MainActor.assumeIsolated {
                self?.backgroundCheck?.cancel()
                for watch in open { watch.checkBackground() }
                open = []
                self?.endBackgroundTask()
            }
        }
        backgroundCheck = Task { [weak self] in
            for _ in 0..<18 {
                try? await Task.sleep(for: .seconds(1))
                guard !Task.isCancelled else { return }
                for watch in open where watch.bleUp { watch.checkBackground() }
                open.removeAll { $0.bleUp }
                if open.isEmpty { break }
            }
            for watch in open { watch.checkBackground() }
            open = []
            // Den Auftrag noch kurz halten, damit die Mitteilungen sicher ankommen
            try? await Task.sleep(for: .seconds(1))
            guard !Task.isCancelled else { return }
            self?.endBackgroundTask()
        }
    }

    private func endBackgroundTask() {
        linkLog.save()
        guard backgroundTask != .invalid else { return }
        UIApplication.shared.endBackgroundTask(backgroundTask)
        backgroundTask = .invalid
    }

    /// Die schnelle Suche kostet Strom und Funkzeit. Sie braucht es nur beim Einrichten, solange eine Verbindung fehlt
    /// und in der Auswahl, wenn dort steht, ob ein nicht überwachtes eingeschaltet ist.
    private var needsFastScan: Bool {
        !inBackground && (hasSetup || hasPicker && running.count < devices.count || running.contains { $0.link == .searching || $0.link == .lost })
    }

    func updateScan() {
        if bluetooth.isFastScan != needsFastScan { bluetooth.scan(fast: needsFastScan) }
    }

    private func applyKeepAwake() {
        UIApplication.shared.isIdleTimerDisabled = (keepAwake || isDimmed || range != nil) && !running.isEmpty && !inBackground
    }

    /// Eine Live-Aktivität für alle: Sie zeigt, was am wichtigsten ist
    func refreshActivity() {
        let states = running.compactMap { watch in watch.activityState().map { (watch: watch, state: $0) } }
        // Bei gleich wichtigen zählt das neueste, sonst verdeckte ein älteres Geräusch das jetzige beim anderen
        guard let top = states.min(by: { a, b in
            let (x, y) = (Self.rank(a.state.mood), Self.rank(b.state.mood))
            return x == y ? a.state.since > b.state.since : x < y
        }) else { return activity.end() }
        let calm = top.state.mood == .calm && states.count > 1
        activity.update(.init(
            mood: top.state.mood,
            since: calm ? states.map(\.state.since).max() ?? top.state.since : top.state.since,
            db: top.state.db,
            title: calm ? states.map(\.watch.title).formatted(.list(type: .and)) : top.watch.title,
            name: calm ? nil : top.watch.name,
            count: calm ? states.count : nil))
    }

    private static func rank(_ mood: WatchAttributes.Mood) -> Int {
        switch mood {
        case .sound: 0
        case .lost, .paused: 1
        case .mic, .listeningNoMic: 2
        case .searching: 3
        case .listening: 4
        case .calm: 5
        }
    }

    // MARK: Geräte

    /// Neu eingerichtete werden überwacht. Los geht es mit startSaved(), wenn das Einrichten so weit ist.
    func add(name: String, key: String, host: String? = nil) {
        Storage.setKey(key, for: name)
        if devices.contains(where: { $0.name == name }) {
            if let host { remember(host: host, for: name) }
        } else {
            devices.append(Babyphone(name: name, title: freeTitle("", for: name), lastHost: host))
            Storage.save(devices, "devices")
            watches[name] = Watch(name: name, app: self)
            monitored.insert(name)
        }
        select(name)
        if selectedName != name { selectedName = name }
    }

    func remember(host: String, for name: String) {
        guard let i = devices.firstIndex(where: { $0.name == name }), devices[i].lastHost != host else { return }
        let known = [devices[i].lastHost].compactMap(\.self) + (devices[i].olderHosts ?? [])
        devices[i].olderHosts = Array(known.filter { $0 != host }.prefix(4))
        devices[i].lastHost = host
        Storage.save(devices, "devices")
    }

    /// An dieser früheren Adresse wohnt inzwischen ein anderes Gerät
    func forget(olderHost host: String, for name: String) {
        guard let i = devices.firstIndex(where: { $0.name == name }), devices[i].olderHosts?.contains(host) == true else { return }
        devices[i].olderHosts?.removeAll { $0 == host }
        Storage.save(devices, "devices")
    }

    func remember(bluetooth on: Bool, for name: String) {
        guard let i = devices.firstIndex(where: { $0.name == name }), devices[i].bluetooth != on else { return }
        devices[i].bluetooth = on
        Storage.save(devices, "devices")
    }

    /// Bei der Einrichtung ohne WLAN eingeschaltet
    func bluetoothAllowed(for name: String) {
        remember(bluetooth: true, for: name)
        watches[name]?.bluetoothAllowed()
    }

    func rename(_ name: String, to title: String) {
        guard let i = devices.firstIndex(where: { $0.name == name }) else { return }
        let new = freeTitle(title, for: name)
        guard devices[i].title != new else { return }
        devices[i].title = new
        Storage.save(devices, "devices")
        watches[name]?.notifier.updateOfflineWarning(title: new)
        refreshActivity()
    }

    /// Leer wird zu "Babyphone". Heißt schon ein anderes so, kommt die Kennung dazu.
    private func freeTitle(_ wish: String, for name: String) -> String {
        let clean = String(wish.trimmingCharacters(in: .whitespacesAndNewlines).prefix(30))
        let title = clean.isEmpty ? "Babyphone" : clean
        let taken = devices.contains { $0.name != name && $0.title.caseInsensitiveCompare(title) == .orderedSame }
        return taken ? "\(title) \(name.split(separator: "-").last ?? "")" : title
    }

    func removeDevice() {
        guard let name = device?.name, let watch else { return }
        stop(name)
        watch.forget()
        Storage.setKey(nil, for: name)
        devices.removeAll { $0.name == name }
        watches[name] = nil
        Storage.save(devices, "devices")
        keepsSettings = !devices.isEmpty
        selectedName = devices.first?.name
    }

    // MARK: Überwachung

    /// Beim Öffnen der App: Genau die laufen wieder an, die überwacht werden sollen
    func startSaved() {
        for watch in allWatches where monitored.contains(watch.name) && !watch.isRunning { watch.start() }
        applyKeepAwake()
        refreshActivity()
    }

    /// Ohne Namen: das ausgewählte
    func start(_ name: String? = nil) {
        guard let name = name ?? device?.name, let watch = watches[name] else { return }
        monitored.insert(name)
        watch.start()
        applyKeepAwake()
        refreshActivity()
    }

    func stop(_ name: String? = nil) {
        guard let name = name ?? device?.name, let watch = watches[name] else { return }
        if watch === self.watch {
            endRangeTest()
            setListening(false)
        }
        monitored.remove(name)
        watch.stop()
        if running.isEmpty {
            backgroundCheck?.cancel()
            endBackgroundTask()
            isDimmed = false
        }
        applyKeepAwake()
        refreshActivity()
    }

    // MARK: Mithören, immer nur bei einem

    func ensureAudio() { audio.ensureRunning() }

    func playFromBluetooth(_ pcm: Data) {
        heardAudio = true
        lastVoice = Date()
        audio.play(pcm)
    }

    /// Alle Plätze sind belegt. Kam schon Ton, war es nur ein kurzer Aussetzer.
    func listeningRefused() {
        guard isListening, !heardAudio else { return }
        watch?.problem = LinkError.busy.errorDescription
        setListening(false)
    }

    func setListening(_ on: Bool) {
        guard on != isListening, watch != nil || !on else { return }
        if on { endRangeTest() }  // sonst ginge der Ton in die Messung
        isListening = on
        listenTask?.cancel()
        audio.resetVoice()
        if watch?.problem == Self.waitingToListen { watch?.problem = nil }
        if on, watch?.problem == LinkError.busy.errorDescription { watch?.problem = nil }  // neuer Versuch, die alte Absage gilt nicht mehr
        heardAudio = false
        guard on else {
            audio.stop()
            refreshActivity()
            return
        }
        if watch?.isRunning == false { start() }
        audio.start()
        refreshActivity()
        listenTask = Task { [weak self] in
            while !Task.isCancelled {
                let begin = Date()
                await self?.listenOnce()
                // Sofort wieder zu: Das Babyphone ist gerade knapp, dann nicht drängeln
                try? await Task.sleep(for: .milliseconds(self?.link == .connected && Date().timeIntervalSince(begin) < 1 ? 2500 : 800))
            }
        }
    }

    private static let waitingToListen = "Das Babyphone ist nicht erreichbar. Das Live-Mithören beginnt, sobald die Verbindung steht."

    /// Nach dem Tippen auf eine Mitteilung oder die Live-Aktivität. Bei einem Geräusch wird dort gleich mitgehört.
    func opened(_ name: String?, listen: Bool) {
        startSaved()
        guard let name, watches[name] != nil else { return }
        select(name)
        guard listen else { return }
        setListening(true)  // startet die Überwachung, falls nötig, und wartet selbst, bis die Verbindung steht
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(15))
            guard let self, self.isListening, let watch = self.watch, watch.name == name, watch.link != .connected else { return }
            watch.problem = Self.waitingToListen
        }
    }

    // MARK: Reichweite testen

    /// Misst über Bluetooth, auch wenn WLAN steht. Alarme kommen weiter über beide Wege.
    func startRangeTest() {
        guard range == nil else { return }
        #if DEBUG
        if let sample = UserDefaults.standard.string(forKey: "simRange") {
            range = .sample(sample)
            return
        }
        #endif
        guard let watch, device?.bluetooth == true else { return }
        setListening(false)
        start()
        let test = RangeTest()
        range = test
        applyKeepAwake()
        watch.startBluetooth(after: 0)
        test.run { [weak watch] silent in
            guard let watch else { return false }
            if silent { watch.live.setListening(true) }
            watch.live.readSignal()
            return watch.bleUp
        }
    }

    func endRangeTest() {
        guard let range else { return }
        range.stop()
        self.range = nil
        applyKeepAwake()
        watch?.endBluetoothTest()
    }

    private func listenOnce() async {
        guard let watch else { return }
        let live = watch.live
        if watch.viaBluetooth {
            live.setListening(true)
            lastVoice = Date()
            while !Task.isCancelled, watch.viaBluetooth {
                try? await Task.sleep(for: .milliseconds(300))
                // Kein Ton, z. B. weil alle Plätze belegt waren: noch einmal fragen
                if Date().timeIntervalSince(lastVoice) > 3 {
                    lastVoice = Date()
                    live.setListening(true)
                }
            }
            if range == nil || self.watch !== watch { live.setListening(false) }  // die Messung braucht den Ton weiter
            return
        }
        guard watch.link == .connected, let route = watch.route, let key = Storage.key(for: watch.name) else { return }
        let http = HTTPStream(route: route)
        var opened: Date?
        var failure: Error?
        defer {
            http.close()
            linkLog.add("Ton, \(route.label)" + logTag(watch.name), Task.isCancelled ? "von der App beendet" : http.reason(failure, silence: 4),
                        since: opened, inBackground: inBackground)
        }
        do {
            audio.resetVoice()
            var wav = WavStream()
            // Ältere Firmware übergeht den Zusatz und schickt PCM
            let stream = try await http.open(path: "/audio.wav?format=adpcm&app=\(Storage.appID)", key: key, idleTimeout: 4)
            opened = Date()
            for try await chunk in stream {
                guard !Task.isCancelled else { return }
                heardAudio = true
                let pcm = try wav.unpack(chunk)
                if !pcm.isEmpty { audio.play(pcm) }
            }
        } catch LinkError.busy where !heardAudio && !Task.isCancelled {
            failure = LinkError.busy
            // Nur beim ersten Versuch. Nach einem kurzen Aussetzer ist der eigene alte Platz noch einige Sekunden belegt.
            listeningRefused()
        } catch {
            failure = error  // Die Schleife in setListening versucht es erneut
        }
    }
}
