import CoreBluetooth
import Foundation
import UIKit

/// Dauerhafte, verschlüsselte Bluetooth-Verbindung zu einem gekoppelten Babyphone: Alarme, Pegel und Ton ohne WLAN.
/// Springt ein, wenn das WLAN fehlt, und übernimmt, sobald die App nicht mehr offen ist: Nur über Bluetooth weckt iOS
/// eine angehaltene App, wenn das Babyphone etwas meldet.
@MainActor
final class LiveLink: NSObject {
    /// Damit weckt iOS die App auch dann, wenn es sie aus dem Speicher entfernt hat. Je Babyphone eine eigene, immer gleiche Kennung.
    /// Bis 4.0.6 hieß sie für alle nur „babyphone-live“.
    static let restorePrefix = "babyphone-live"
    static func restoreID(_ name: String) -> String { "\(restorePrefix)-\(name)" }

    enum Refusal { case off, badKey }

    var onLine: ((EventLine) -> Void)?
    var onAudio: ((Data) -> Void)?
    var onLost: (() -> Void)?
    var onRefused: ((Refusal) -> Void)?
    /// Signalstärke in dBm, Antwort auf readSignal()
    var onSignal: ((Int) -> Void)?

    private var central: CBCentralManager?
    private var peripheral: CBPeripheral?
    private var control: CBCharacteristic?
    private var subscribed: Set<CBUUID> = []
    private var outbox: [Data] = []
    private var lines = Data()
    private var target: (name: String, key: String)?
    private(set) var isUp = false
    private var listening = false
    private var quiet = false
    private var session: NoiseSession?
    private var cipher = PacketCipher()
    private var watch: Task<Void, Never>?
    private var quietTicks = 0
    /// So lange verbunden, ohne dass die Begrüßung durch ist
    private var greetTicks = 0
    private var pause = 0.5

    private static func storeKey(_ name: String) -> String { "live-\(name)" }
    private var knownID: UUID? {
        get { target.flatMap { UserDefaults.standard.string(forKey: Self.storeKey($0.name)) }.flatMap(UUID.init) }
        set { if let target { UserDefaults.standard.set(newValue?.uuidString, forKey: Self.storeKey(target.name)) } }
    }

    /// Nach dem Koppeln ist das Gerät schon bekannt, dann muss es niemand mehr suchen
    static func remember(_ name: String, _ id: UUID) { UserDefaults.standard.set(id.uuidString, forKey: storeKey(name)) }

    static func forget(_ name: String) { UserDefaults.standard.removeObject(forKey: storeKey(name)) }

    /// Verbindet und bleibt dran, bis stop() kommt. iOS hält den Verbindungswunsch auch im Hintergrund aufrecht.
    func start(name: String, key: String) {
        if let target, target == (name, key) { return }
        stop()
        target = (name, key)
        if central == nil {
            central = CBCentralManager(delegate: self, queue: .main,
                                       options: [CBCentralManagerOptionRestoreIdentifierKey: Self.restoreID(name)])
        }
        search()
        watch = Task { [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(5))
                guard !Task.isCancelled else { return }
                self?.checkQuiet()
            }
        }
    }

    func stop() {
        watch?.cancel()
        target = nil
        listening = false
        if central?.state == .poweredOn {
            central?.stopScan()
            if let peripheral { central?.cancelPeripheralConnection(peripheral) }
        }
        peripheral = nil
        clear()
    }

    func setListening(_ on: Bool) {
        listening = on
        if isUp { send("listen\n\(on ? 1 : 0)") }
    }

    /// Nur noch Meldungen und alle 20 s ein Lebenszeichen, damit das gesperrte iPhone schlafen kann
    func setQuiet(_ on: Bool) {
        guard on != quiet else { return }
        quiet = on
        quietTicks = 0  // im Ruhebetrieb sind Pausen normal, sie zählen jetzt nicht als stumm
        if isUp { send("quiet\n\(on ? 1 : 0)") }
    }

    func readSignal() {
        if isUp { peripheral?.readRSSI() }
    }

    /// false: gerade nicht verbunden
    @discardableResult
    func send(_ text: String) -> Bool {
        guard let peripheral, control != nil, let session, session.isReady else { return false }
        let size = min(peripheral.maximumWriteValueLength(for: .withoutResponse), 182) - PacketCipher.overhead
        guard size > 1 else { return false }
        enqueue(LiveProtocol.split(text, size: size).compactMap { cipher.seal($0, session, .control) })
        return true
    }

    private func enqueue(_ parts: [Data]) {
        let idle = outbox.isEmpty
        outbox += parts
        if idle { writeNext() }
    }

    private func greet() {
        guard let target else { return }
        let session = NoiseSession(key: target.key, purpose: .bluetooth)
        self.session = session
        cipher = PacketCipher()
        guard let hello = try? session.writeHandshake() else { return }
        enqueue([Data([PacketCipher.Kind.handshake.rawValue]) + hello])
    }

    private func writeNext() {
        guard let next = outbox.first, let peripheral, let control else { return }
        peripheral.writeValue(next, for: control, type: .withResponse)
    }

    private func clear() {
        control = nil
        subscribed = []
        outbox = []
        lines = Data()
        isUp = false
        quietTicks = 0
        greetTicks = 0
        session = nil
    }

    /// `delay`: So viele Sekunden wartet iOS selbst mit dem Verbinden, auch wenn die App angehalten ist
    private func search(after delay: Int = 0) {
        guard let central, central.state == .poweredOn, target != nil else { return }
        if let id = knownID, let p = central.retrievePeripherals(withIdentifiers: [id]).first {
            open(p, after: delay)
            if p.state == .connected { return }
        }
        // Auch bei bekannter Kennung suchen: Nach einem Tausch des Boards gäbe es sie nie wieder
        central.scanForPeripherals(withServices: [BabyphoneIDs.service])
    }

    private func open(_ p: CBPeripheral, after delay: Int = 0) {
        if let old = peripheral, old !== p { central?.cancelPeripheralConnection(old) }
        clear()
        peripheral = p
        p.delegate = self
        if p.state == .connected {
            p.discoverServices([BabyphoneIDs.live])
        } else {
            central?.connect(p, options: delay > 0 ? [CBConnectPeripheralOptionStartDelayKey: delay] : nil)
        }
    }

    /// Verbunden, aber stumm: Pegel kämen zweimal je Sekunde, im Ruhebetrieb alle 20 s. Dann neu verbinden.
    /// Ebenso, wenn die Begrüßung nach 20 s nicht durch ist.
    /// Zählt eigene Takte statt der Uhrzeit, damit eine angehaltene App nicht sofort trennt.
    private func checkQuiet() {
        guard let peripheral, peripheral.state == .connected else {
            quietTicks = 0
            greetTicks = 0
            return
        }
        quietTicks += 1
        greetTicks = isUp ? 0 : greetTicks + 1
        if quietTicks >= (quiet ? 12 : 3) || greetTicks >= 4 {
            quietTicks = 0
            greetTicks = 0
            central?.cancelPeripheralConnection(peripheral)
        }
    }

    private func lost() {
        let wasUp = isUp
        clear()
        if wasUp { onLost?() }
    }

    private func refuse(_ reason: Refusal) {
        stop()
        onRefused?(reason)
    }

    /// Antwort auf die Begrüßung, als Einziges unverschlüsselt
    private func answered(_ packet: Data, _ session: NoiseSession) {
        switch packet.first.flatMap(PacketCipher.Kind.init) {
        case .handshake:
            do {
                try session.readHandshake(Data(packet.dropFirst()))
                send("start")
            } catch {
                refuse(.badKey)
            }
        case .reason:
            switch String(decoding: packet.dropFirst(), as: UTF8.self) {
            case "off": refuse(.off)
            case "denied": refuse(.badKey)
            default:
                pause = 10
                if let peripheral { central?.cancelPeripheralConnection(peripheral) }
            }
        default: break
        }
    }

    private func receive(_ line: Data) {
        guard target != nil, let event = try? JSONDecoder().decode(EventLine.self, from: line) else { return }
        switch event.type {
        case "hello":
            isUp = true
            onLine?(event)
            if quiet { send("quiet\n1") }
            if listening { send("listen\n1") }
        default:
            if isUp { onLine?(event) }
        }
    }
}

extension LiveLink: @preconcurrency CBCentralManagerDelegate {
    func centralManager(_ central: CBCentralManager, willRestoreState dict: [String: Any]) {
        // search() übernimmt sie über ihre Kennung; hier nur festhalten, sonst trennt iOS
        peripheral = (dict[CBCentralManagerRestoredStatePeripheralsKey] as? [CBPeripheral])?.first
        peripheral?.delegate = self
    }

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        if central.state == .poweredOn {
            search()
        } else {
            peripheral = nil
            lost()
        }
    }

    func centralManager(_ central: CBCentralManager, didDiscover p: CBPeripheral,
                        advertisementData: [String: Any], rssi: NSNumber) {
        let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? p.name
        guard name == target?.name, p !== peripheral || p.state == .disconnected else { return }
        knownID = p.identifier
        open(p)
    }

    func centralManager(_ central: CBCentralManager, didConnect p: CBPeripheral) {
        guard p === peripheral else { return }
        central.stopScan()
        quietTicks = 0
        p.discoverServices([BabyphoneIDs.live])
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        guard p === peripheral else { return }
        lost()
        retry()
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        guard p === peripheral else { return }
        lost()
        retry()
    }

    /// Kurz warten, damit eine sofort scheiternde Verbindung nicht im Kreis läuft
    private func retry() {
        let current = target?.name
        let pause = self.pause
        self.pause = 0.5
        // Im Hintergrund hält iOS die App gleich wieder an. Der Verbindungswunsch muss vorher gestellt sein.
        if pause > 1, UIApplication.shared.applicationState == .background { return search(after: Int(pause)) }
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(pause))
            guard let self, current != nil, self.target?.name == current, self.peripheral?.state != .connected else { return }
            self.search()
        }
    }
}

extension LiveLink: @preconcurrency CBPeripheralDelegate {
    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard p === peripheral else { return }
        guard let service = p.services?.first(where: { $0.uuid == BabyphoneIDs.live }) else {
            // Abbruch während der Suche oder veralteter Zwischenspeicher in iOS: neu versuchen, nicht für immer aufgeben
            pause = 10
            central?.cancelPeripheralConnection(p)
            return
        }
        p.discoverCharacteristics([BabyphoneIDs.liveControl, BabyphoneIDs.liveEvents, BabyphoneIDs.liveAudio], for: service)
    }

    func peripheral(_ p: CBPeripheral, didModifyServices invalidated: [CBService]) {
        guard p === peripheral else { return }
        p.discoverServices([BabyphoneIDs.live])
    }

    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard p === peripheral else { return }
        for c in service.characteristics ?? [] {
            if c.uuid == BabyphoneIDs.liveControl { control = c } else { p.setNotifyValue(true, for: c) }
        }
    }

    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor c: CBCharacteristic, error: Error?) {
        guard p === peripheral, error == nil, c.isNotifying else { return }
        subscribed.insert(c.uuid)
        if subscribed.count == 2, !isUp { greet() }
    }

    func peripheral(_ p: CBPeripheral, didWriteValueFor c: CBCharacteristic, error: Error?) {
        guard p === peripheral else { return }
        if error != nil {
            outbox = []
            return
        }
        if !outbox.isEmpty { outbox.removeFirst() }
        writeNext()
    }

    func peripheral(_ p: CBPeripheral, didReadRSSI rssi: NSNumber, error: Error?) {
        guard p === peripheral, error == nil else { return }
        onSignal?(rssi.intValue)
    }

    func peripheral(_ p: CBPeripheral, didUpdateValueFor c: CBCharacteristic, error: Error?) {
        guard p === peripheral, let packet = c.value, let session else { return }
        quietTicks = 0
        if c.uuid == BabyphoneIDs.liveAudio {
            if isUp, listening, let data = cipher.open(packet, session, .audio), let pcm = LiveProtocol.unpackAudio(data) { onAudio?(pcm) }
            return
        }
        guard let data = cipher.open(packet, session, .events) else {
            if !session.isReady { answered(packet, session) }
            return
        }
        lines.append(data)
        while let end = lines.firstIndex(of: 10) {
            let line = Data(lines[lines.startIndex..<end])
            lines = Data(lines[(end + 1)...])
            receive(line)
        }
        if lines.count > 4096 { lines = Data() }
    }
}

/// Löst Verbindungen und Suchen, die iOS noch unter einer nicht mehr benutzten Kennung aufbewahrt. Sonst weckte es die App
/// weiter dafür und hielte das Babyphone besetzt.
@MainActor
final class RestoreCleaner: NSObject {
    private var central: CBCentralManager?
    private var restored: [CBPeripheral] = []

    init(_ id: String) {
        super.init()
        #if DEBUG
        if UserDefaults.standard.bool(forKey: "simBluetooth") { return }
        #endif
        central = CBCentralManager(delegate: self, queue: .main, options: [CBCentralManagerOptionRestoreIdentifierKey: id,
                                                                           CBCentralManagerOptionShowPowerAlertKey: false])
    }

    /// Gibt die Kennung frei. Sonst legte LiveLink im selben Lauf eine zweite Verwaltung mit derselben an.
    func release() {
        central?.delegate = nil
        central = nil
        restored = []
    }
}

extension RestoreCleaner: @preconcurrency CBCentralManagerDelegate {
    func centralManager(_ central: CBCentralManager, willRestoreState dict: [String: Any]) {
        restored = dict[CBCentralManagerRestoredStatePeripheralsKey] as? [CBPeripheral] ?? []
    }

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        guard central.state == .poweredOn else { return }
        central.stopScan()
        for p in restored { central.cancelPeripheralConnection(p) }
        restored = []
        // Der Abbruch braucht noch einen Moment
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(1))
            self?.release()
        }
    }
}
