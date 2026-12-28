import Foundation

/// Der Ton über WLAN ist eine WAV-Datei ohne Ende: IMA-ADPCM mit 8 KB/s oder, bei älterer Firmware, 16 Bit PCM mit 32 KB/s.
/// Passend zu firmware/components/audio_stream/wav.h. Ohne AVFoundation, damit es sich am Mac prüfen lässt.
struct WavStream {
    private var buffer = Data()
    private var isOpen = false
    /// Länge eines ADPCM-Blocks, sonst PCM
    private var block: Int?

    /// Nimmt beliebige Stücke an und liefert 16 Bit mono, 16 kHz
    mutating func unpack(_ data: Data) throws -> Data {
        buffer.append(data)
        if !isOpen { try readHeader() }
        guard isOpen else { return Data() }
        guard let block else {
            defer { buffer = Data() }
            return buffer
        }
        var pcm = Data()
        let whole = buffer.count / block * block
        for start in stride(from: 0, to: whole, by: block) {
            guard let part = LiveProtocol.unpackBlock([UInt8](buffer.dropFirst(start).prefix(block))) else { throw LinkError.closed }
            pcm.append(part)
        }
        buffer = Data(buffer.dropFirst(whole))
        return pcm
    }

    /// Kopf: "RIFF", Länge, "WAVE", dann Abschnitte aus Name, Länge und Inhalt, bis "data" kommt
    private mutating func readHeader() throws {
        let bytes = [UInt8](buffer)
        func number(_ at: Int, _ count: Int) -> Int { (0..<count).reduce(0) { $0 | Int(bytes[at + $1]) << (8 * $1) } }
        func name(_ at: Int) -> String { String(decoding: bytes[at..<at + 4], as: UTF8.self) }
        guard bytes.count >= 12 else { return }
        guard name(0) == "RIFF", name(8) == "WAVE" else { throw LinkError.closed }
        var at = 12
        var found: Int??
        while bytes.count >= at + 8 {
            let size = number(at + 4, 4)
            if name(at) == "data" {
                guard let found else { throw LinkError.closed }
                block = found
                buffer = Data(buffer.dropFirst(at + 8))
                isOpen = true
                return
            }
            guard size <= 256 else { throw LinkError.closed }
            guard bytes.count >= at + 8 + size else { return }
            if name(at) == "fmt " {
                guard size >= 16 else { throw LinkError.closed }
                switch number(at + 8, 2) {
                case 1: found = .some(nil)
                case 0x11 where number(at + 20, 2) > 4: found = .some(number(at + 20, 2))
                default: throw LinkError.closed
                }
            }
            at += 8 + size
        }
    }
}

/// Wie viel Ton vorrätig sein soll, in Abtastwerten bei 16 kHz. Stockt es, wächst der Vorrat bis auf 2 s, denn nach einem
/// Aussetzer kommt der Ton gebündelt nach. Wird er lange nicht gebraucht, schrumpft er wieder, damit man zeitnah hört.
struct AudioReserve {
    static let smallest = 3_200, largest = 32_000
    /// Mehr wird nicht aufgehoben
    static let limit = 48_000
    private static let window = 30 * 16_000
    private(set) var target = smallest
    private var lowest = Int.max
    private var seen = 0

    /// Der Vorrat ist leer, die Wiedergabe steht
    mutating func ranDry() {
        target = min(Self.largest, target * 2)
        startWindow()
    }

    mutating func startWindow() {
        lowest = .max
        seen = 0
    }

    /// Nach jedem abgespielten Stück. Ergebnis: so viele der nächsten Abtastwerte auslassen, um aufzuholen.
    mutating func played(_ samples: Int, left: Int) -> Int {
        lowest = min(lowest, left)
        seen += samples
        guard seen >= Self.window else { return 0 }
        // `lowest` lag eine halbe Minute lang nur herum. Ein Teil bleibt als Sicherheit.
        let spare = lowest / 2
        startWindow()
        guard spare >= 3_200 else { return 0 }
        target = max(Self.smallest, target - spare)
        return spare
    }
}
