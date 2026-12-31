import CoreLocation
import UIKit
import UserNotifications

/// Was für alle Babyphones gemeinsam gilt: Erlaubnis, „Babyphone ist eingeschaltet“ und das Tippen auf Mitteilungen
@MainActor
final class Notifier: NSObject {
    static let shared = Notifier()
    /// Die Standortfreigabe hat sich geändert, die Einstellungen zeigen sie an
    nonisolated static let locationChanged = Notification.Name("locationChanged")
    private enum ID { static let presence = "presence" }

    private let center = UNUserNotificationCenter.current()
    private let location = CLLocationManager()
    private var isSchedulingPresence = false
    /// Wird aufgerufen, wenn jemand auf eine Mitteilung tippt. `listen`: Es war ein Geräusch.
    var onOpen: ((_ device: String?, _ listen: Bool) -> Void)?
    /// Wird dieses Babyphone gerade überwacht?
    var isMonitoring: (_ device: String) -> Bool = { _ in false }
    /// true, wenn die App offen ist und bei genau diesem gerade mitgehört wird: dann stört ein Banner nur
    var isListeningInForeground: (_ device: String) -> Bool = { _ in false }
    /// true, wenn die Hauptseite genau dieses zeigt und bei einem Geräusch orange wird. Beim Mithören bleibt sie blau.
    var showsSoundItself: (_ device: String) -> Bool = { _ in false }

    override private init() {
        super.init()
        center.delegate = self
        location.delegate = self
    }

    @discardableResult
    func requestPermission() async -> Bool {
        (try? await center.requestAuthorization(options: [.alert, .sound, .badge])) ?? false
    }

    func isAllowed() async -> Bool {
        let s = await center.notificationSettings()
        return s.authorizationStatus == .authorized && s.alertSetting == .enabled && s.soundSetting == .enabled
    }

    func requestLocationPermission() {
        if location.authorizationStatus == .notDetermined {
            location.requestWhenInUseAuthorization()
        } else {
            schedulePresence()
        }
    }

    /// Noch nie gefragt. Dann fragt iOS selbst, in den Einstellungen stünde dazu noch nichts.
    var canAskForLocation: Bool { location.authorizationStatus == .notDetermined }

    var locationAllowed: Bool {
        [.authorizedWhenInUse, .authorizedAlways].contains(location.authorizationStatus)
    }

    /// Der Schalter „Hinweis beim Einstecken“. Von Anfang an gewollt, wirkt aber erst mit der Standortfreigabe.
    private var presenceWanted: Bool {
        get { UserDefaults.standard.object(forKey: "presenceWanted") as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: "presenceWanted") }
    }
    var presenceOn: Bool { presenceWanted && locationAllowed }

    func setPresence(_ on: Bool) {
        presenceWanted = on
        if on {
            requestLocationPermission()
        } else {
            removePresence()
        }
    }

    private func removePresence() {
        center.removePendingNotificationRequests(withIdentifiers: [ID.presence])
        clearPresence()
    }

    /// Beim Start der App: Mitteilungen aus früheren Fassungen, deren Kennung noch keinen Namen trug („-ble“: vor 4.0.6)
    func removeOld() {
        let old = [ID.presence + "-ble"] + DeviceNotifier.ID.monitoring
        center.removePendingNotificationRequests(withIdentifiers: old)
        center.removeDeliveredNotifications(withIdentifiers: old)
    }

    // MARK: Babyphone eingesteckt

    /// iOS selbst achtet auf das iBeacon-Signal und zeigt die Mitteilung, auch wenn die App nicht läuft.
    /// Nur einmal anmelden: Jede neue Anmeldung in der Nähe des Babyphones kann sie noch einmal auslösen.
    func schedulePresence() {
        guard presenceOn, !isSchedulingPresence else { return }
        isSchedulingPresence = true
        Task {
            defer { isSchedulingPresence = false }
            if let old = await center.pendingNotificationRequests().first(where: { $0.identifier == ID.presence }) {
                // Neuer Text nach einem Update: nur bei offener App ersetzen, da zeigt sie die Mitteilung nicht
                guard old.content.body != presenceContent().body, UIApplication.shared.applicationState == .active else { return }
            }
            try? await center.add(presenceRequest())
            if !presenceOn { removePresence() }  // inzwischen ausgeschaltet
        }
    }

    private func presenceRequest() -> UNNotificationRequest {
        let region = CLBeaconRegion(uuid: BabyphoneIDs.beacon, identifier: "babyphone")
        region.notifyOnEntry = true
        region.notifyOnExit = false
        let trigger = UNLocationNotificationTrigger(region: region, repeats: true)
        return UNNotificationRequest(identifier: ID.presence, content: presenceContent(), trigger: trigger)
    }

    private func presenceContent() -> UNMutableNotificationContent {
        Self.content("Babyphone ist eingeschaltet", "Läuft die Überwachung, verbindet es sich von selbst. Ist sie aus, tippe hier und starte sie.")
    }

    func clearPresence() {
        center.removeDeliveredNotifications(withIdentifiers: [ID.presence])
    }

    static func content(_ title: String, _ body: String) -> UNMutableNotificationContent {
        let c = UNMutableNotificationContent()
        c.title = title
        c.body = body
        c.sound = .default
        return c
    }
}

/// Mitteilungen eines Babyphones. Jede Kennung trägt seinen Namen, damit sich mehrere nicht in die Quere kommen.
@MainActor
final class DeviceNotifier {
    enum ID {
        static let stalled = "stalled"
        static let connection = "connection"
        static let offlineSecond = "connection-1min"
        static let offlineThird = "connection-6min"
        static let offlineRepeat = "connection-repeat"
        static let allOffline = [connection, offlineSecond, offlineThird, offlineRepeat]
        /// Eigene Kennung: Das Löschen der Warnung läuft verzögert und nähme diese Meldung sonst gleich mit
        static let online = "connection-online"
        static let unstable = "connection-unstable"
        static let paused = "paused"
        static let microphone = "microphone"
        static let wifi = "wifi"
        static let wifiBack = "wifi-back"
        static let missed = "missed"
        static let battery = ["battery-own", "battery-rund", "battery-quer"]
        /// Alles, was nur bei laufender Überwachung kommen darf
        static let monitoring = allOffline + [stalled, online, unstable, paused, microphone, wifi, wifiBack, missed] + battery
    }

    let name: String
    private let store: DeviceStore
    private let center = UNUserNotificationCenter.current()
    /// Kennungen aus `ID.monitoring`, die gerade gelten sollen (siehe `add`)
    private var wanted: Set<String> = []
    /// Wann „Keine Verbindung“ zum ersten Mal kommt oder kam. Dann nicht noch einmal melden, iOS wiederholt sie selbst.
    /// Gespeichert, weil iOS die App mitten im Ausfall neu starten kann.
    private var offlineDue: Date? {
        didSet { store.set(offlineDue, "offlineDue") }
    }
    /// In diesem Ausfall ist wirklich eine Warnung erschienen
    private var offlineShown: Bool {
        didSet { store.set(offlineShown, "offlineShown") }
    }
    /// Welcher Text für diesen Ausfall gilt, auch für die Wiederholungen: Im Hintergrund geht es nur über Bluetooth
    private var offlineBluetooth: Bool {
        didSet { store.set(offlineBluetooth, "offlineBluetooth") }
    }
    var offlinePlanned: Bool { offlineDue != nil }
    /// true, solange die Überwachung dieses Babyphones läuft
    var isMonitoring: () -> Bool = { false }

    init(name: String) {
        self.name = name
        store = DeviceStore(name: name)
        offlineDue = store.value("offlineDue")
        offlineShown = store.bool("offlineShown")
        offlineBluetooth = store.bool("offlineBluetooth")
    }

    private func full(_ id: String) -> String { "\(id)@\(name)" }

    /// Ein eben begonnenes Anmelden kann iOS erst nach dem Löschen erreichen. Darum danach prüfen, ob es noch gilt.
    private func add(_ request: UNNotificationRequest) {
        let id = request.identifier
        guard ID.monitoring.contains(id) else { return center.add(request) }
        guard isMonitoring() else { return }
        wanted.insert(id)
        center.add(UNNotificationRequest(identifier: full(id), content: request.content, trigger: request.trigger)) { @Sendable _ in
            Task { @MainActor in
                if !self.wanted.contains(id) { self.remove([id]) }
            }
        }
    }

    private func remove(_ ids: [String]) {
        wanted.subtract(ids)
        center.removePendingNotificationRequests(withIdentifiers: ids.map(full))
        center.removeDeliveredNotifications(withIdentifiers: ids.map(full))
    }

    /// Überwachung aus: Alles, was mit ihr zu tun hat, verschwindet, auch schon Geplantes
    func clearMonitoring() {
        offlineDue = nil
        offlineShown = false
        remove(ID.monitoring)
    }

    func sound(name: String, title: String, db: Double, date: Date) {
        let c = content("Geräusch: \(title)", "\(Int(db.rounded())) dB um \(date.formatted(date: .omitted, time: .shortened)). Tippe, um live mitzuhören.")
        c.interruptionLevel = .active
        c.threadIdentifier = "sound"
        c.userInfo = ["listen": name, "device": name]
        add(UNNotificationRequest(identifier: UUID().uuidString, content: c, trigger: nil))
    }

    /// Geräusche aus der Zeit ohne Verbindung. Sie sind vorbei, deshalb ohne Ton.
    func missed(title: String, count: Int, last: HistoryEntry) {
        let time = last.date.formatted(date: .omitted, time: .shortened)
        let db = Int((last.db ?? 0).rounded())
        let c = content("Verpasst: \(title)", count == 1
            ? "Ohne Verbindung gab es um \(time) ein Geräusch mit \(db) dB. Es steht im Verlauf."
            : "Ohne Verbindung gab es \(count) Geräusche, zuletzt um \(time) mit \(db) dB. Sie stehen im Verlauf.")
        c.sound = nil
        c.interruptionLevel = .passive
        add(UNNotificationRequest(identifier: ID.missed, content: c, trigger: nil))
    }

    /// `delay`: Im Hintergrund hält iOS die App gleich wieder an. Dann kommt die Warnung zeitversetzt von iOS selbst,
    /// falls die Verbindung bis dahin nicht wieder steht.
    /// `onlyBluetooth`: Die App ist im Hintergrund, WLAN zählt dort nicht.
    func offline(title: String, after delay: TimeInterval? = nil, onlyBluetooth: Bool) {
        noteShown()
        offlineBluetooth = onlyBluetooth
        offlineDue = Date().addingTimeInterval(delay ?? 0)
        remove([ID.online])
        plan(ID.connection, title, after: delay)
        planRepeats(title)
    }

    /// 1 und 6 Minuten nach der ersten Warnung, dazu alle 15 Minuten. Das übernimmt iOS selbst, auch wenn die App angehalten wird.
    private func planRepeats(_ title: String) {
        guard let offlineDue else { return }
        for (id, minutes) in [(ID.offlineSecond, 1.0), (ID.offlineThird, 6.0)] {
            let rest = offlineDue.addingTimeInterval(minutes * 60).timeIntervalSinceNow
            if rest > 0 { plan(id, title, after: rest) }
        }
        plan(ID.offlineRepeat, title, after: 15 * 60, repeats: true)
    }

    /// Dieselbe Kennung ersetzt die alte Planung, doppelt kommt also nichts
    private func plan(_ id: String, _ title: String, after delay: TimeInterval?, repeats: Bool = false) {
        add(UNNotificationRequest(
            identifier: id,
            content: offlineContent(title),
            trigger: delay.map { UNTimeIntervalNotificationTrigger(timeInterval: $0, repeats: repeats) }))
    }

    /// Nach dem Umbenennen: Schon geplante Warnungen bekommen den neuen Namen
    func updateOfflineWarning(title: String) {
        guard let rest = offlineDue?.timeIntervalSinceNow else { return }
        if rest > 0 { plan(ID.connection, title, after: rest) }
        planRepeats(title)
    }

    private func offlineContent(_ title: String) -> UNMutableNotificationContent {
        content("Keine Verbindung: \(title)", offlineBluetooth
            ? "Über Bluetooth ist das Babyphone nicht zu erreichen. Geh näher heran oder öffne die App."
            : "Das Babyphone ist nicht erreichbar. Prüfe Strom und WLAN"
                + (Babyphone.hasDisplay(name) ? " und ob es auf „Babyphone“ steht. Als Elternstation überwacht es nicht." : "."))
    }

    /// Beim Öffnen der App, bei neuer Verbindung, bei „Überwachung pausiert“ und beim Beenden der Überwachung
    func cancelOfflineWarnings() {
        noteShown()
        offlineDue = nil
        remove(ID.allOffline)
    }

    private func noteShown() {
        if let offlineDue, offlineDue <= Date() { offlineShown = true }
    }

    /// Ist in diesem Ausfall eine Warnung erschienen? Danach gilt er als erledigt.
    func takeOfflineShown() -> Bool {
        defer { offlineShown = false }
        return offlineShown
    }

    func wifiLost(title: String, hint: String) {
        remove([ID.wifiBack])
        add(UNNotificationRequest(identifier: ID.wifi, content: content("Kein WLAN: \(title)", hint), trigger: nil))
    }

    func wifiBack(title: String) {
        remove([ID.wifi])
        add(UNNotificationRequest(
            identifier: ID.wifiBack,
            content: content("Wieder im WLAN: \(title)", "Die Überwachung läuft weiter."),
            trigger: nil))
    }

    /// `stage`: 1 fast leer, 2 ans Ladegerät. 0 nimmt die Warnung wieder weg.
    func battery(_ battery: DeviceBattery, title: String, stage: Int) {
        let id = battery.id == "own" ? "battery-own" : "battery-\(battery.kind)"
        guard stage > 0 else { return remove([id]) }
        // Kurz, sonst schneidet iOS den Titel ab
        let device = battery.id == "own" ? title : battery.kind == "quer" ? "T-Display" : "rundes Display"
        add(UNNotificationRequest(
            identifier: id,
            content: stage == 1
                ? content("Akku fast leer: \(device)", "Noch \(battery.pct) %. Denk bald ans Ladegerät.")
                : content("Jetzt laden: \(device)", "Nur noch \(battery.pct) %. Häng das Gerät ans Ladegerät, sonst geht es bald aus."),
            trigger: nil))
    }

    func unstable(title: String) {
        add(UNNotificationRequest(
            identifier: ID.unstable,
            content: content("Verbindung reißt oft ab: \(title)", "Das ist in den letzten Minuten mehrmals passiert. Prüfe Strom und WLAN-Empfang des Babyphones."),
            trigger: nil))
    }

    func micFailed(title: String) {
        add(UNNotificationRequest(
            identifier: ID.microphone,
            content: content("Mikrofon ohne Ton: \(title)", "Das Babyphone hört gerade nichts. Steck es einmal neu ein."),
            trigger: nil))
    }

    func online(title: String) {
        add(UNNotificationRequest(
            identifier: ID.online,
            content: content("Verbindung wiederhergestellt: \(title)", "Die Überwachung läuft weiter."),
            trigger: nil))
    }

    /// Die App ist nicht mehr offen, und über Bluetooth ist das Babyphone nicht zu erreichen
    func paused(title: String, bluetoothOff: Bool) {
        cancelStalledWarning()
        offlineShown = true  // auch das ist eine Warnung, nach der man wissen will, dass es wieder läuft
        add(UNNotificationRequest(
            identifier: ID.paused,
            content: content("Überwachung pausiert: \(title)", bluetoothOff
                ? "Ohne Bluetooth kommen nur Meldungen an, solange die App offen ist. Öffne sie und lass das Display an."
                : "Das Babyphone ist über Bluetooth nicht zu erreichen. Geh näher heran oder lass die App offen. Hört jemand über WLAN mit, kann das Verbinden länger dauern."),
            trigger: nil))
    }

    func cancelPaused() {
        remove([ID.paused])
    }

    /// Totmannschalter: Die Mitteilung wird ständig nach hinten geschoben.
    /// Bleiben die Lebenszeichen aus, weil die App weggewischt wurde oder abgestürzt ist, erscheint sie von allein.
    func pushBackStalledWarning(title: String) {
        let trigger = UNTimeIntervalNotificationTrigger(timeInterval: 75, repeats: false)
        add(UNNotificationRequest(
            identifier: ID.stalled,
            content: content("Überwachung unterbrochen: \(title)", "Öffne die App, damit es weitergeht."),
            trigger: trigger))
    }

    func cancelStalledWarning() {
        remove([ID.stalled])
    }

    private func content(_ title: String, _ body: String) -> UNMutableNotificationContent {
        let c = Notifier.content(title, body)
        c.userInfo = ["device": name]
        return c
    }
}

extension Notifier: UNUserNotificationCenterDelegate {
    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
                                            willPresent notification: UNNotification) async -> UNNotificationPresentationOptions {
        let id = notification.request.identifier.split(separator: "@", maxSplits: 1).map(String.init)
        if id[0] == "presence" { return [] }  // die App ist ja schon offen
        if id.count == 2, await MainActor.run(body: { !isMonitoring(id[1]) }) { return [] }
        if let device = notification.request.content.userInfo["listen"] as? String {
            if await MainActor.run(body: { isListeningInForeground(device) }) { return [] }
            // Die Hauptseite wird schon orange, der Ton ist der Alarm. Zeigt sie ein anderes Babyphone, ist sie verdeckt
            // oder stockt das Mithören, braucht es das Banner.
            if await MainActor.run(body: { showsSoundItself(device) }) { return [.sound, .list] }
        }
        return [.banner, .sound, .list]
    }

    /// Bewusst mit completionHandler: Die async-Variante meldet sich auf einem anderen Thread zurück, und iOS beendet die App dann.
    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
                                            didReceive response: UNNotificationResponse,
                                            withCompletionHandler completionHandler: @escaping () -> Void) {
        let info = response.notification.request.content.userInfo
        let listen = info["listen"] as? String
        let device = listen ?? info["device"] as? String
        DispatchQueue.main.async {
            self.onOpen?(device, listen != nil)
            completionHandler()
        }
    }
}

extension Notifier: CLLocationManagerDelegate {
    nonisolated func locationManagerDidChangeAuthorization(_ manager: CLLocationManager) {
        Task { @MainActor in
            self.schedulePresence()
            NotificationCenter.default.post(name: Self.locationChanged, object: nil)
        }
    }
}
