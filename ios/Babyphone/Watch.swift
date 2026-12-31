import Foundation
import Network
import Observation
import UIKit

/// Alles, was zu EINEM Babyphone gehört: Verbindung über WLAN und Bluetooth, Meldungen, Ausfälle, Verlauf.
/// Was die ganze App betrifft (Auswahl, Mithören, Hintergrund), steht in `Monitor`.
@MainActor
@Observable
final class Watch {
    enum Link: Equatable { case off, searching, connected, lost }

    let name: String
    @ObservationIgnored private unowned let app: Monitor

    private(set) var link: Link = .off {
        didSet {
            if link == .connected { dimKnowsLost = false } else if wifiState != nil { wifiState = nil }
            if link != .connected, !batteries.isEmpty { batteries = [] }  // beim Verbinden kommen sie neu
            app.updateScan()
        }
    }
    private(set) var isRunning = false
    private(set) var level: Double = 0
    private(set) var soundNow = false
    private(set) var threshold: Double = 60
    private(set) var gate = false
    /// Das Babyphone ist erreichbar, aber sein Mikrofon liefert nichts
    private(set) var micFailed = false
    /// Akkus der Elternstationen und des Babyphones selbst. Leer bei Firmware vor 4.7.0.
    private(set) var batteries: [DeviceBattery] = []
    /// Bild des Babyphones, aus der Kopie auf dem iPhone
    private(set) var portrait: UIImage?
    @ObservationIgnored private var portraitTask: Task<Void, Never>?
    /// Klappt das Laden nicht, nicht bei jeder Pegelzeile neu versuchen
    @ObservationIgnored private var portraitTried = Date.distantPast
    /// Wovor schon gewarnt wurde, je Gerät. Gespeichert: iOS kann die App jederzeit neu starten.
    @ObservationIgnored private var batteryStages: [String: Int] {
        didSet { store.set(batteryStages, "batteryStages") }
    }
    private(set) var history: [HistoryEntry]
    var problem: String?
    private(set) var searchingSince: Date?

    /// Verbunden, aber nicht über WLAN
    var viaBluetooth: Bool { bleUp && !wifiUp }
    /// Was das Babyphone über sein WLAN sagt. nil: ältere Firmware oder keine Verbindung.
    private var wifiState: WifiState?
    /// Hinweis auf der Hauptseite, wenn dem Babyphone das WLAN fehlt
    var wifiHint: String? { viaBluetooth ? wifiState?.hint : nil }
    var wifiIsOutage: Bool { wifiState?.isOutage == true }
    private(set) var wifiUp = false
    private(set) var bleUp = false

    /// Pegel der letzten Minuten, ein Wert je Sekunde (für die Landschaft)
    private(set) var trail: [Double] = []
    static let trailLength = 131
    /// Zuletzt gemeldetes Geräusch
    private(set) var lastSound: HistoryEntry?
    /// Älter klingelt nichts mehr, wie bei der Elternstation. Hält das Geräusch an, meldet es das Babyphone jede Minute neu.
    private static let alarmMaxAge: TimeInterval = 120
    /// Beim Verbinden nachgereicht und zu alt für einen Alarm
    @ObservationIgnored private var missed: [HistoryEntry] = []
    @ObservationIgnored private var missedTask: Task<Void, Never>?
    /// Seit wann überwacht wird
    private(set) var startedAt = Date()
    /// Seit wann die Verbindung fehlt
    private(set) var lostSince: Date? {
        didSet { store.set(lostSince, "lostSince") }
    }
    let night: NightLog

    /// Was beim Abdunkeln schon zu sehen war, macht das Display nicht gleich wieder hell. Erst etwas Neues.
    /// Jedes gilt nur, bis es einmal vorbei war.
    private var dimKnowsSound = false
    private var dimKnowsMic = false
    private var dimKnowsLost = false

    @ObservationIgnored private let store: DeviceStore
    @ObservationIgnored let live = LiveLink()
    @ObservationIgnored let notifier: DeviceNotifier
    @ObservationIgnored private var connectionTask: Task<Void, Never>?
    @ObservationIgnored private var heartbeatTask: Task<Void, Never>?
    @ObservationIgnored private var bluetoothTask: Task<Void, Never>?
    /// Vergebliche Versuche über WLAN hintereinander. Ein knappes Babyphone braucht dann etwas Ruhe.
    @ObservationIgnored private var failedTries = 0
    /// „Überwachung pausiert“ ist gemeldet. Das gilt, bis die App geöffnet wird oder Bluetooth steht.
    /// Gespeichert: Weckt ein anderes Babyphone die App, soll dieses nicht zusätzlich „Keine Verbindung“ melden.
    private(set) var isPaused: Bool {
        didSet { store.set(isPaused, "paused") }
    }
    /// WLAN nur, solange die App wirklich läuft. Verbände sie sich beim kurzen Wecken darüber, wäre die Warnung gelöscht,
    /// und angehalten käme nie mehr etwas.
    private var skipsWifi: Bool { inBackground && !app.isListening && (bleUp || isPaused || !app.hasBackgroundTask) }
    @ObservationIgnored private var lastSignOfLife = Date.distantPast
    @ObservationIgnored private var lastWifiLine = Date.distantPast
    @ObservationIgnored private var lastBluetoothLine = Date.distantPast
    @ObservationIgnored private var bluetoothSince: Date?
    @ObservationIgnored private var wifiStream: HTTPStream?
    @ObservationIgnored private var lastTrail = Date.distantPast
    @ObservationIgnored private(set) var route: Route?
    @ObservationIgnored private var offlineReported = false
    /// Der Ausfall steht schon im Verlauf. Öffnet man die App währenddessen, warnt sie erneut, aber es bleibt derselbe.
    /// Gespeichert wie `lostSince`: iOS kann die App mitten im Ausfall neu starten.
    @ObservationIgnored private var outageLogged: Bool {
        didSet { store.set(outageLogged, "outageLogged") }
    }
    /// Dieser WLAN-Ausfall ist gemeldet oder war auf der Hauptseite zu sehen
    @ObservationIgnored private var wifiOutageKnown: Bool {
        didSet { store.set(wifiOutageKnown, "wifiOutageKnown") }
    }
    /// Dafür kam eine Mitteilung
    @ObservationIgnored private var wifiWarned: Bool {
        didSet { store.set(wifiWarned, "wifiWarned") }
    }
    @ObservationIgnored private var dropouts = Dropouts()
    /// Beides gespeichert: Weckt iOS die App neu, soll kein Geräusch fehlen und keines doppelt kommen
    @ObservationIgnored private var boot: String {
        didSet { store.set(boot, "boot") }
    }
    @ObservationIgnored private var lastEventID: Int {
        didSet { store.set(lastEventID, "lastEvent") }
    }
    @ObservationIgnored private var pendingThreshold: Date?
    /// Schon laut, aber noch nicht gemeldet. Einmal festgehalten, damit nicht jeder Pegel eine neue Fassung auslöst.
    @ObservationIgnored private var loudStart: (date: Date, db: Double)?

    var device: Babyphone? { app.devices.first { $0.name == name } }
    var title: String { device?.title ?? "Babyphone" }
    /// Wird gerade bei diesem mitgehört?
    var isListening: Bool { app.isListening && isShown }
    /// Das Babyphone der Hauptseite
    private var isShown: Bool { app.watch === self }
    private var inBackground: Bool { app.inBackground }
    private var range: RangeTest? { isShown ? app.range : nil }
    private var discovery: Discovery { app.discovery }

    init(name: String, app: Monitor) {
        self.name = name
        self.app = app
        let store = DeviceStore(name: name)
        self.store = store
        history = Storage.load([HistoryEntry].self, store.key("history")) ?? []
        night = NightLog(name: name)
        notifier = DeviceNotifier(name: name)
        isPaused = store.bool("paused")
        outageLogged = store.bool("outageLogged")
        wifiOutageKnown = store.bool("wifiOutageKnown")
        wifiWarned = store.bool("wifiWarned")
        batteryStages = store.value("batteryStages") ?? [:]
        portrait = store.picture.flatMap(UIImage.init)
        boot = store.value("boot") ?? ""
        lastEventID = store.value("lastEvent") ?? 0
        lastSound = history.first { $0.kind == .sound }
        notifier.isMonitoring = { [weak self] in self?.isRunning ?? false }
        live.onLine = { [weak self] event in
            guard let self, self.isRunning, let device = self.device else { return }
            self.lastBluetoothLine = Date()
            self.handle(event, http: nil, route: nil, device: device)
        }
        live.onSignal = { [weak self] dbm in self?.range?.received(strength: Double(dbm)) }
        live.onAudio = { [weak self] pcm in
            guard let self else { return }
            if let range = self.range { return range.received(samples: pcm.count / 2) }
            guard self.isListening, self.viaBluetooth else { return }
            self.app.playFromBluetooth(pcm)
        }
        live.onLost = { [weak self] in
            guard let self, self.bleUp, let device = self.device else { return }
            self.bluetoothDown("verloren")
            // War die App angehalten, steht WLAN hier noch auf "verbunden", obwohl längst nichts mehr kommt
            if self.wifiUp, Date().timeIntervalSince(self.lastWifiLine) < 5 { return }
            self.dropWifi()
            self.connectionLost(device)
        }
        live.onRefused = { [weak self] reason in self?.bluetoothRefused(reason) }
    }

    // MARK: Zustand für die Anzeige

    /// Gerade laut oder in den letzten Sekunden gemeldet. Das Testgeräusch der Taste kommt nur als Meldung.
    func isNoisy(at now: Date) -> Bool {
        link == .connected && (soundNow || hasJustReported(at: now))
    }

    func hasJustReported(at now: Date) -> Bool {
        lastSound.map { now.timeIntervalSince($0.date) < 10 } ?? false
    }

    /// Gehört das letzte gemeldete Geräusch zum jetzigen? Andauerndes wird jede Minute neu gemeldet.
    func hasFreshSound(at now: Date) -> Bool {
        lastSound.map { now.timeIntervalSince($0.date) <= 90 } ?? false
    }

    /// Seit wann es ruhig ist
    var calmSince: Date {
        guard let last = lastSound?.date, last > startedAt else { return startedAt }
        return last
    }

    /// Kann es sich auch bei gesperrtem iPhone melden?
    var worksWhenLocked: Bool { device?.bluetooth == true && app.bluetoothWorks }

    struct Status: Equatable {
        enum Kind: Int { case sound, lost, paused, mic, searching, connected, off }
        let kind: Kind
        let text: String
        /// Das muss man auch sehen, wenn gerade ein anderes Babyphone gezeigt wird
        var isUrgent: Bool { kind.rawValue <= Kind.mic.rawValue }
    }

    /// Eine Zeile für die Auswahl, immer mit Worten und nie nur als Farbe
    func status(at now: Date) -> Status {
        if !isRunning, let station = app.station(name) { return Status(kind: .off, text: "Elternstation von „\(station.babyTitle)“") }
        if isRunning, isPaused { return Status(kind: .paused, text: "Überwachung pausiert") }
        switch link {
        case .off: return Status(kind: .off, text: app.isSeen(name, at: now) ? "Überwachung aus, eingeschaltet" : "Überwachung aus")
        case .searching: return Status(kind: .searching, text: "Verbinde …")
        case .lost: return Status(kind: .lost, text: "Keine Verbindung")
        case .connected:
            if isNoisy(at: now) { return Status(kind: .sound, text: "Geräusch") }
            if micFailed { return Status(kind: .mic, text: "Verbunden, Mikrofon ohne Ton") }
            return Status(kind: .connected, text: "Verbunden")
        }
    }

    /// Für die Live-Aktivität. nil: wird nicht überwacht.
    func activityState() -> (mood: WatchAttributes.Mood, since: Date, db: Double?)? {
        guard isRunning else { return nil }
        if isPaused { return (.paused, lostSince ?? Date(), nil) }
        let recent = lastSound.map { Date().timeIntervalSince($0.date) < 60 } ?? false
        let unreported = link == .connected && soundNow && !hasFreshSound(at: Date())
        if !unreported { loudStart = nil } else if loudStart == nil { loudStart = (Date(), level) }
        switch link {
        case .off: return nil
        case .searching: return (.searching, lostSince ?? Date(), nil)
        case .lost: return (.lost, lostSince ?? Date(), nil)
        case .connected:
            if isListening { return (micFailed ? .listeningNoMic : .listening, Date(), nil) }
            if micFailed { return (.mic, Date(), nil) }
            if let loudStart { return (.sound, loudStart.date, loudStart.db) }
            if soundNow || recent, let lastSound { return (.sound, lastSound.date, lastSound.db) }
            return (.calm, calmSince, nil)
        }
    }

    // MARK: Abdunkeln

    func rememberForDim() {
        dimKnowsSound = isNoisy(at: Date())
        dimKnowsMic = micFailed
        dimKnowsLost = link == .lost
    }

    /// Das Geräusch ist vorbei, das nächste macht wieder hell
    func dimSoundOver() { dimKnowsSound = false }

    /// Darf das Display dunkel bleiben? Was beim Abdunkeln schon zu sehen war, zählt nicht als neue Störung.
    func staysDark(at now: Date) -> Bool {
        guard isRunning else { return true }
        if isNoisy(at: now), !dimKnowsSound { return false }
        if link == .connected, micFailed, !dimKnowsMic { return false }
        return link != .lost || dimKnowsLost
    }

    // MARK: App geöffnet, verlassen, von iOS geweckt

    func appBecameActive() {
        if isRunning, link != .connected {
            // Unten verschwinden die Warnungen samt Wiederholungen. Kommt keine Verbindung zustande, muss es neu warnen.
            offlineReported = false
            link = .searching
            searchingSince = Date()
            if isPaused {
                lostSince = Date()  // die Pause war gemeldet und zählt nicht als Ausfall
                if !outageLogged { _ = notifier.takeOfflineShown() }
            } else if let lostSince, Date().timeIntervalSince(lostSince) > 20 {
                logOutage(since: lostSince)  // war die App angehalten, hat iOS schon gewarnt
            }
        }
        isPaused = false
        if wifiUp { restBluetooth() } else { live.setQuiet(false) }
        notifier.cancelPaused()
        notifier.cancelOfflineWarnings()  // gesehen, also nicht weiter wiederholen
    }

    /// iOS hat die App im Hintergrund neu gestartet, weil sich dieses oder ein anderes Babyphone per Bluetooth meldet
    func resumeInBackground() {
        live.setQuiet(true)
        start(resuming: true)
        // Kommt gleich keine Verbindung zustande, warnt iOS. Läuft der Ausfall schon länger, ist das bereits geplant.
        if let device, !isPaused, !notifier.offlinePlanned { notifier.offline(title: device.title, after: 20, onlyBluetooth: true) }
        startBluetooth(after: 0)
    }

    func appWentToBackground() {
        live.setQuiet(true)
        startBluetooth(after: 0)
    }

    /// Kommt über Bluetooth nichts zustande, ist die Überwachung ab jetzt blind. Das muss man wissen.
    func checkBackground() {
        guard inBackground, isRunning, !app.isListening, let device else { return }
        if bleUp {
            dropWifi()  // endet beim Anhalten ohnehin, und dann bliebe unklar, worüber noch etwas kommt
            notifier.pushBackStalledWarning(title: title)
        } else {
            isPaused = true
            dropWifi()
            link = .searching
            lostSince = Date()
            lastSignOfLife = .distantPast
            soundNow = false
            notifier.cancelOfflineWarnings()  // „Überwachung pausiert“ sagt alles, auch statt der Wiederholungen
            notifier.paused(title: device.title, bluetoothOff: !worksWhenLocked)
            refreshActivity()
        }
    }

    private func bluetoothDown(_ why: String) {
        guard bleUp else { return }
        bleUp = false
        linkLog.add("Bluetooth" + app.logTag(name), why, since: bluetoothSince, inBackground: inBackground)
    }

    private func dropWifi() {
        wifiUp = false
        route = nil
        wifiStream?.close()
        wifiStream = nil
    }

    // MARK: Überwachung

    /// `resuming`: iOS hat die App nach einer Meldung neu gestartet. Die Meldung selbst ist dann schon einige Sekunden alt.
    func start(resuming: Bool = false) {
        guard !isRunning, device != nil else { return }
        app.releaseCleaner(for: name)
        isRunning = true
        // Nach einem Neustart durch iOS gilt der alte Beginn weiter, sonst fehlten Geräusche von davor
        startedAt = resuming ? store.value("startedAt") ?? Date().addingTimeInterval(-120) : Date()
        store.set(startedAt, "startedAt")
        lostSince = resuming ? store.value("lostSince") ?? Date() : Date()
        searchingSince = Date()
        offlineReported = false
        if !resuming {
            outageLogged = false
            isPaused = false
            wifiOutageKnown = false
            wifiWarned = false
            boot = ""
            lastEventID = 0
            // Nicht beim Wecken durch iOS: Das Löschen läuft verzögert und träfe die gleich danach geplante Warnung
            notifier.cancelOfflineWarnings()
            _ = notifier.takeOfflineShown()
        }
        link = .searching
        problem = nil
        dropouts = Dropouts()
        failedTries = 0
        refreshActivity()
        connectionTask = Task { [weak self] in
            while !Task.isCancelled {
                await self?.connectOnce()
                // Steht Bluetooth, genügt es, ab und zu nach dem WLAN zu sehen
                try? await Task.sleep(for: .seconds(self?.viaBluetooth == true ? 15 : min(4, 1 + (self?.failedTries ?? 0))))
            }
        }
        startBluetooth(after: 3)
        heartbeatTask = Task { [weak self] in
            var tick = 0
            while !Task.isCancelled {
                self?.heartbeat(tick)
                tick += 1
                try? await Task.sleep(for: .seconds(5))
            }
        }
    }

    func stop() {
        connectionTask?.cancel()
        heartbeatTask?.cancel()
        bluetoothTask?.cancel()
        live.stop()
        bluetoothDown("Überwachung beendet")
        wifiUp = false
        isRunning = false
        isPaused = false
        trail = []
        link = .off
        route = nil
        soundNow = false
        micFailed = false
        dimKnowsSound = false
        dimKnowsMic = false
        dimKnowsLost = false
        searchingSince = nil
        lostSince = nil
        outageLogged = false
        wifiOutageKnown = false
        wifiWarned = false
        batteryStages = [:]
        night.save()
        notifier.clearMonitoring()
    }

    /// Das Babyphone wird von diesem iPhone entfernt
    func forget() {
        stop()
        LiveLink.forget(name)
        night.delete()
        portraitTask?.cancel()
        store.removeAll()
    }

    private func heartbeat(_ tick: Int) {
        guard isRunning else { return }
        if isListening { app.ensureAudio() }
        // Im Hintergrund zählt nur, was wirklich vom Babyphone ankommt (signOfLife)
        if tick % 4 == 0, !inBackground || app.isListening { notifier.pushBackStalledWarning(title: title) }
        if tick % 3 == 0 { refreshActivity() }
        // Im Hintergrund warnt iOS nach 20 s. Vorher darf der Ausfall nicht als gemeldet gelten.
        let patience: TimeInterval = inBackground && !app.isListening ? 20 : 15
        if link != .connected, !isPaused, let since = searchingSince, !offlineReported, Date().timeIntervalSince(since) > patience, let device {
            offlineReported = true
            link = .lost
            logOutage(since: lostSince ?? since)
            if !notifier.offlinePlanned { notifier.offline(title: device.title, onlyBluetooth: inBackground && !app.isListening) }
            refreshActivity()
        }
    }

    private func logOutage(since: Date) {
        guard !outageLogged else { return }
        outageLogged = true
        log(.init(kind: .offline, date: since))
    }

    /// Jede Zeile vom Babyphone schiebt die Warnung „Überwachung unterbrochen“ hinaus
    private func signOfLife() {
        guard Date().timeIntervalSince(lastSignOfLife) > 12 else { return }
        lastSignOfLife = Date()
        if inBackground {
            notifier.pushBackStalledWarning(title: title)
            refreshActivity()
        }
    }

    /// Zuerst: gefunden im WLAN, dann die letzte Adresse im WLAN
    private func routes(for device: Babyphone) -> [Route] {
        var list: [Route] = []
        if let e = discovery.endpoints[device.name] { list.append(Route(endpoint: e, wifiOnly: true)) }
        if let host = device.lastHost { list.append(Route(host: host, wifiOnly: true)) }
        return list
    }

    /// Hat das nicht geklappt: letzte Adresse über einen anderen Weg (z. B. VPN nach Hause), frühere Adressen (anderer Ort)
    /// und der Gerätename. Manche Router lassen die Suche nicht von einem WLAN ins andere, einzelne Adressen aber schon.
    private func otherRoutes(for device: Babyphone) -> [Route] {
        let older = device.olderHosts ?? []
        return [device.lastHost].compactMap(\.self).map { Route(host: $0, wifiOnly: false) }
            + older.map { Route(host: $0, wifiOnly: true) } + older.map { Route(host: $0, wifiOnly: false) }
            + [Route(host: device.name + ".local", wifiOnly: true)]
    }
    /// Antwortete zuletzt, war aber nicht das Babyphone. Eine Runde auslassen, sonst käme es den anderen immer zuvor.
    @ObservationIgnored private var wrongTurn: NWEndpoint?

    private func connectOnce() async {
        guard let device else { return }
        if skipsWifi { return }
        guard let key = Storage.key(for: device.name) else {
            // Kommt vor, wenn die App mit einer anderen Signatur neu installiert wurde
            problem = LinkError.badKey.errorDescription
            return
        }
        discovery.start()
        // Bonjour kurz Zeit geben, sonst kostet eine veraltete Adresse viele Sekunden
        for _ in 0..<15 where discovery.endpoints[device.name] == nil {
            try? await Task.sleep(for: .milliseconds(100))
        }
        var candidates = routes(for: device)
        let known = candidates.count
        failedTries += 1
        var next = 0
        while next <= known {
            if next == known {
                // Alle übrigen gleichzeitig fragen. Nacheinander dauerte jede tote Adresse 5 Sekunden.
                guard let found = await Route.firstAnswering(otherRoutes(for: device).filter { $0.endpoint != wrongTurn }) else {
                    wrongTurn = nil
                    if !Task.isCancelled { linkLog.add("Meldungen, frühere Adressen" + app.logTag(name), "keine Antwort beim Verbinden", inBackground: inBackground) }
                    break
                }
                candidates.append(found)
                wrongTurn = found.endpoint
            }
            let candidate = candidates[next]
            next += 1
            guard !Task.isCancelled, !skipsWifi else { return }
            let http = HTTPStream(route: candidate)
            defer { http.close() }
            var opened: Date?
            var failure: Error?
            do {
                let stream = try await http.open(path: "/events?app=\(Storage.appID)", key: key)
                try Task.checkCancellation()
                opened = Date()
                wrongTurn = nil
                wifiStream = http
                try await read(stream, http: http, route: candidate, device: device)
            } catch {
                failure = error  // nächster Weg oder nächster Versuch
            }
            // dropWifi() hat den Strom schon weggelegt, dann war es die App selbst
            let byApp = Task.isCancelled || opened != nil && wifiStream !== http
            linkLog.add("Meldungen, \(candidate.label)" + app.logTag(name), byApp ? "von der App beendet" : http.reason(failure, silence: 6),
                        since: opened, inBackground: inBackground)
            if !Task.isCancelled, let error = failure as? LinkError, error.isRejected, let host = candidate.host,
               device.olderHosts?.contains(host) == true {
                // Dort wohnt jetzt ein anderes Babyphone. Mit dem eigenen Schlüssel ist alles in Ordnung.
                app.forget(olderHost: host, for: name)
            } else if !Task.isCancelled, let error = failure as? LinkError, error.isRejected {
                problem = error.errorDescription
                try? await Task.sleep(for: .seconds(15))  // nicht in die Sperre des Babyphones laufen
            }
            // Beendet oder neu gestartet: Der Zustand gehört schon der neuen Verbindung
            guard !Task.isCancelled else { return }
            if wifiUp {
                wifiUp = false
                failedTries = 0
                self.route = nil
                live.setQuiet(inBackground)  // steht Bluetooth noch, übernimmt es sofort
                if bleUp { checkBluetooth(device) } else { connectionLost(device) }
                return
            }
        }
        // Bonjour meldet nach einem WLAN-Wechsel manchmal nichts mehr
        if let since = lostSince, Int(Date().timeIntervalSince(since)) % 60 > 50 { discovery.restart() }
    }

    /// WLAN ist weg, Bluetooth gilt noch als verbunden. Ist das Babyphone ganz aus, merkt iOS das erst nach Sekunden.
    /// Kommt darüber nicht gleich etwas an, zählt der Ausfall ab jetzt, sonst käme die Warnung zu spät.
    private func checkBluetooth(_ device: Babyphone) {
        guard !inBackground else { return }
        let since = Date()
        bluetoothTask?.cancel()
        bluetoothTask = Task { [weak self] in
            try? await Task.sleep(for: .seconds(4))
            guard !Task.isCancelled, let self, self.isRunning, self.bleUp, !self.wifiUp, self.lastBluetoothLine < since else { return }
            self.live.stop()
            self.bluetoothDown("stumm nach WLAN-Ausfall")
            self.connectionLost(device, since: since)
        }
    }

    private func connectionLost(_ device: Babyphone, since: Date = Date()) {
        guard isRunning else { return }
        link = .searching
        lostSince = since
        searchingSince = since
        soundNow = false
        refreshActivity()
        if inBackground {
            // iOS hält die App gleich wieder an, deshalb jetzt schon planen
            notifier.cancelStalledWarning()
            lastSignOfLife = .distantPast  // nach dem Neuverbinden gleich wieder planen
            if !app.isListening { notifier.offline(title: device.title, after: 20, onlyBluetooth: true) }
        }
        if dropouts.add(Date()) {
            log(.init(kind: .unstable, date: Date()))
            notifier.unstable(title: device.title)
        }
        startBluetooth(after: 3)
    }

    /// Bei offener App hat WLAN Vorrang, Bluetooth kommt nur dazu, wenn das Babyphone darüber nicht zu erreichen ist.
    /// Im Hintergrund und beim Testen der Reichweite braucht es Bluetooth immer.
    func startBluetooth(after seconds: Double) {
        bluetoothTask?.cancel()
        live.setQuiet(inBackground)
        bluetoothTask = Task { [weak self] in
            if seconds > 0 { try? await Task.sleep(for: .seconds(seconds)) }
            guard !Task.isCancelled, let self, self.isRunning, !self.wifiUp || self.inBackground || self.range != nil,
                  let device = self.device, device.bluetooth == true, let key = Storage.key(for: device.name) else { return }
            self.live.start(name: device.name, key: key)
        }
    }

    /// WLAN steht wieder. Bluetooth bleibt noch eine Minute ruhig verbunden: Bei wackligem WLAN kostet jedes neue
    /// Verbinden das Babyphone Funkzeit und Speicher.
    private func restBluetooth() {
        bluetoothTask?.cancel()
        live.setQuiet(true)
        bluetoothTask = Task { [weak self] in
            try? await Task.sleep(for: .seconds(60))
            // Stockt das WLAN gerade, Bluetooth nicht ausgerechnet jetzt trennen
            while !Task.isCancelled, let self, self.wifiUp, Date().timeIntervalSince(self.lastWifiLine) > 2 {
                try? await Task.sleep(for: .seconds(1))
            }
            guard !Task.isCancelled, let self, self.wifiUp, !self.inBackground, self.range == nil else { return }
            self.live.stop()
            self.live.setQuiet(false)
            self.bluetoothDown("WLAN genügt")
        }
    }

    private func bluetoothRefused(_ reason: LiveLink.Refusal) {
        if bleUp, let device {
            bluetoothDown("abgelehnt")
            if !wifiUp { connectionLost(device) }
        }
        switch reason {
        case .off:
            bluetoothTask?.cancel()
            if let device { app.remember(bluetooth: false, for: device.name) }
        case .badKey:
            problem = LinkError.badKey.errorDescription
            startBluetooth(after: 60)
        }
    }

    private func read(_ stream: AsyncThrowingStream<Data, Error>, http: HTTPStream, route: Route, device: Babyphone) async throws {
        var buffer = Data()
        let decoder = JSONDecoder()
        for try await chunk in stream {
            buffer.append(chunk)
            while let nl = buffer.firstIndex(of: 10) {
                let line = buffer[buffer.startIndex..<nl]
                buffer = Data(buffer[(nl + 1)...])
                guard let event = try? decoder.decode(EventLine.self, from: line) else { continue }
                lastWifiLine = Date()
                handle(event, http: http, route: route, device: device)
            }
        }
        throw LinkError.closed
    }

    private func handle(_ e: EventLine, http: HTTPStream?, route: Route?, device: Babyphone) {
        // Späte Zeile nach dem Ausschalten
        guard isRunning else { return }
        // Nach dem Umbenennen gilt der neue Name sofort, nicht erst bei der nächsten Verbindung
        let device = self.device ?? device
        switch e.type {
        case "hello":
            guard e.name == device.name else {
                http?.close()  // an dieser Adresse wohnt ein anderes Gerät
                return
            }
            if e.boot != boot {
                boot = e.boot ?? ""
                lastEventID = 0
            }
            if let route {
                self.route = route
                wifiUp = true
                if !inBackground, range == nil {
                    restBluetooth()
                }
            } else {
                if !bleUp {
                    bleUp = true
                    bluetoothSince = Date()
                    linkLog.add("Bluetooth" + app.logTag(name), "steht", inBackground: inBackground)
                }
                isPaused = false
                notifier.cancelPaused()
            }
            // War die App angehalten, hat iOS die geplante Warnung schon gezeigt
            if inBackground, let since = lostSince, Date().timeIntervalSince(since) > 20, !offlineReported {
                logOutage(since: since)
            }
            offlineReported = false
            notifier.cancelOfflineWarnings()
            link = .connected
            lostSince = nil
            searchingSince = nil
            problem = nil
            if let host = http?.remoteHost { app.remember(host: host, for: name) }
            if outageLogged {
                outageLogged = false
                log(.init(kind: .online, date: Date()))
            }
            if notifier.takeOfflineShown() { notifier.online(title: device.title) }
            signOfLife()
            refreshActivity()
        case "sound":
            guard let id = e.id, id > lastEventID, let db = e.db else { return }
            lastEventID = id
            let age = (e.age_ms ?? 0) / 1000
            let date = Date().addingTimeInterval(-age)
            // Was vor dem Start der Überwachung war, ist kein Alarm mehr
            guard date > startedAt.addingTimeInterval(-2) else { return }
            let entry = HistoryEntry(kind: .sound, date: date, db: db)
            lastSound = entry
            log(entry)
            night.add(db, at: date)
            refreshActivity()
            if age > Self.alarmMaxAge {
                reportMissed(entry)
            } else {
                notifier.sound(name: device.name, title: device.title, db: db, date: date)
            }
        case "level":
            signOfLife()
            level = e.db ?? level
            remember(level: level)
            // Nur bei echter Änderung setzen: Jede Zuweisung zeichnet die Auswahl neu und kann einen Tipp verschlucken
            let sound = e.sound ?? false
            if soundNow != sound {
                soundNow = sound
                refreshActivity()
            }
            if let new = e.gate, new != gate { gate = new }
            if let on = e.ble { app.remember(bluetooth: on, for: name) }
            // Über Bluetooth erfährt die App die Adresse auch dann, wenn sie das Babyphone im WLAN nicht findet
            if http == nil, let ip = e.ip { app.remember(host: ip, for: name) }
            updateWifi(e.wifi.map(WifiState.init(line:)), title: device.title)
            updatePortrait(version: e.pic)
            updateMic(failed: e.mic.map { $0 != "ok" } ?? false, title: device.title)
            // Während am Regler gezogen wird, nicht auf den alten Wert zurückspringen
            if pendingThreshold.map({ Date().timeIntervalSince($0) > 2 }) ?? true {
                if let new = e.threshold, new != threshold { threshold = new }
            }
        case "battery":
            updateBatteries(e.list ?? [], title: device.title)
        case "busy":
            if let range { return range.busy() }
            if isListening { app.listeningRefused() }
        default:
            break
        }
    }

    /// Die alten Meldungen kommen in einem Rutsch. Daraus wird eine einzige, ohne Ton.
    private func reportMissed(_ entry: HistoryEntry) {
        missed.append(entry)
        missedTask?.cancel()
        missedTask = Task { [weak self] in
            try? await Task.sleep(for: .seconds(1))
            guard !Task.isCancelled, let self else { return }
            if self.isRunning, let last = self.missed.last { self.notifier.missed(title: self.title, count: self.missed.count, last: last) }
            self.missed = []
        }
    }

    private func remember(level: Double) {
        let now = Date()
        night.add(level, at: now)
        guard !inBackground else { return }
        if now.timeIntervalSince(lastTrail) < 0.95, let last = trail.last {
            trail[trail.count - 1] = max(last, level)  // zwei Werte je Sekunde, der lautere zählt
            return
        }
        lastTrail = now
        trail.append(level)
        if trail.count > Self.trailLength { trail.removeFirst(trail.count - Self.trailLength) }
    }

    /// Je WLAN-Ausfall höchstens eine Mitteilung, und keine, wenn der Hinweis auf der Hauptseite schon zu sehen war
    private func updateWifi(_ new: WifiState?, title: String) {
        if new != wifiState { wifiState = new }
        if new == .ok {
            wifiOutageKnown = false
            if wifiWarned {
                wifiWarned = false
                notifier.wifiBack(title: title)
            }
        } else if let new, new.isOutage, let hint = wifiHint, !wifiOutageKnown {
            wifiOutageKnown = true
            if !isShown || !app.showsMainPage {
                wifiWarned = true
                notifier.wifiLost(title: title, hint: hint)
            }
        }
    }

    /// Holt das Bild, wenn es im Babyphone ein anderes ist als hier
    private func updatePortrait(version: String?) {
        guard let version, version != store.value("pictureVersion") else { return }
        if version.isEmpty { return keepPortrait(nil, version: "") }
        guard route != nil, !inBackground, portraitTask == nil, Date().timeIntervalSince(portraitTried) > 20 else { return }  // über Bluetooth gibt es keine Bilder
        portraitTried = Date()
        portraitTask = Task {
            defer { portraitTask = nil }
            guard let jpeg = try? await picture(), UIImage(data: jpeg) != nil, !Task.isCancelled else { return }
            keepPortrait(jpeg, version: version)
        }
    }

    /// `version` nil: selbst gerade geändert. Die neue Prüfsumme nennt das Babyphone gleich.
    private func keepPortrait(_ jpeg: Data?, version: String?) {
        store.picture = jpeg
        store.set(version, "pictureVersion")
        portrait = jpeg.flatMap(UIImage.init)
    }

    private func updateBatteries(_ new: [DeviceBattery], title: String) {
        if new != batteries { batteries = new }
        for battery in new {
            let old = batteryStages[battery.id] ?? 0, stage = battery.stage(after: old)
            guard stage != old else { continue }
            batteryStages[battery.id] = stage
            notifier.battery(battery, title: title, stage: stage)
        }
    }

    private func updateMic(failed: Bool, title: String) {
        guard failed != micFailed else { return }
        micFailed = failed
        if !failed { dimKnowsMic = false }
        refreshActivity()
        if failed {
            log(.init(kind: .mic, date: Date()))
            notifier.micFailed(title: title)
        }
    }

    private func log(_ entry: HistoryEntry) {
        history.insert(entry, at: 0)
        if history.count > 200 { history.removeLast(history.count - 200) }
        Storage.save(history, store.key("history"))
    }

    func clearHistory() {
        history = []
        lastSound = nil
        night.clear()
        Storage.save(history, store.key("history"))
    }

    private func refreshActivity() { app.refreshActivity() }

    private var linkLog: LinkLog { app.linkLog }

    /// Dauerhaftes Bluetooth ist gerade erlaubt worden
    func bluetoothAllowed() {
        if isRunning, link != .connected { startBluetooth(after: 0) }
    }

    /// Nach dem Reichweitentest. Bei offener App genügt wieder das WLAN.
    func endBluetoothTest() {
        live.setListening(false)
        if wifiUp, !inBackground {
            bluetoothTask?.cancel()
            live.stop()
            bluetoothDown("WLAN genügt")
        }
    }

    // MARK: Einstellungen im Babyphone

    private func call(_ method: String, _ path: String, body: String = "") async throws -> Data {
        try await call(method, path, body: Data(body.utf8))
    }

    private func call(_ method: String, _ path: String, body: Data) async throws -> Data {
        guard let route, let device, let key = Storage.key(for: device.name) else { throw LinkError.closed }
        return try await HTTPStream.request(method, path, key: key, body: body, route: route)
    }

    /// Dieselbe Einstellung über den Weg, der gerade steht
    private func command(_ text: String, _ method: String, _ path: String) async throws {
        if viaBluetooth {
            guard live.send(text) else { throw LinkError.closed }
        } else {
            _ = try await call(method, path)
        }
    }

    /// Zeigt den neuen Wert sofort und schickt ihn dann ans Babyphone
    func setThreshold(_ value: Double) {
        let before = threshold
        threshold = value
        pendingThreshold = Date()
        Task { await sendThreshold(value, before: before) }
    }

    private func sendThreshold(_ value: Double, before: Double) async {
        let ok = await attempt { try await self.command("threshold\n\(Int(value))", "POST", "/settings?threshold=\(Int(value))") }
        if !ok, threshold == value {
            // Zurück zum echten Wert. Der nächste Pegel vom Babyphone bestätigt oder berichtigt ihn.
            threshold = before
            pendingThreshold = nil
        }
    }

    func setGate(_ on: Bool) async {
        gate = on
        let ok = await attempt { try await self.command("gate\n\(on ? 1 : 0)", "POST", "/settings?gate=\(on ? 1 : 0)") }
        if !ok { gate = !on }
    }

    func measureQuiet() async {
        await attempt { try await self.command("tune", "GET", "/tune") }
    }

    /// Nur über WLAN: Über Bluetooth würde das Ausschalten die eigene Verbindung kappen
    func setBluetooth(_ on: Bool) async {
        guard let name = device?.name else { return }
        app.remember(bluetooth: on, for: name)
        let ok = await attempt { _ = try await self.call("POST", "/settings?ble=\(on ? 1 : 0)") }
        if !ok { app.remember(bluetooth: !on, for: name) }
    }

    func wifiList() async throws -> WifiList {
        // WLAN-Namen dürfen beliebige Bytes enthalten. Ein einziger ungültiger ließe sonst die ganze Liste scheitern.
        let text = String(decoding: try await call("GET", "/wifi"), as: UTF8.self)
        return try JSONDecoder().decode(WifiList.self, from: Data(text.utf8))
    }

    func addWifi(_ ssid: String, password: String) async throws {
        _ = try await call("POST", "/wifi", body: "\(ssid)\n\(password)")
    }

    /// Startet die Suche nur. Fertig ist sie, wenn wifiList().scan steigt.
    func scanWifi() async throws {
        _ = try await call("POST", "/wifi/scan")
    }

    func removeWifi(_ ssid: String) async throws {
        _ = try await call("POST", "/wifi/delete", body: ssid)
    }

    // WireGuard, nur über WLAN und nur mit der Firmware dafür (sonst 404)
    func tunnelStatus() async throws -> TunnelStatus {
        try JSONDecoder().decode(TunnelStatus.self, from: try await call("GET", "/wireguard"))
    }

    func setTunnel(config: String) async throws {
        _ = try await call("POST", "/wireguard", body: config)
    }

    func setTunnel(_ on: Bool) async throws {
        _ = try await call("POST", on ? "/wireguard/on" : "/wireguard/off")
    }

    /// WLANs, in denen der Tunnel aus bleibt. Ersetzt die ganze Liste.
    func setTunnelHomes(_ names: [String]) async throws {
        _ = try await call("POST", "/wireguard/home", body: names.joined(separator: "\n"))
    }

    func removeTunnel() async throws {
        _ = try await call("POST", "/wireguard/delete")
    }

    // Bild, nur über WLAN und nur mit der Firmware dafür (sonst 404). Ohne Bild kommt nichts zurück.
    func picture() async throws -> Data { try await call("GET", "/picture") }

    func setPicture(_ jpeg: Data) async throws {
        _ = try await call("POST", "/picture", body: jpeg)
        keepPortrait(jpeg, version: nil)
    }

    func removePicture() async throws {
        _ = try await call("POST", "/picture/delete")
        keepPortrait(nil, version: nil)
    }

    @discardableResult
    private func attempt(_ work: () async throws -> Void) async -> Bool {
        do {
            try await work()
            problem = nil
            return true
        } catch {
            problem = "Einstellung nicht übernommen. \(userText(error))"
            return false
        }
    }
}
