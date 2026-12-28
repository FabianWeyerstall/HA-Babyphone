import CoreBluetooth
import Foundation
import Observation

struct BluetoothStatus: Decodable, Equatable {
    let state: String
    let name: String
    let claimed: Bool
    let wifi: String
    let ip: String
    let ssid: String?
    /// Antwort auf den Schlüsselaustausch
    let box: String?
    /// Beim Koppeln der Schlüssel des Babyphones, entschlüsselt aus `box`
    var key: String?
    /// "parent": Das Gerät ist eine Elternstation, kein Babyphone
    var role: String?
    /// Darf man gerade koppeln? "open": ja, "button": erst nach einem Druck auf OK, "closed": erst nach neuem Einstecken.
    /// Fehlt bei Firmware vor 4.6.0.
    var pair: String?
}

/// Bluetooth: findet Babyphones in der Nähe, koppelt sie und trägt WLANs ein, alles verschlüsselt (Secure.swift).
/// Alarme und Ton laufen nicht hierüber, sondern über WLAN oder LiveLink.
@MainActor
@Observable
final class BluetoothLink: NSObject {
    struct Found: Identifiable, Equatable {
        let id: UUID
        var name: String
        var seen: Date
        /// Signalstärke, geglättet. Je näher an 0, desto näher ist es.
        var strength: Double
    }

    private(set) var found: [Found] = []
    private(set) var power: CBManagerState = .unknown
    private(set) var isReady = false
    private(set) var status: BluetoothStatus?
    private(set) var networks: [String] = []
    private(set) var problem: String?

    @ObservationIgnored private var central: CBCentralManager?
    @ObservationIgnored private var peripherals: [UUID: CBPeripheral] = [:]
    @ObservationIgnored private var peripheral: CBPeripheral?
    @ObservationIgnored private var smoothed: [UUID: Double] = [:]
    @ObservationIgnored private var characteristics: [CBUUID: CBCharacteristic] = [:]
    @ObservationIgnored private var outbox: [Data] = []
    @ObservationIgnored private var session: NoiseSession?
    @ObservationIgnored private var sent: UInt64 = 0
    /// Dieselbe Antwort kann mehrmals gelesen werden, gilt aber nur einmal
    @ObservationIgnored private var lastBox: String?
    /// Koppelt dieses Babyphone nur nach einem Druck auf OK? Steht in jeder Meldung, auch in einer Antwort an ein anderes iPhone.
    /// Eine Elternstation braucht keinen.
    var needsButton: Bool { knowsButton && !isParent }
    @ObservationIgnored private var knowsButton = false
    @ObservationIgnored private var isParent = false
    @ObservationIgnored private var connectWatch: Task<Void, Never>?
    @ObservationIgnored private(set) var isFastScan = false

    #if DEBUG
    /// Der Simulator hat kein Bluetooth: -simFound 2 zeigt so viele Geräte
    func simulateFound(_ count: Int) {
        power = .poweredOn
        networks = ["Zuhause", "Zuhause-Gast", "Oma und Opa"]
        found = (0..<count).map { Found(id: UUID(), name: "babyphone-\(["d4e5f6", "a1b2c3", "0f22d1"][$0 % 3])", seen: Date(), strength: -40 - Double($0) * 18) }
    }
    #endif

    /// Startet die Suche; beim ersten Mal fragt iOS nach der Bluetooth-Erlaubnis
    func start() {
        #if DEBUG
        // -simBluetooth 1: so tun, als wäre Bluetooth eingeschaltet
        if UserDefaults.standard.bool(forKey: "simBluetooth") {
            power = .poweredOn
            return
        }
        #endif
        guard central == nil else { return }
        central = CBCentralManager(delegate: self, queue: .main,
                                   options: [CBCentralManagerOptionRestoreIdentifierKey: "babyphone-central"])
    }

    var isDenied: Bool { CBCentralManager.authorization == .denied }

    /// Das Gerät, mit dem gerade eingerichtet wird
    var connectedID: UUID? { peripheral?.identifier }

    /// Für schnelle Suche bei offener App; im Hintergrund entscheidet iOS selbst über das Tempo
    func scan(fast: Bool) {
        isFastScan = fast
        guard let central, central.state == .poweredOn else { return }
        central.stopScan()
        central.scanForPeripherals(withServices: [BabyphoneIDs.service],
                                   options: [CBCentralManagerScanOptionAllowDuplicatesKey: fast])
    }

    /// Ausgesteckte Geräte verschwinden aus der Auswahl. Nur bei schneller Suche, sonst meldet iOS jedes nur einmal.
    func dropStale() {
        guard peripheral == nil, isFastScan else { return }
        let gone = found.filter { Date().timeIntervalSince($0.seen) > 15 }
        guard !gone.isEmpty else { return }
        for item in gone { smoothed[item.id] = nil }
        found.removeAll { gone.contains($0) }
    }

    func connect(_ id: UUID) {
        guard let p = peripherals[id] else { return }
        disconnect()
        problem = nil
        peripheral = p
        p.delegate = self
        central?.connect(p)
        connectWatch = Task { [weak self] in
            try? await Task.sleep(for: .seconds(12))
            guard !Task.isCancelled, let self, self.peripheral === p, !self.isReady else { return }
            self.disconnect()
            self.problem = "Das Babyphone antwortet nicht. Halte das iPhone näher daran."
        }
    }

    func disconnect() {
        if let p = peripheral { central?.cancelPeripheralConnection(p) }
        reset()
    }

    /// Koppeln: Das Babyphone schickt seinen Schlüssel verschlüsselt zurück
    func pair() { greet("pair", NoiseSession(key: nil, purpose: .pairing)) }

    /// Mit einem schon gekoppelten Babyphone sprechen
    func unlock(key: String) { greet("open", NoiseSession(key: key, purpose: .setup)) }

    private func greet(_ command: String, _ new: NoiseSession) {
        guard let hello = try? new.writeHandshake() else { return }
        session = new
        sent = 0
        status = nil
        send("\(command)\n\(hello.hex)")
    }

    private func sendSealed(_ text: String) {
        status = nil  // sonst fällt eine zweite, gleiche Antwort nicht auf
        guard let session, let box = try? session.seal(Data(text.utf8), number: sent) else {
            problem = "Die Übertragung hat nicht geklappt. Versuche es noch einmal."
            return
        }
        sent += 1
        send("do\n\(box.hex)")
    }

    func setWifi(ssid: String, password: String) { sendSealed("wifi\n\(ssid)\n\(password)") }

    /// Dauerhafte Bluetooth-Verbindung im Babyphone erlauben
    func allowLive() { sendSealed("live\n1") }

    func refreshNetworks() {
        if let c = characteristics[BabyphoneIDs.networks] { peripheral?.readValue(for: c) }
    }

    /// Falls eine Bluetooth-Benachrichtigung verloren geht
    func refreshStatus() {
        if let c = characteristics[BabyphoneIDs.status] { peripheral?.readValue(for: c) }
    }

    private func reset() {
        connectWatch?.cancel()
        peripheral = nil
        characteristics = [:]
        outbox = []
        isReady = false
        status = nil
        networks = []
        session = nil
        knowsButton = false
        isParent = false
    }

    private func remember(_ status: BluetoothStatus) {
        if status.pair != nil { knowsButton = true }
        if status.role == "parent" { isParent = true }
    }

    /// nil: Die Antwort war für ein anderes iPhone, das gerade auch koppelt
    private func unlocked(_ status: BluetoothStatus) -> BluetoothStatus? {
        guard ["paired", "open"].contains(status.state), let session, !session.isReady else { return status }
        guard let box = status.box.flatMap({ Data(hex: $0) }), let payload = try? session.readHandshake(box) else { return nil }
        var new = status
        if status.state == "paired" { new.key = String(decoding: payload, as: UTF8.self) }
        return new
    }

    /// Stücke zu höchstens 150 Byte; das erste Byte markiert Anfang (1) und Ende (2)
    private func send(_ text: String) {
        let bytes = Data(text.utf8)
        let size = 150
        var parts: [Data] = []
        var offset = 0
        repeat {
            let end = min(offset + size, bytes.count)
            let flags: UInt8 = (offset == 0 ? 1 : 0) | (end == bytes.count ? 2 : 0)
            parts.append(Data([flags]) + bytes[offset..<end])
            offset = end
        } while offset < bytes.count
        let idle = outbox.isEmpty
        outbox += parts
        if idle { writeNext() }
    }

    private func writeNext() {
        guard let next = outbox.first, let p = peripheral, let c = characteristics[BabyphoneIDs.command] else { return }
        p.writeValue(next, for: c, type: .withResponse)
    }
}

extension BluetoothLink: @preconcurrency CBCentralManagerDelegate {
    func centralManager(_ central: CBCentralManager, willRestoreState dict: [String: Any]) {}

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        power = central.state
        if central.state == .poweredOn {
            scan(fast: isFastScan)
        } else {
            let wasBusy = peripheral != nil
            reset()
            found = []
            if wasBusy { problem = "Bluetooth wurde ausgeschaltet." }  // sonst wartet das Einrichten für immer
        }
    }

    func centralManager(_ central: CBCentralManager, didDiscover p: CBPeripheral,
                        advertisementData: [String: Any], rssi: NSNumber) {
        peripherals[p.identifier] = p
        let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? p.name ?? "Babyphone"
        let strength = Double(truncating: rssi)
        guard strength < 0 else { return }  // 127 heißt: unbekannt
        if let i = found.firstIndex(where: { $0.id == p.identifier }) {
            smoothed[p.identifier] = (smoothed[p.identifier] ?? strength) * 0.8 + strength * 0.2
            // Nicht bei jedem Funkpaket die Oberfläche neu zeichnen
            if Date().timeIntervalSince(found[i].seen) > 2 || found[i].name != name {
                found[i].seen = Date()
                found[i].name = name
                found[i].strength = smoothed[p.identifier] ?? strength
            }
        } else {
            found.append(Found(id: p.identifier, name: name, seen: Date(), strength: strength))
        }
    }

    func centralManager(_ central: CBCentralManager, didConnect p: CBPeripheral) {
        p.discoverServices([BabyphoneIDs.service])
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        guard p === peripheral else { return }
        reset()
        problem = "Die Verbindung hat nicht geklappt. Versuche es noch einmal."
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        guard p === peripheral else { return }
        reset()
        if error != nil { problem = "Die Bluetooth-Verbindung ist abgerissen. Versuche es noch einmal." }
    }
}

extension BluetoothLink: @preconcurrency CBPeripheralDelegate {
    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard let service = p.services?.first(where: { $0.uuid == BabyphoneIDs.service }) else {
            problem = "Das Gerät ist kein passendes Babyphone."
            return
        }
        p.discoverCharacteristics([BabyphoneIDs.command, BabyphoneIDs.status, BabyphoneIDs.networks], for: service)
    }

    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        for c in service.characteristics ?? [] { characteristics[c.uuid] = c }
        guard characteristics.count == 3, let status = characteristics[BabyphoneIDs.status] else {
            problem = "Das Gerät ist kein passendes Babyphone."
            return
        }
        p.setNotifyValue(true, for: status)
    }

    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor c: CBCharacteristic, error: Error?) {
        guard error == nil else { return }
        isReady = true
        refreshNetworks()
    }

    func peripheral(_ p: CBPeripheral, didWriteValueFor c: CBCharacteristic, error: Error?) {
        if error != nil {
            outbox = []
            problem = "Die Übertragung hat nicht geklappt. Versuche es noch einmal."
            return
        }
        if !outbox.isEmpty { outbox.removeFirst() }
        if outbox.isEmpty { refreshStatus() } else { writeNext() }
    }

    func peripheral(_ p: CBPeripheral, didUpdateValueFor c: CBCharacteristic, error: Error?) {
        guard let data = c.value else { return }
        if c.uuid == BabyphoneIDs.status {
            // Die Benachrichtigung kann gekürzt sein. Ergibt sie kein gültiges JSON, den ganzen Wert lesen.
            if let s = try? JSONDecoder().decode(BluetoothStatus.self, from: data) {
                remember(s)
                if s.box == nil || s.box != lastBox {
                    lastBox = s.box
                    if let new = unlocked(s) { status = new }
                }
            } else if !data.isEmpty {
                p.readValue(for: c)
            }
        } else if c.uuid == BabyphoneIDs.networks {
            networks = String(decoding: data, as: UTF8.self).split(separator: "\n").map(String.init)
        }
    }
}
