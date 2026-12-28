import SwiftUI

/// Eine Nacht: Lautstärke als Bergrücken, darunter jedes Geräusch mit Uhrzeit
struct HistoryView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dismiss) private var dismiss
    /// 0 ist die letzte Nacht, 1 die davor
    @State private var back = 0

    /// Von Mittag bis Mittag
    private var range: Range<Date> {
        let calendar = Calendar.current
        let noon = calendar.date(bySettingHour: 12, minute: 0, second: 0, of: .now)!
        let latest = noon > .now ? calendar.date(byAdding: .day, value: -1, to: noon)! : noon
        let start = calendar.date(byAdding: .day, value: -back, to: latest)!
        return start..<calendar.date(byAdding: .day, value: 1, to: start)!
    }

    var body: some View {
        let entries = monitor.history.filter { range.contains($0.date) }
        let sounds = entries.filter { $0.kind == .sound }
        let levels = monitor.night?.levels(in: range) ?? []
        let quiet = longestQuiet(levels, sounds)
        VStack(spacing: 0) {
            HStack {
                RoundButton(name: "Schließen", symbol: "xmark") { dismiss() }
                Spacer()
                Text(monitor.devices.count > 1 ? "Verlauf von \(monitor.device?.title ?? "")" : "Verlauf").font(.app(18, bold: true))
            }
            .padding(.horizontal, 20)
            .padding(.top, 16)
            ScrollView {
                VStack(alignment: .leading, spacing: 20) {
                    Headline(title: headline(sounds.count),
                             text: quiet.map { "Längste Ruhe am Stück: \($0.durationText)" } ?? "Der Verlauf füllt sich, während die Überwachung läuft.",
                             size: 48)
                        .padding(.horizontal, 24)
                    if levels.count > 5 {
                        NightChart(levels: levels, sounds: sounds, threshold: monitor.threshold)
                            .accessibilityElement(children: .ignore)
                            .accessibilityLabel("Lautstärke von \(levels[0].date.clock) bis \(levels[levels.count - 1].date.clock) Uhr")
                            .accessibilityValue(sounds.isEmpty ? "Durchgehend ruhig" : "\(sounds.count) Geräusche, das lauteste mit \(Int(sounds.compactMap(\.db).max() ?? 0)) Dezibel")
                    }
                    LazyVStack(spacing: 0) {
                        ForEach(entries) { HistoryRow(entry: $0) }
                    }
                    .padding(.horizontal, 24)
                }
                .padding(.vertical, 12)
            }
            HStack {
                if back < 2 { Button("Nacht davor") { back += 1 }.buttonStyle(NightPill()) }
                if back > 0 { Button("Neuere") { back -= 1 }.buttonStyle(NightPill()) }
                Spacer(minLength: 8)
                Text("\(range.lowerBound.formatted(.dateTime.day().month())) auf \(range.upperBound.formatted(.dateTime.day().month()))")
                    .font(.app(17))
                    .multilineTextAlignment(.trailing)
            }
            .padding(.horizontal, 24)
            .padding(.vertical, 12)
        }
        .foregroundStyle(.white)
        .background(Color.night.ignoresSafeArea())
    }

    private func headline(_ count: Int) -> String {
        switch count {
        case 0: "Kein Geräusch"
        case 1: "Ein Geräusch"
        case 2...12: "\(["Zwei", "Drei", "Vier", "Fünf", "Sechs", "Sieben", "Acht", "Neun", "Zehn", "Elf", "Zwölf"][count - 2]) Geräusche"
        default: "\(count) Geräusche"
        }
    }

    /// Längste Zeit ohne Geräusch in Minuten. Lücken, in denen nicht überwacht wurde, zählen nicht mit.
    private func longestQuiet(_ levels: [(date: Date, db: Double)], _ sounds: [HistoryEntry]) -> Int? {
        guard var start = levels.first?.date else { return nil }
        var last = start, best = 0
        let marks = sounds.map(\.date).sorted()
        var next = 0
        for (date, _) in levels {
            if date.timeIntervalSince(last) > 600 { start = date }
            while next < marks.count, marks[next] <= date {
                best = max(best, Int(marks[next].timeIntervalSince(start) / 60))
                start = max(start, marks[next])
                next += 1
            }
            best = max(best, Int(date.timeIntervalSince(start) / 60))
            last = date
        }
        return best > 0 ? best : nil
    }
}

private struct NightPill: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.app(17, bold: true))
            .padding(.horizontal, 18)
            .frame(minHeight: 44)
            .background(.white.opacity(configuration.isPressed ? 0.3 : 0.16), in: .capsule)
    }
}

private struct NightChart: View {
    let levels: [(date: Date, db: Double)]
    let sounds: [HistoryEntry]
    let threshold: Double

    var body: some View {
        let start = levels[0].date, end = max(levels[levels.count - 1].date, start.addingTimeInterval(1800))
        let length = end.timeIntervalSince(start)
        VStack(spacing: 6) {
            GeometryReader { area in
                let size = area.size
                let y = { (db: Double) in size.height * (1 - (min(90, max(30, db)) - 24) / 68) }
                let x = { (date: Date) in size.width * date.timeIntervalSince(start) / length }
                Ridge(heights: buckets(start, length)).fill(Color.hill)
                Path { p in
                    p.move(to: CGPoint(x: 0, y: y(threshold)))
                    p.addLine(to: CGPoint(x: size.width, y: y(threshold)))
                }
                .stroke(.white, style: StrokeStyle(lineWidth: 2, lineCap: .round, dash: [1, 7]))
                ForEach(sounds) { sound in
                    Circle().fill(Color.alarm).frame(width: 12, height: 12)
                        .position(x: min(size.width - 8, max(8, x(sound.date))), y: y(sound.db ?? threshold))
                }
            }
            .frame(height: 190)
            HStack {
                Text("\(start.clock) Uhr")
                Spacer()
                Text("\(end.clock) Uhr")
            }
            .font(.app(15))
            .padding(.horizontal, 24)
        }
    }

    /// 90 Stützstellen, je der lauteste Wert. Ohne Aufzeichnung liegt der Berg flach.
    private func buckets(_ start: Date, _ length: TimeInterval) -> [Double] {
        var out = [Double](repeating: 30, count: 90)
        for (date, db) in levels {
            let i = min(89, Int(date.timeIntervalSince(start) / length * 90))
            out[i] = max(out[i], db)
        }
        // Bei kurzen Aufzeichnungen bleiben Stellen leer: vom linken Nachbarn übernehmen
        if levels.count < 90 { for i in 1..<90 where out[i] == 30 { out[i] = out[i - 1] } }
        return out.map { (min(90, $0) - 24) / 68 }
    }
}

struct HistoryRow: View {
    let entry: HistoryEntry

    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: 16) {
            Text(entry.date.clock).font(.app(24, bold: true)).monospacedDigit()
            Text(text).font(.app(18)).frame(maxWidth: .infinity, alignment: .leading)
            if let db = entry.db { Text("\(Int(db.rounded())) dB").font(.app(18, bold: true)).foregroundStyle(Color.butter) }
        }
        .frame(minHeight: 60)
        .overlay(alignment: .top) { Rectangle().fill(.white.opacity(0.18)).frame(height: 1) }
        .accessibilityElement(children: .combine)
    }

    private var text: String {
        switch entry.kind {
        case .sound: "Geräusch"
        case .offline: "Keine Verbindung"
        case .online: "Verbindung wiederhergestellt"
        case .mic: "Mikrofon ohne Ton"
        case .unstable: "Verbindung reißt oft ab"
        }
    }
}
