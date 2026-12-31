import SwiftUI

/// Großer Hauptknopf
struct BigButtonStyle: ButtonStyle {
    var fill: Color = .butter
    var ink: Color = .ink
    @Environment(\.isEnabled) private var isEnabled

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.app(20, bold: true, relativeTo: .title3))
            .multilineTextAlignment(.center)
            .foregroundStyle(ink)
            .frame(maxWidth: .infinity, minHeight: 64)
            .padding(.horizontal, 20)
            .background(fill, in: .rect(cornerRadius: 32))
            .contentShape(.rect(cornerRadius: 32))
            .opacity(isEnabled ? (configuration.isPressed ? 0.75 : 1) : 0.45)
    }
}

/// Unauffälliger Knopf darunter
struct QuietButtonStyle: ButtonStyle {
    var ink: Color = .white

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.app(18, bold: true))
            .multilineTextAlignment(.center)
            .foregroundStyle(ink)
            .frame(maxWidth: .infinity, minHeight: 48)
            .contentShape(.rect)
            .opacity(configuration.isPressed ? 0.6 : 1)
    }
}

/// Runder Knopf nur mit Symbol. Der Name ist für VoiceOver und die Sprachsteuerung.
struct RoundButton: View {
    let name: String
    let symbol: String
    var ink: Color = .white
    var size: CGFloat = 44
    let action: () -> Void
    @ScaledMetric(relativeTo: .body) private var scale = 1.0

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: size * 0.42, weight: .semibold))
                .foregroundStyle(ink)
                .frame(width: size * min(scale, 1.35), height: size * min(scale, 1.35))
                .background(ink.opacity(0.14), in: .circle)
                .contentShape(.circle)
        }
        .buttonStyle(.plain)
        .accessibilityLabel(name)
    }
}

/// Überschrift mit Erklärung, wie auf allen Seiten
struct Headline: View {
    let title: String
    var text: String?
    var size: CGFloat = 44

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text(title)
                .font(.app(size, bold: true, relativeTo: .largeTitle))
                .tracking(-size * 0.02)
                .lineSpacing(-size * 0.05)
                .minimumScaleFactor(0.6)
                .fixedSize(horizontal: false, vertical: true)
                .accessibilityAddTraits(.isHeader)
                // Die ganz großen Überschriften wachsen weniger mit, sonst brechen Wörter mitten durch
                .dynamicTypeSize(...(size > 44 ? DynamicTypeSize.xxxLarge : .accessibility3))
            if let text {
                Text(text)
                    .font(.app(19))
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .dynamicTypeSize(...DynamicTypeSize.accessibility3)
    }
}

/// Seite mit Hintergrundbild, scrollbarem Inhalt und festen Knöpfen unten. So passt auch sehr große Schrift.
struct Page<Art: View, Content: View, Actions: View>: View {
    var sky: Color
    var ink: Color = .white
    /// Für Seiten mit Textfeld: iOS schiebt nur die Textzeile über die Tastatur. Mit diesem Abstand passt auch der Rand des Feldes darüber.
    var fieldMargin: CGFloat = 0
    @ViewBuilder var art: Art
    @ViewBuilder var content: Content
    @ViewBuilder var actions: Actions

    var body: some View {
        // Untereinander statt übereinander: Bei großer Schrift liefe der Inhalt sonst sichtbar hinter den Knöpfen durch
        VStack(spacing: 0) {
            ScrollView {
                VStack(alignment: .leading, spacing: 24) { content }
                    .padding(.horizontal, 24)
                    .padding(.vertical, 16)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
            .scrollBounceBehavior(.basedOnSize)
            .safeAreaPadding(.bottom, fieldMargin)
            VStack(spacing: 6) { actions }
                .padding(.horizontal, 20)
                .padding(.vertical, 12)
                .dynamicTypeSize(...DynamicTypeSize.accessibility2)
        }
        .foregroundStyle(ink)
        .background {
            ZStack {
                sky
                art.accessibilityHidden(true)
            }
            .ignoresSafeArea()
        }
    }
}

/// Hügel für die Seiten ohne Pegel
struct Hills: View {
    var back: Color
    var front: Color
    var height: CGFloat = 0.28

    var body: some View {
        GeometryReader { area in
            ZStack(alignment: .bottom) {
                Ridge(heights: (0...20).map { 0.86 + 0.14 * sin(Double($0) / 20 * 3.9) }).fill(back)
                    .frame(height: area.size.height * height)
                Ridge(heights: (0...20).map { 0.84 + 0.16 * sin(Double($0) / 20 * 3.9 + 2.2) }).fill(front)
                    .frame(height: area.size.height * height * 0.68)
            }
            .frame(maxHeight: .infinity, alignment: .bottom)
        }
    }
}

/// Auswahl aus einer Liste
struct ChoiceRow: View {
    let title: String
    var detail: String?
    let isOn: Bool
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            HStack {
                Text(title).font(.app(20, bold: true)).multilineTextAlignment(.leading)
                Spacer(minLength: 12)
                if let detail { Text(detail).font(.app(16)) }
                if isOn { Image(systemName: "checkmark").font(.system(size: 17, weight: .bold)) }
            }
            .foregroundStyle(isOn ? Color.ink : .white)
            .padding(.horizontal, 20)
            .padding(.vertical, 10)
            .frame(minHeight: 60)
            .background(isOn ? Color.butter : .white.opacity(0.16), in: .rect(cornerRadius: 30))
            .contentShape(.rect(cornerRadius: 30))
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(isOn ? .isSelected : [])
    }
}

extension Date {
    var clock: String { formatted(date: .omitted, time: .shortened) }

    /// "seit 1 Stunde 40 Minuten"
    func sinceText(now: Date) -> String {
        let minutes = Int(now.timeIntervalSince(self) / 60)
        if minutes < 1 { return "seit gerade eben" }
        return "seit \(minutes.durationText)"
    }
}

extension Int {
    /// Minuten als Text
    var durationText: String {
        let hours = self / 60, rest = self % 60
        let h = hours == 1 ? "1 Stunde" : "\(hours) Stunden", m = rest == 1 ? "1 Minute" : "\(rest) Minuten"
        return hours == 0 ? m : rest == 0 ? h : "\(h) \(m)"
    }
}

/// Apps dürfen gespeicherte WLAN-Passwörter nicht selbst lesen. Ob die Liste hinter dem Schlüssel über der Tastatur auch WLANs zeigt, sagt Apple nicht.
/// Kopieren in „Passwörter“ und hier einfügen geht ohne Tippfehler. iOS beschriftet den Knopf selbst.
struct PastePassword: View {
    @Binding var password: String

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Aus der App „Passwörter“ holen").bold()
            Text("1. Öffne die App „Passwörter“ und tippe auf „WLAN“.\n2. Tippe auf dein WLAN und kopiere das Passwort.\n3. Komm hierher zurück und tippe auf „Einsetzen“.")
                .fixedSize(horizontal: false, vertical: true)
            PasteButton(payloadType: String.self) { texts in
                guard let text = texts.first?.trimmingCharacters(in: .whitespacesAndNewlines), !text.isEmpty else { return }
                Task { @MainActor in password = text }
            }
            .buttonBorderShape(.capsule)
        }
    }
}
