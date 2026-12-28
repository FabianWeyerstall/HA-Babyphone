import Foundation
import Network

/// Fehlerprotokoll der Verbindungen, nicht in der Oberfläche. Liegt unter „linkLog“ in den Einstellungen der App und lässt
/// sich am Mac auslesen. Ohne Schlüssel, WLAN-Namen und IP-Adressen.
@MainActor
final class LinkLog {
    struct Entry: Codable {
        let date: Date
        let way: String
        let why: String
        /// So viele Sekunden stand die Verbindung. nil: kam nicht zustande.
        let stood: Int?
        let inBackground: Bool
        /// Wiederholt sich derselbe Fehlversuch, zählt er hier, sonst wäre ein langer Ausfall allein schon das ganze Protokoll
        var count = 1
        var last: Date?
    }

    private static let limit = 200
    private var entries = Storage.load([Entry].self, "linkLog") ?? []
    private var saving: Task<Void, Never>?

    func add(_ way: String, _ why: String, since: Date? = nil, inBackground: Bool) {
        let now = Date()
        // Je Runde gibt es bis zu drei Wege und den Ton, deshalb nicht nur den letzten Eintrag vergleichen
        if since == nil, let i = entries.indices.suffix(4).last(where: { i in
            let e = entries[i]
            return e.stood == nil && e.way == way && e.why == why && e.inBackground == inBackground && now.timeIntervalSince(e.last ?? e.date) < 120
        }), !entries[i...].contains(where: { $0.stood != nil }) {
            entries[i].count += 1
            entries[i].last = now
        } else {
            entries.append(.init(date: now, way: way, why: why, stood: since.map { Int(now.timeIntervalSince($0)) }, inBackground: inBackground))
            entries.removeFirst(max(0, entries.count - Self.limit))
        }
        guard saving == nil else { return }
        // Gesammelt schreiben. Angehalten wird die App erst nach endBackgroundTask(), das vorher sichert.
        saving = Task { [weak self] in
            try? await Task.sleep(for: .seconds(5))
            self?.save()
        }
    }

    func save() {
        guard let saving else { return }
        saving.cancel()
        self.saving = nil
        Storage.save(entries, "linkLog")
    }
}

extension Route {
    var label: String {
        if case .hostPort = endpoint { return wifiOnly ? "letzte Adresse, nur WLAN" : "letzte Adresse, VPN erlaubt" }
        return "Name, nur WLAN"
    }
}

extension HTTPStream {
    /// Warum es zu Ende ging, in Worten für das Fehlerprotokoll
    func reason(_ error: Error?, silence: Int) -> String {
        switch error {
        case nil: "geschlossen"
        case LinkError.timeout?:
            switch stage {
            case .connecting: "keine Antwort beim Verbinden"
            case .handshake: "Stille beim Schlüsseltausch"
            case .answer: "Stille vor der Antwort"
            case .open: "Stille \(silence) s"
            }
        case LinkError.busy?: "besetzt (503)"
        case LinkError.closed?: stage == .open ? "geschlossen" : "geschlossen vor der Antwort"
        case LinkError.badKey?: "Schlüssel abgelehnt"
        case LinkError.locked?: "gesperrt (429)"
        case LinkError.outdated?: "alte Firmware"
        case LinkError.http(let code)?: "HTTP \(code)"
        case NWError.posix(let code)? where code == .ECONNREFUSED: "Verbindung abgelehnt"
        case NWError.posix(let code)?: "Netzfehler \(code.rawValue)"
        default: "anderer Fehler"
        }
    }
}
