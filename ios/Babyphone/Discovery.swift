import Foundation
import Network
import Observation

/// Findet Babyphones im aktuellen WLAN per Bonjour, unabhängig von ihrer IP-Adresse
@MainActor
@Observable
final class Discovery {
    private(set) var endpoints: [String: NWEndpoint] = [:]
    @ObservationIgnored private var browser: NWBrowser?

    func start() {
        guard browser == nil else { return }
        let b = NWBrowser(for: .bonjour(type: BabyphoneIDs.bonjourType, domain: nil), using: .tcp)
        b.browseResultsChangedHandler = { [weak self] results, _ in
            var found: [String: NWEndpoint] = [:]
            for r in results {
                if case .service(let name, _, _, _) = r.endpoint { found[name] = r.endpoint }
            }
            Task { @MainActor in if self?.endpoints != found { self?.endpoints = found } }
        }
        b.stateUpdateHandler = { [weak self] state in
            // Nach WLAN-Wechseln kann der Browser ausfallen; dann neu anlegen
            if case .failed = state {
                Task { @MainActor in
                    self?.restart()
                }
            }
        }
        b.start(queue: .main)
        browser = b
    }

    func restart() {
        browser?.cancel()
        browser = nil
        start()
    }
}
