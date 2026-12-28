import Foundation
import Observation

/// Prüft, ob Bluetooth an einem Platz reicht: Es zählt, wie viel vom Ton wirklich ankommt.
/// Gerechnet wird wie in der Elternstation: Lücken in Paketnummern taugen nicht, weil schon das Babyphone Ton weglässt.
@MainActor
@Observable
final class RangeTest {
    enum Verdict: Int, Comparable {
        case good, tight, bad
        static func < (a: Self, b: Self) -> Bool { a.rawValue < b.rawValue }

        init(loss: Double) { self = loss < 0.02 ? .good : loss <= 0.1 ? .tight : .bad }
    }

    /// Signalstärke in dBm, je näher an 0, desto besser
    private(set) var strength: Double?
    private(set) var worstStrength: Double?
    /// Fehlender Ton der letzten 10 Sekunden, 0 bis 1
    private(set) var loss: Double?
    private(set) var worstLoss: Double?
    private(set) var drops = 0
    private(set) var dropSeconds = 0
    private(set) var isConnected = false
    /// Alle Zuhörerplätze sind belegt. Das sagt nichts über die Reichweite.
    private(set) var isBusy = false
    /// nil: Es wird noch gemessen
    private(set) var verdict: Verdict?
    private(set) var worst: Verdict?
    /// So viele Sekunden kam nichts, womit sich messen ließe
    private(set) var silentSeconds = 0

    private static let window = 10.0, rate = 16000.0

    @ObservationIgnored private var wasConnected = false
    @ObservationIgnored private var firstSound: Date?
    @ObservationIgnored private var lastSound: Date?
    @ObservationIgnored private var lastAsked: Date?
    @ObservationIgnored private var packets: [(at: Date, samples: Int)] = []
    @ObservationIgnored private var task: Task<Void, Never>?

    /// `poll` läuft jede Sekunde und sagt, ob Bluetooth steht. `silent`: Es kommt kein Ton, also noch einmal anfordern.
    func run(_ poll: @escaping (_ silent: Bool) -> Bool) {
        stop()
        task = Task { [weak self] in
            while !Task.isCancelled {
                self?.tick(poll)
                try? await Task.sleep(for: .seconds(1))
            }
        }
    }

    func stop() {
        task?.cancel()
        task = nil
    }

    func received(samples: Int, at now: Date = Date()) {
        isBusy = false
        firstSound = firstSound ?? now
        lastSound = now
        packets.append((now, samples))
    }

    /// Kein Platz frei: von vorn messen, sobald wieder Ton kommt. Schlechteste Werte und Abbrüche bleiben.
    func busy() {
        isBusy = true
        verdict = nil
        restart()
    }

    private func restart() {
        firstSound = nil
        packets = []
        loss = nil
    }

    func received(strength new: Double) {
        guard new < 0 else { return }  // 127 heißt: unbekannt
        strength = new
        worstStrength = min(worstStrength ?? new, new)
    }

    func tick(at now: Date = Date(), _ poll: (_ silent: Bool) -> Bool) {
        let quiet = { (since: Date?) in since.map { now.timeIntervalSince($0) >= 3 } ?? true }
        let ask = quiet(lastSound) && quiet(lastAsked)
        if ask { lastAsked = now }
        isConnected = poll(ask)
        silentSeconds = quiet(lastSound) ? silentSeconds + 1 : 0

        guard isConnected else {
            // Nach dem Abriss beginnt die Messung von vorn
            restart()
            isBusy = false
            strength = nil
            guard wasConnected || drops > 0 else { return }  // noch nie verbunden
            if wasConnected { drops += 1 }
            wasConnected = false
            dropSeconds += 1
            judge(.bad)
            return
        }
        wasConnected = true
        packets.removeAll { now.timeIntervalSince($0.at) >= Self.window }
        guard let firstSound, now.timeIntervalSince(firstSound) >= Self.window else {
            verdict = nil
            return
        }
        let missing = min(1, max(0, 1 - Double(packets.reduce(0) { $0 + $1.samples }) / (Self.rate * Self.window)))
        loss = missing
        worstLoss = max(worstLoss ?? 0, missing)
        judge(Verdict(loss: missing))
    }

    private func judge(_ new: Verdict) {
        verdict = new
        worst = max(worst ?? new, new)
    }

    #if DEBUG
    /// Der Simulator hat kein Bluetooth: -simRange good, tight, bad, better oder busy zeigt Beispielwerte
    static func sample(_ name: String) -> RangeTest {
        let test = RangeTest()
        test.isConnected = true
        if name == "busy" {
            test.received(strength: -62)
            test.busy()
            return test
        }
        let values: (now: Double, worst: Double, dbm: Double, low: Double) = switch name {
        case "tight": (0.05, 0.08, -84, -88)
        case "bad": (0.24, 0.31, -93, -96)
        case "better": (0.004, 0.18, -71, -92)
        default: (0.003, 0.008, -62, -67)
        }
        (test.loss, test.worstLoss, test.strength, test.worstStrength) = (values.now, values.worst, values.dbm, values.low)
        test.judge(Verdict(loss: values.worst))
        test.judge(Verdict(loss: values.now))
        return test
    }
    #endif
}
