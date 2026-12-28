import SwiftUI

/// Zeigt, ob Bluetooth dort reicht, wo das iPhone nachts liegt
struct RangeView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    private var range: RangeTest? { monitor.range }
    private var verdict: RangeTest.Verdict? { range?.verdict }

    var body: some View {
        Page(sky: sky, ink: ink) { Color.clear } content: {
            VStack(alignment: .leading, spacing: 12) {
                Headline(title: title, text: text)
                if let verdict, let worst = range?.worst, worst > verdict {
                    Text("Gerade ist es besser, seit dem Start war es aber zeitweise zu schwach.")
                        .font(.app(19, bold: true))
                }
            }
            if verdict == nil, range != nil { ProgressView().controlSize(.large).tint(ink) }
            if let range {
                VStack(spacing: 10) {
                    row("Signalstärke", range.strength.map { "\(Int($0)) dBm" }, worst: range.worstStrength.map { "\(Int($0)) dBm" })
                    row("Fehlender Ton", range.loss.map(percent), worst: range.worstLoss.map(percent))
                    row("Abbrüche", "\(range.drops)", worst: nil, note: range.drops > 0 ? "zusammen \(range.dropSeconds) s" : nil)
                }
            }
            Text("Gemessen wird nur Bluetooth, auch wenn WLAN da ist. Meldungen kommen dabei weiter an.").font(.app(16))
        } actions: {
            Button("Neu messen") {
                monitor.endRangeTest()
                monitor.startRangeTest()
            }
            .buttonStyle(BigButtonStyle(fill: verdict == .tight ? .ink : verdict == .bad ? .white : .butter,
                                        ink: verdict == .tight ? .butter : verdict == .bad ? Color(rgb: 0x8A121B) : .ink))
        }
        .animation(reduceMotion ? nil : .easeInOut(duration: 0.35), value: verdict)
        .toolbarBackground(.hidden, for: .navigationBar)
        .toolbarColorScheme(verdict == .tight ? .light : .dark, for: .navigationBar)
        .tint(ink)
        .onAppear { monitor.startRangeTest() }
        .onDisappear { monitor.endRangeTest() }
        .onChange(of: verdict) { _, new in
            if new != nil { announce() }
        }
        .onChange(of: range?.isBusy) { _, busy in
            if busy == true { announce() }
        }
    }

    private func announce() { AccessibilityNotification.Announcement("\(title). \(text)").post() }

    private var sky: Color {
        switch verdict {
        case nil, .good: .night
        case .tight: .alarm
        case .bad: .danger
        }
    }

    private var ink: Color { verdict == .tight ? .ink : .white }

    private var title: String {
        guard let range else { return "Messung beendet" }
        return switch range.verdict {
        case nil: range.isBusy ? "Belegt" : range.isConnected ? "Messe …" : "Verbinde …"
        case .good: "Reicht gut"
        case .tight: "Reicht knapp"
        case .bad: "Reicht nicht"
        }
    }

    private var text: String {
        guard let range else { return "Tippe auf „Neu messen“, um es noch einmal zu versuchen." }
        switch range.verdict {
        case nil where range.isBusy:
            return "Gerade hören schon andere mit. Die Messung geht weiter, sobald ein Platz frei ist."
        case nil:
            // Ohne diesen Hinweis bliebe die Seite einfach stehen
            return range.silentSeconds > 15
                ? "Es kommt noch kein Ton an. Geh näher an das Babyphone."
                : "Leg das iPhone dorthin, wo es nachts liegt, und warte 10 Sekunden."
        case .good: return "Der Ton kommt vollständig an. Schließ auch die Türen, wie nachts."
        case .tight: return "Ein Teil des Tons fehlt. Stell das iPhone oder das Babyphone etwas näher."
        case .bad: return "Hier kommt zu wenig an. Nimm WLAN und lass das Display an."
        }
    }

    /// Unter 10 % mit einer Nachkommastelle, damit die Grenze bei 2 % zu erkennen ist
    private func percent(_ value: Double) -> String {
        (value * 100).formatted(.number.precision(.fractionLength(value < 0.0995 ? 1 : 0))) + " %"
    }

    private func row(_ name: String, _ value: String?, worst: String?, note: String? = nil) -> some View {
        HStack(alignment: .firstTextBaseline) {
            Text(name).font(.app(18))
            Spacer(minLength: 12)
            VStack(alignment: .trailing, spacing: 2) {
                Text(value ?? "–").font(.app(20, bold: true)).monospacedDigit()
                if let small = worst.map({ "schlechtester Wert \($0)" }) ?? note {
                    Text(small).font(.app(15)).monospacedDigit().multilineTextAlignment(.trailing)
                }
            }
        }
        .padding(.horizontal, 20)
        .padding(.vertical, 10)
        .frame(minHeight: 60)
        .background(ink.opacity(0.14), in: .rect(cornerRadius: 24))
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(name)
        .accessibilityValue([value ?? "noch kein Wert", worst.map { "schlechtester Wert \($0)" } ?? note].compactMap { $0 }.joined(separator: ", "))
    }
}
