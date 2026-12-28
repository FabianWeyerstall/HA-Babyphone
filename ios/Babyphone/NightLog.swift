import Foundation
import Observation

/// Lautstärke je Minute für die Ansicht der Nacht. Nur Zahlen, kein Ton. Nach drei Tagen fällt alles weg.
@MainActor
@Observable
final class NightLog {
    /// Minute seit 1970 -> lautester Pegel in dB
    private(set) var minutes: [Int: Int] = [:]
    @ObservationIgnored private var unsaved = 0
    private static let keep = 3 * 24 * 60
    @ObservationIgnored private let file: URL
    private static func file(_ name: String) -> URL { .applicationSupportDirectory.appending(path: "night-\(name).json") }

    /// Bis 4.0.6 gab es nur eine Datei für alle
    static func migrate(to name: String) {
        try? FileManager.default.moveItem(at: .applicationSupportDirectory.appending(path: "night.json"), to: file(name))
    }

    init(name: String) {
        file = Self.file(name)
        guard let data = try? Data(contentsOf: file) else { return }
        minutes = (try? JSONDecoder().decode([Int: Int].self, from: data)) ?? [:]
    }

    func add(_ db: Double, at date: Date) {
        let minute = Int(date.timeIntervalSince1970 / 60)
        let value = Int(db.rounded())
        guard value > minutes[minute] ?? 0 else { return }
        if minutes[minute] == nil {
            unsaved += 1
            if minutes.count > Self.keep { minutes = minutes.filter { $0.key > minute - Self.keep } }
        }
        minutes[minute] = value
        if unsaved >= 5 { save() }
    }

    func save() {
        unsaved = 0
        try? FileManager.default.createDirectory(at: .applicationSupportDirectory, withIntermediateDirectories: true)
        try? JSONEncoder().encode(minutes).write(to: file, options: [.atomic, .completeFileProtectionUntilFirstUserAuthentication])
    }

    func delete() { try? FileManager.default.removeItem(at: file) }

    func clear() {
        minutes = [:]
        save()
    }

    /// Minutenwerte in einem Zeitraum, der Reihe nach
    func levels(in range: Range<Date>) -> [(date: Date, db: Double)] {
        let from = Int(range.lowerBound.timeIntervalSince1970 / 60), to = Int(range.upperBound.timeIntervalSince1970 / 60)
        return minutes.filter { $0.key >= from && $0.key < to }
            .sorted { $0.key < $1.key }
            .map { (Date(timeIntervalSince1970: Double($0.key) * 60), Double($0.value)) }
    }

    /// So oft hätte es sich in den letzten 24 Stunden bei dieser Schwelle gemeldet. nil: zu wenig aufgezeichnet.
    func alerts(above threshold: Double) -> Int? {
        let levels = levels(in: Date().addingTimeInterval(-86_400)..<Date().addingTimeInterval(60))
        guard levels.count >= 60 else { return nil }
        var count = 0
        var last = Date.distantPast
        for (date, db) in levels where db >= threshold {
            if date.timeIntervalSince(last) > 90 { count += 1 }
            last = date
        }
        return count
    }
}
