import AudioToolbox
import AVFoundation
import Observation

/// Steht das iPhone auf lautlos oder sehr leise? iOS sagt der App nicht, ob es lautlos ist. Ein Systemton endet dann aber
/// sofort statt nach seiner halben Sekunde. Der Ton hier ist still, man hört ihn also nie. Das geht nur bei offener App.
/// Wie laut Mitteilungen sind, lässt sich gar nicht erfragen, nur die Medienlautstärke. Sie gilt beim Mithören.
@MainActor
@Observable
final class RingerCheck {
    private(set) var isSilent = false
    /// 0 bis 1, nil: noch nicht gelesen
    private(set) var volume: Float?
    var isQuiet: Bool { volume.map { $0 < 0.3 } ?? false }

    @ObservationIgnored private var sound: SystemSoundID = 0
    @ObservationIgnored private var startedAt: Date?
    /// Erst zwei gleiche Messungen zählen
    @ObservationIgnored private var lastFinding: Bool?
    private static let length = 0.5

    /// Immer wieder aufrufen, solange die App offen ist und etwas überwacht wird
    func check(isListening: Bool) {
        AudioOutput.sessionQueue.async {
            let session = AVAudioSession.sharedInstance()
            if !isListening {
                // Ohne eigene Audiositzung ist der Wert veraltet. Diese stört keine andere App.
                try? session.setCategory(.ambient, options: [.mixWithOthers])
                try? session.setActive(true)
            }
            let volume = session.outputVolume
            Task { @MainActor in if self.volume != volume { self.volume = volume } }
        }
        if !isListening { measure() }
    }

    /// Nach einer Pause im Hintergrund zählt die alte Messung nicht mehr
    func restart() {
        lastFinding = nil
        startedAt = nil
    }

    private func measure() {
        // Kam die Antwort nie, nach 5 Sekunden neu versuchen
        if let startedAt, Date().timeIntervalSince(startedAt) < 5 { return }
        if sound == 0 { prepare() }
        guard sound != 0 else { return }
        let start = Date()
        startedAt = start
        AudioServicesPlaySystemSoundWithCompletion(sound) { [weak self] in
            let took = Date().timeIntervalSince(start)
            Task { @MainActor in self?.finished(start, after: took) }
        }
    }

    private func finished(_ start: Date, after took: TimeInterval) {
        guard startedAt == start else { return }
        startedAt = nil
        let silent = took < Self.length * 0.4
        if lastFinding == silent, isSilent != silent { isSilent = silent }
        lastFinding = silent
    }

    /// Eine halbe Sekunde Stille als WAV-Datei
    private func prepare() {
        let rate: UInt32 = 8000, bytes = UInt32(Double(rate) * Self.length) * 2
        var wav = Data()
        func add(_ text: String) { wav.append(contentsOf: Array(text.utf8)) }
        func add32(_ value: UInt32) { withUnsafeBytes(of: value.littleEndian) { wav.append(contentsOf: $0) } }
        func add16(_ value: UInt16) { withUnsafeBytes(of: value.littleEndian) { wav.append(contentsOf: $0) } }
        add("RIFF"); add32(36 + bytes); add("WAVEfmt "); add32(16); add16(1); add16(1)
        add32(rate); add32(rate * 2); add16(2); add16(16); add("data"); add32(bytes)
        wav.append(Data(count: Int(bytes)))
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("stille.wav")
        guard (try? wav.write(to: url)) != nil, AudioServicesCreateSystemSoundID(url as CFURL, &sound) == kAudioServicesNoError else {
            sound = 0
            return
        }
        // Als Ton der Oberfläche richtet er sich nach „lautlos“
        var yes: UInt32 = 1
        AudioServicesSetProperty(kAudioServicesPropertyIsUISound, UInt32(MemoryLayout<SystemSoundID>.size), &sound, UInt32(MemoryLayout<UInt32>.size), &yes)
    }
}
