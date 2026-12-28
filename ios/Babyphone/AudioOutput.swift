import AVFoundation

/// Spielt den Ton des Babyphones ab, und zwar nur beim Mithören. Sonst ist die Audiositzung aus, damit andere Apps
/// ungestört Ton abspielen können. Beim Mithören läuft der Ton auch bei gesperrtem iPhone weiter.
@MainActor
final class AudioOutput {
    private var engine = AVAudioEngine()
    private var voice = AVAudioPlayerNode()
    private let format = AVAudioFormat(standardFormatWithSampleRate: 16000, channels: 1)!
    private var observers: [NSObjectProtocol] = []
    private var queued = 0
    private var reserve = AudioReserve()
    /// So viele Abtastwerte noch auslassen, um aufzuholen
    private var skip = 0
    private var generation = 0
    private var carry = Data()
    private(set) var active = false
    private var starting = false
    /// Das Umschalten der Audiositzung kann dauern und soll die Oberfläche nicht blockieren
    private static let sessionQueue = DispatchQueue(label: "babyphone.audio")

    private var lastPlayed = Date.distantPast
    /// Kommt gerade wirklich hörbarer Ton aus dem iPhone?
    var isAudible: Bool {
        engine.isRunning && Date().timeIntervalSince(lastPlayed) < 2 && AVAudioSession.sharedInstance().outputVolume > 0
    }

    /// Verstärkung in dB
    var gain: Double = 12

    init() {
        connect()
        // Der Tondienst von iOS ist abgestürzt: Alles von vorher ist danach unbrauchbar
        observers.append(NotificationCenter.default.addObserver(forName: AVAudioSession.mediaServicesWereResetNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.rebuild() }
        })
    }

    private func connect() {
        engine.attach(voice)
        engine.connect(voice, to: engine.mainMixerNode, format: format)
    }

    private func rebuild() {
        engine = AVAudioEngine()
        voice = AVAudioPlayerNode()
        connect()
        resetVoice()
        ensureRunning()
    }

    func start() {
        active = true
        reserve = AudioReserve()
        if observers.count == 1 {
            let nc = NotificationCenter.default
            observers.append(nc.addObserver(forName: AVAudioSession.interruptionNotification, object: nil, queue: .main) { [weak self] note in
                let raw = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt
                guard raw == AVAudioSession.InterruptionType.ended.rawValue else { return }
                MainActor.assumeIsolated { self?.ensureRunning() }
            })
            observers.append(nc.addObserver(forName: .AVAudioEngineConfigurationChange, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.ensureRunning() }
            })
        }
        ensureRunning()
    }

    func stop() {
        active = false
        resetVoice()
        voice.stop()
        engine.stop()
        Self.sessionQueue.async {
            try? AVAudioSession.sharedInstance().setActive(false, options: .notifyOthersOnDeactivation)
        }
    }

    /// Wird regelmäßig aufgerufen, z. B. nach einem Telefonat
    func ensureRunning() {
        guard active, !starting, !engine.isRunning else { return }
        starting = true
        Self.sessionQueue.async { [weak self] in
            let result = Result {
                let session = AVAudioSession.sharedInstance()
                try session.setCategory(.playback, mode: .default, options: [.mixWithOthers])
                try session.setActive(true)
            }
            DispatchQueue.main.async { self?.sessionReady(result) }
        }
    }

    private func sessionReady(_ result: Result<Void, Error>) {
        starting = false
        guard active else {  // inzwischen beendet
            stop()
            return
        }
        guard !engine.isRunning else { return }
        do {
            try result.get()
            try engine.start()
            resetVoice()
        } catch {
            print("Audio konnte nicht starten: \(error)")
        }
    }

    func resetVoice() {
        generation += 1
        queued = 0
        carry = Data()
        skip = 0
        reserve.startWindow()
        voice.stop()
    }

    /// 16 Bit mono, 16 kHz
    func play(_ data: Data) {
        guard engine.isRunning else { return }
        carry.append(data)
        let samples = carry.count / 2
        guard samples >= 512 else { return }  // 32 ms sammeln
        // Hinkt die Wiedergabe zu weit hinterher, lieber etwas auslassen als verzögert hören
        guard skip == 0, queued < AudioReserve.limit else {
            skip = max(0, skip - samples)
            carry = Data()
            return
        }
        let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(samples))!
        buffer.frameLength = AVAudioFrameCount(samples)
        let out = buffer.floatChannelData![0]
        let factor = Float(pow(10, gain / 20)) / 32768
        carry.withUnsafeBytes { raw in
            for i in 0..<samples {
                let v = Int16(littleEndian: raw.loadUnaligned(fromByteOffset: i * 2, as: Int16.self))
                out[i] = tanh(Float(v) * factor)  // weich begrenzen statt übersteuern
            }
        }
        carry = Data(carry.dropFirst(samples * 2))

        lastPlayed = Date()
        queued += samples
        let current = generation
        voice.scheduleBuffer(buffer, completionCallbackType: .dataConsumed) { [weak self] _ in
            Task { @MainActor in
                guard let self, self.generation == current else { return }
                self.queued -= samples
                guard self.voice.isPlaying else { return }
                if self.queued == 0 {
                    self.voice.pause()  // erst wieder Vorrat sammeln, sonst stottert jedes einzelne Stück
                    self.reserve.ranDry()
                } else {
                    self.skip += self.reserve.played(samples, left: self.queued)
                }
            }
        }
        // Erst mit etwas Vorrat beginnen, damit es im WLAN nicht stottert
        if !voice.isPlaying, queued >= reserve.target { voice.play() }
    }
}
