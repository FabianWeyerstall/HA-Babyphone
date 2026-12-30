import Foundation
import Network

enum LinkError: LocalizedError {
    case timeout, closed, badKey, locked, busy, outdated, http(Int)
    var isRejected: Bool {
        switch self {
        case .badKey, .locked, .outdated: true
        default: false
        }
    }
    var errorDescription: String? {
        switch self {
        case .timeout: "Das Babyphone antwortet nicht."
        case .closed: "Die Verbindung wurde getrennt."
        case .badKey: "Das Babyphone kennt dieses iPhone nicht mehr. Steck es neu ein und richte es noch einmal ein."
        case .locked: "Dieses iPhone hat sich zu oft vergeblich angemeldet. In einigen Minuten geht es wieder."
        case .busy: "Es hören schon zu viele mit. Versuche es später noch einmal."
        case .outdated: "Die Software auf dem Babyphone ist zu alt für diese App. Es braucht zuerst ein Update."
        case .http(let code): "Das Babyphone hat das nicht angenommen (Fehler \(code))."
        }
    }
}

/// Verständlicher Text für jeden Fehler, nie die technische Meldung von iOS
func userText(_ error: Error) -> String {
    (error as? LinkError)?.errorDescription ?? "Das Babyphone hat nicht geantwortet. Versuche es noch einmal."
}

/// Wohin und über welche Schnittstelle verbunden wird
struct Route: Sendable {
    let endpoint: NWEndpoint
    /// Nur über WLAN, damit ein VPN auf dem iPhone den Weg zum Babyphone nicht umleitet
    let wifiOnly: Bool

    var parameters: NWParameters {
        let tcp = NWProtocolTCP.Options()
        tcp.connectionTimeout = 5
        tcp.noDelay = true
        let p = NWParameters(tls: nil, tcp: tcp)
        #if !targetEnvironment(simulator)
        if wifiOnly { p.requiredInterfaceType = .wifi }
        #endif
        return p
    }
}

extension Route {
    init(host: String, wifiOnly: Bool) {
        self.init(endpoint: .hostPort(host: .init(host), port: .init(rawValue: BabyphoneIDs.port)!), wifiOnly: wifiOnly)
    }

    var host: String? {
        guard case .hostPort(let host, _) = endpoint else { return nil }
        return "\(host)"
    }

    /// Nimmt dort jemand eine Verbindung an? Ob es das richtige Babyphone ist, zeigt erst der Schlüssel.
    private func answers() async -> Bool {
        let connection = NWConnection(to: endpoint, using: parameters)
        let results = AsyncStream<Bool> { result in
            connection.stateUpdateHandler = { state in
                switch state {
                case .ready: result.yield(true); result.finish()
                case .failed, .cancelled: result.finish()
                default: break
                }
            }
        }
        connection.start(queue: .global())
        let limit = Task {
            try? await Task.sleep(for: .seconds(4))
            connection.cancel()
        }
        defer {
            limit.cancel()
            connection.cancel()
        }
        for await result in results { return result }
        return false
    }

    static func firstAnswering(_ routes: [Route]) async -> Route? {
        await withTaskGroup(of: Route?.self) { group in
            for route in routes { group.addTask { await route.answers() ? route : nil } }
            for await route in group {
                guard let route else { continue }
                group.cancelAll()
                return route
            }
            return nil
        }
    }
}

/// Schlanker HTTP-Client auf NWConnection, immer verschlüsselt (siehe Secure.swift und SecureSocket in der Firmware): Der Tonstrom endet nie, und wir müssen die Schnittstelle bestimmen können.
final class HTTPStream: @unchecked Sendable {
    private let connection: NWConnection
    private let queue = DispatchQueue(label: "babyphone.http")
    /// Das Ende kam zusammen mit den letzten Daten. Ein weiteres Lesen ergäbe Fehler 96 (ENODATA).
    private var ended = false
    private var session: NoiseSession?
    private var sent: UInt64 = 0
    private var received: UInt64 = 0
    /// Angekommen, aber noch nicht entschlüsselt
    private var raw = Data()
    /// Wie weit es kam, für das Fehlerprotokoll
    enum Stage { case connecting, handshake, answer, open }
    private(set) var stage = Stage.connecting
    /// Aus dem Kopf der Antwort. Fehlt bei den endlosen Strömen.
    private var contentLength: Int?

    init(route: Route) {
        connection = NWConnection(to: route.endpoint, using: route.parameters)
    }

    deinit { connection.cancel() }

    func close() { connection.cancel() }

    /// IP-Adresse der Gegenstelle, sobald verbunden
    var remoteHost: String? {
        guard case .hostPort(let host, _)? = connection.currentPath?.remoteEndpoint else { return nil }
        return "\(host)".split(separator: "%").first.map(String.init)
    }

    /// Sendet die Anfrage und liefert den Inhalt stückweise. `idleTimeout` gilt für jedes einzelne Stück.
    func open(_ method: String = "GET", path: String, key: String, body: Data = Data(),
              idleTimeout: Double = 6) async throws -> AsyncThrowingStream<Data, Error> {
        try await connect()
        stage = .handshake
        try await secure(key: key)
        stage = .answer
        var request = Data("""
        \(method) \(path) HTTP/1.1\r
        Host: babyphone\r
        Content-Length: \(body.count)\r
        Connection: close\r
        \r

        """.utf8)
        request.append(body)
        try await sendSealed(request)

        var buffer = Data()
        let separator = Data("\r\n\r\n".utf8)
        while buffer.range(of: separator) == nil {
            guard buffer.count < 4096, let chunk = try await receive(timeout: idleTimeout) else { throw LinkError.closed }
            buffer.append(chunk)
        }
        let end = buffer.range(of: separator)!
        let head = String(decoding: buffer[..<end.lowerBound], as: UTF8.self)
        let code = head.split(separator: " ").dropFirst().first.flatMap { Int($0) } ?? 0
        switch code {
        case 200: break
        case 401: throw LinkError.badKey
        case 429: throw LinkError.locked
        case 503: throw LinkError.busy
        default: throw LinkError.http(code)
        }

        for line in head.components(separatedBy: "\r\n") where line.lowercased().hasPrefix("content-length:") {
            contentLength = Int(line.dropFirst(15).trimmingCharacters(in: .whitespaces))
        }

        stage = .open
        let rest = Data(buffer[end.upperBound...])
        return AsyncThrowingStream { continuation in
            let task = Task { [self] in
                do {
                    if !rest.isEmpty { continuation.yield(rest) }
                    while let chunk = try await receive(timeout: idleTimeout) { continuation.yield(chunk) }
                    continuation.finish()
                } catch {
                    continuation.finish(throwing: error)
                }
                close()
            }
            continuation.onTermination = { [connection] _ in
                task.cancel()
                connection.cancel()
            }
        }
    }

    /// Einfache Anfrage, die den ganzen Inhalt zurückgibt. Reißt die Verbindung vor einer vollständigen Antwort ab,
    /// folgt ein zweiter Versuch. Alle Anfragen dieser Art dürfen doppelt ankommen.
    static func request(_ method: String = "GET", _ path: String, key: String, body: Data = Data(),
                        route: Route) async throws -> Data {
        do {
            return try await requestOnce(method, path, key: key, body: body, route: route)
        } catch LinkError.closed {
        } catch is NWError {
        }
        try await Task.sleep(for: .milliseconds(300))
        return try await requestOnce(method, path, key: key, body: body, route: route)
    }

    private static func requestOnce(_ method: String, _ path: String, key: String, body: Data,
                                    route: Route) async throws -> Data {
        let stream = HTTPStream(route: route)
        defer { stream.close() }
        var all = Data()
        for try await chunk in try await stream.open(method, path: path, key: key, body: body) {
            all.append(chunk)
            if let length = stream.contentLength, all.count >= length { return all }
        }
        if let length = stream.contentLength, all.count < length { throw LinkError.closed }
        return all
    }

    // MARK: - Verschlüsselung

    private func secure(key: String) async throws {
        let session = NoiseSession(key: key, purpose: .wifi)
        try await send(Data("BPN1".utf8) + session.writeHandshake())
        guard try await fill(1, timeout: 6) else { throw LinkError.closed }
        switch raw.removeFirst() {
        case 0: break
        case 1: throw LinkError.badKey
        case 2: throw LinkError.locked
        default:
            // Klartext: überlastet (503) oder alte Firmware
            _ = try? await fill(12, timeout: 2)
            throw String(decoding: raw, as: UTF8.self).contains(" 503") ? LinkError.busy : LinkError.outdated
        }
        guard try await fill(NoiseSession.handshake, timeout: 6) else { throw LinkError.closed }
        do { try session.readHandshake(take(NoiseSession.handshake)) } catch { throw LinkError.badKey }
        self.session = session
    }

    private func sendSealed(_ data: Data) async throws {
        guard let session else { throw LinkError.closed }
        var rest = data
        while !rest.isEmpty {
            let box = try session.seal(Data(rest.prefix(1024)), number: sent)
            sent += 1
            try await send(Data([UInt8(box.count >> 8), UInt8(box.count & 0xFF)]) + box)
            rest = Data(rest.dropFirst(1024))
        }
    }

    /// Nächstes entschlüsseltes Stück. nil bedeutet: Gegenstelle hat ordentlich geschlossen.
    private func receive(timeout: Double) async throws -> Data? {
        guard let session else { throw LinkError.closed }
        guard try await fill(2, timeout: timeout) else { return nil }
        let head = take(2)
        let size = Int(head[0]) << 8 | Int(head[1])
        guard size >= NoiseSession.tag, size <= 1024 + NoiseSession.tag,
              try await fill(size, timeout: timeout) else { throw LinkError.closed }
        defer { received += 1 }
        do { return try session.open(take(size), number: received) } catch {
            close()  // unterwegs verändert
            throw LinkError.closed
        }
    }

    /// Wartet, bis so viele Bytes da sind. false: vorher geschlossen.
    private func fill(_ count: Int, timeout: Double) async throws -> Bool {
        while raw.count < count {
            guard let chunk = try await receiveRaw(timeout: timeout) else { return false }
            raw.append(chunk)
        }
        return true
    }

    private func take(_ count: Int) -> Data {
        let part = Data(raw.prefix(count))
        raw = Data(raw.dropFirst(count))
        return part
    }

    // MARK: - NWConnection in async

    private func connect() async throws {
        let once = Once()
        try await withTaskCancellationHandler {
            try await withCheckedThrowingContinuation { (c: CheckedContinuation<Void, Error>) in
                connection.stateUpdateHandler = { [connection] state in
                    switch state {
                    case .ready:
                        once.run { c.resume() }
                    case .waiting(let error) where error == .posix(.ECONNREFUSED):
                        // Da ist niemand (mehr): gleich den nächsten Weg versuchen
                        once.run { c.resume(throwing: error) }
                        connection.cancel()
                    case .failed(let error):
                        once.run { c.resume(throwing: error) }
                        connection.cancel()
                    case .cancelled:
                        once.run { c.resume(throwing: LinkError.closed) }
                    default:
                        break
                    }
                }
                connection.start(queue: queue)
                // .waiting (kein WLAN) endet sonst nie
                queue.asyncAfter(deadline: .now() + 6) { [connection] in
                    once.run {
                        c.resume(throwing: LinkError.timeout)
                        connection.cancel()
                    }
                }
            }
        } onCancel: {
            connection.cancel()
        }
    }

    private func send(_ data: Data) async throws {
        try await withCheckedThrowingContinuation { (c: CheckedContinuation<Void, Error>) in
            connection.send(content: data, completion: .contentProcessed { error in
                if let error { c.resume(throwing: error) } else { c.resume() }
            })
        }
    }

    /// nil bedeutet: Gegenstelle hat ordentlich geschlossen
    private func receiveRaw(timeout: Double) async throws -> Data? {
        if ended { return nil }
        let once = Once()
        return try await withCheckedThrowingContinuation { (c: CheckedContinuation<Data?, Error>) in
            connection.receive(minimumIncompleteLength: 1, maximumLength: 16384) { [self] data, _, done, error in
                once.run {
                    if done { ended = true }
                    if let data, !data.isEmpty {
                        c.resume(returning: data)
                    } else if done {
                        c.resume(returning: nil)
                    } else {
                        c.resume(throwing: error ?? LinkError.closed)
                    }
                }
            }
            queue.asyncAfter(deadline: .now() + timeout) { [weak self] in
                once.run {
                    c.resume(throwing: LinkError.timeout)
                    self?.connection.cancel()
                }
            }
        }
    }
}

/// Führt genau einen von mehreren konkurrierenden Abschlüssen aus
private final class Once: @unchecked Sendable {
    private let lock = NSLock()
    private var done = false
    func run(_ block: () -> Void) {
        lock.lock()
        let first = !done
        done = true
        lock.unlock()
        if first { block() }
    }
}
