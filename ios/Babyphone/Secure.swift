import CryptoKit
import Foundation

/// Verschlüsselung zum Babyphone, passend zu firmware/components/audio_stream/secure.h. Dort steht auch, warum so.
/// Noise-Protokoll (noiseprotocol.org): NNpsk0 mit dem Schlüssel des Babyphones, NN beim Koppeln.
/// Alles Mathematische kommt aus CryptoKit.
final class NoiseSession: @unchecked Sendable {
    enum Purpose: String {
        case wifi = "babyphone/wlan/1", bluetooth = "babyphone/ble/1"
        case setup = "babyphone/setup/1", pairing = "babyphone/pair/1"
    }
    enum Failure: Error { case rejected }

    static let tag = 16
    /// Nachricht ohne Inhalt, mit Schlüssel
    static let handshake = 32 + tag

    private let initiator: Bool
    private let withKey: Bool
    private let secret: Curve25519.KeyAgreement.PrivateKey
    private var remote: Curve25519.KeyAgreement.PublicKey?
    private var chain: Data
    private var hash: Data
    private var cipher: SymmetricKey?
    private var count: UInt64 = 0
    private var step = 0
    private var sending: SymmetricKey?
    private var receiving: SymmetricKey?
    var isReady: Bool { sending != nil }

    /// `key` nil: koppeln. `secret` nur für Prüfungen angeben.
    init(initiator: Bool = true, key: String?, purpose: Purpose, secret: Curve25519.KeyAgreement.PrivateKey = .init()) {
        self.initiator = initiator
        self.secret = secret
        withKey = key != nil
        let name = Data((withKey ? "Noise_NNpsk0_25519_ChaChaPoly_SHA256" : "Noise_NN_25519_ChaChaPoly_SHA256").utf8)
        hash = name.count > 32 ? Data(SHA256.hash(data: name)) : name + Data(count: 32 - name.count)
        chain = hash
        mix(hash: Data(purpose.rawValue.utf8))
        if let key {
            let parts = Self.expand(chain, Data(SHA256.hash(data: Data("babyphone psk 1\(key)".utf8))))
            chain = parts[0]
            mix(hash: parts[1])
            cipher = SymmetricKey(data: parts[2])
        }
    }

    private func mix(hash data: Data) { hash = Data(SHA256.hash(data: hash + data)) }

    private func mix(key data: Data) {
        let parts = Self.expand(chain, data)
        chain = parts[0]
        cipher = SymmetricKey(data: parts[1])
        count = 0
    }

    /// HKDF aus der Noise-Beschreibung, drei Werte
    private static func expand(_ chain: Data, _ input: Data) -> [Data] {
        func mac(_ key: Data, _ data: Data) -> Data {
            Data(HMAC<SHA256>.authenticationCode(for: data, using: SymmetricKey(data: key)))
        }
        let temp = mac(chain, input)
        let a = mac(temp, Data([1]))
        let b = mac(temp, a + [2])
        return [a, b, mac(temp, b + [3])]
    }

    private func mixSharedSecret() throws {
        guard let remote else { throw Failure.rejected }
        let shared = try secret.sharedSecretFromKeyAgreement(with: remote).withUnsafeBytes { Data($0) }
        guard shared.contains(where: { $0 != 0 }) else { throw Failure.rejected }
        mix(key: shared)
    }

    private func finish() {
        let parts = Self.expand(chain, Data())
        let first = SymmetricKey(data: parts[0]), second = SymmetricKey(data: parts[1])
        sending = initiator ? first : second
        receiving = initiator ? second : first
        cipher = nil
        chain = Data()
    }

    func writeHandshake(_ payload: Data = Data()) throws -> Data {
        guard !isReady, step == (initiator ? 0 : 1) else { throw Failure.rejected }
        var out = secret.publicKey.rawRepresentation
        mix(hash: out)
        if withKey { mix(key: out) }
        if !initiator { try mixSharedSecret() }
        var body = payload
        if let cipher {
            body = try Self.seal(payload, cipher, count, hash)
            count += 1
        }
        mix(hash: body)
        out += body
        step += 1
        if !initiator { finish() }
        return out
    }

    @discardableResult
    func readHandshake(_ message: Data) throws -> Data {
        guard !isReady, step == (initiator ? 1 : 0), message.count >= 32 else { throw Failure.rejected }
        step = -1  // nach einem Fehler geht es nicht weiter
        let bytes = Data(message)
        let point = bytes.prefix(32), body = Data(bytes.dropFirst(32))
        remote = try .init(rawRepresentation: point)
        mix(hash: point)
        if withKey { mix(key: point) }
        if initiator { try mixSharedSecret() }
        var payload = body
        if let cipher {
            payload = try Self.open(body, cipher, count, hash)
            count += 1
        }
        mix(hash: body)
        step = 1
        if initiator { finish() }
        return payload
    }

    /// Eine Nummer darf je Richtung nur ein einziges Mal benutzt werden
    func seal(_ data: Data, number: UInt64) throws -> Data {
        guard let sending else { throw Failure.rejected }
        return try Self.seal(data, sending, number, Data())
    }

    func open(_ box: Data, number: UInt64) throws -> Data {
        guard let receiving else { throw Failure.rejected }
        return try Self.open(box, receiving, number, Data())
    }

    private static func nonce(_ number: UInt64) throws -> ChaChaPoly.Nonce {
        try .init(data: Data(count: 4) + withUnsafeBytes(of: number.littleEndian) { Data($0) })
    }

    private static func seal(_ data: Data, _ key: SymmetricKey, _ number: UInt64, _ extra: Data) throws -> Data {
        let box = try ChaChaPoly.seal(data, using: key, nonce: nonce(number), authenticating: extra)
        return box.ciphertext + box.tag
    }

    private static func open(_ data: Data, _ key: SymmetricKey, _ number: UInt64, _ extra: Data) throws -> Data {
        guard data.count >= tag else { throw Failure.rejected }
        let box = try ChaChaPoly.SealedBox(nonce: nonce(number), ciphertext: data.dropLast(tag), tag: data.suffix(tag))
        return try ChaChaPoly.open(box, using: key, authenticating: extra)
    }
}

/// Verschlüsselte Bluetooth-Pakete: Kennung, Nummer (u32, kleinstes Byte zuerst), Inhalt, Prüfsumme.
/// Pakete dürfen verloren gehen, aber nie doppelt oder in falscher Reihenfolge gelten.
struct PacketCipher {
    enum Kind: UInt8 { case reason = 0x00, handshake = 0x11, data = 0x12 }
    enum Channel: UInt64 { case control = 1, events = 2, audio = 3 }
    static let overhead = 1 + 4 + NoiseSession.tag

    private var sent: [Channel: UInt32] = [:]
    private var received: [Channel: UInt32] = [:]

    /// Je Kanal ein eigener Nummernkreis
    private func number(_ channel: Channel, _ n: UInt32) -> UInt64 { channel.rawValue << 56 | UInt64(n) }

    mutating func seal(_ data: Data, _ session: NoiseSession, _ channel: Channel) -> Data? {
        let n = sent[channel, default: 0]
        guard n < .max, let box = try? session.seal(data, number: number(channel, n)) else { return nil }
        sent[channel] = n + 1
        return Data([Kind.data.rawValue]) + withUnsafeBytes(of: n.littleEndian) { Data($0) } + box
    }

    mutating func open(_ packet: Data, _ session: NoiseSession, _ channel: Channel) -> Data? {
        let bytes = Data(packet)
        guard bytes.count >= Self.overhead, bytes[0] == Kind.data.rawValue else { return nil }
        let n = (0..<4).reduce(UInt32(0)) { $0 | UInt32(bytes[1 + $1]) << (8 * UInt32($1)) }
        guard n >= received[channel, default: 0], n < .max,
              let plain = try? session.open(Data(bytes.dropFirst(5)), number: number(channel, n)) else { return nil }
        received[channel] = n + 1
        return plain
    }
}

extension Data {
    var hex: String { map { String(format: "%02x", $0) }.joined() }

    init?(hex: String) {
        guard hex.count % 2 == 0 else { return nil }
        self.init()
        var rest = Substring(hex)
        while !rest.isEmpty {
            guard let byte = UInt8(rest.prefix(2), radix: 16) else { return nil }
            append(byte)
            rest = rest.dropFirst(2)
        }
    }
}
