import Foundation

/// Sprache der dauerhaften Bluetooth-Verbindung, passend zu firmware/components/babyphone/live_protocol.h.
/// Ohne CoreBluetooth, damit sie sich am Mac prüfen lässt (simulator/live_protocol_test.sh).
enum LiveProtocol {
    /// Stücke zu höchstens `size` Byte; das erste Byte markiert Anfang (1) und Ende (2)
    static func split(_ text: String, size: Int) -> [Data] {
        let bytes = Data(text.utf8)
        var parts: [Data] = []
        var offset = 0
        repeat {
            let end = min(offset + size - 1, bytes.count)
            let flags: UInt8 = (offset == 0 ? 1 : 0) | (end == bytes.count ? 2 : 0)
            parts.append(Data([flags]) + bytes[offset..<end])
            offset = end
        } while offset < bytes.count
        return parts
    }

    private static let steps: [Int32] = [
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28,
        31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
        130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494,
        544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
        2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
        9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
    ]
    private static let moves: [Int32] = [-1, -1, -1, -1, 2, 4, 6, 8]

    /// Ein Tonpaket: Nummer (u16), Startwert (i16), Startindex (u8), dann IMA-ADPCM. Ergebnis: 16 Bit mono, 16 kHz.
    static func unpackAudio(_ packet: Data) -> Data? {
        let bytes = [UInt8](packet)
        guard bytes.count > 5, bytes[4] <= 88 else { return nil }
        return decode(bytes[5...], start: Int16(bitPattern: UInt16(bytes[2]) | UInt16(bytes[3]) << 8), index: bytes[4])
    }

    /// Ein Block einer WAV-Datei mit IMA-ADPCM: Startwert (i16), Startindex (u8), 0, dann IMA-ADPCM. Der Startwert zählt mit.
    static func unpackBlock(_ bytes: [UInt8]) -> Data? {
        guard bytes.count > 4, bytes[2] <= 88 else { return nil }
        return Data(bytes[0..<2]) + decode(bytes[4...], start: Int16(bitPattern: UInt16(bytes[0]) | UInt16(bytes[1]) << 8), index: bytes[2])
    }

    private static func decode(_ codes: ArraySlice<UInt8>, start: Int16, index startIndex: UInt8) -> Data {
        var value = Int32(start)
        var index = Int32(startIndex)
        var out = Data(capacity: codes.count * 4)
        func decode(_ code: UInt8) {
            let s = steps[Int(index)]
            var diff = s >> 3
            if code & 4 != 0 { diff += s }
            if code & 2 != 0 { diff += s >> 1 }
            if code & 1 != 0 { diff += s >> 2 }
            value = min(32767, max(-32768, value + (code & 8 != 0 ? -diff : diff)))
            index = min(88, max(0, index + moves[Int(code & 7)]))
            let sample = UInt16(bitPattern: Int16(value))
            out.append(UInt8(sample & 0xFF))
            out.append(UInt8(sample >> 8))
        }
        for byte in codes {
            decode(byte & 0x0F)
            decode(byte >> 4)
        }
        return out
    }
}
