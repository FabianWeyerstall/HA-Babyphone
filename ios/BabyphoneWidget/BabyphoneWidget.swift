import ActivityKit
import SwiftUI
import WidgetKit

@main
struct BabyphoneWidgets: WidgetBundle {
    var body: some Widget { WatchActivity() }
}

/// Sperrbildschirm und Dynamic Island. Antippen öffnet die App und hört bei dem gezeigten Babyphone gleich mit.
struct WatchActivity: Widget {
    /// Bei mehreren ruhigen öffnet es nur die App
    private static func link(_ state: WatchAttributes.ContentState) -> URL {
        URL(string: "babyphone://listen/\(state.name ?? "")") ?? URL(string: "babyphone://listen")!
    }

    var body: some WidgetConfiguration {
        ActivityConfiguration(for: WatchAttributes.self) { context in
            LockScreenCard(state: context.state, isStale: context.isStale)
                .widgetURL(Self.link(context.state))
                .activityBackgroundTint(Look(context.state, context.isStale).sky)
                .activitySystemActionForegroundColor(Look(context.state, context.isStale).ink)
        } dynamicIsland: { context in
            let look = Look(context.state, context.isStale)
            return DynamicIsland {
                DynamicIslandExpandedRegion(.leading) { Moon().fill(Color.butter).frame(width: 34, height: 34).padding(6).accessibilityHidden(true) }
                DynamicIslandExpandedRegion(.center) {
                    VStack(spacing: 2) {
                        Text(look.title).font(.app(20, bold: true))
                        Text(context.state.title).font(.app(15)).foregroundStyle(Color.muted)
                    }
                }
                DynamicIslandExpandedRegion(.bottom) { Text(context.state.name == nil ? "Tippen zum Öffnen" : "Tippen und live mithören").font(.app(15)) }
            } compactLeading: {
                Moon().fill(look.accent).frame(width: 18, height: 18).accessibilityLabel(look.title)
            } compactTrailing: {
                Text(look.short).font(.app(14, bold: true)).foregroundStyle(look.accent)
            } minimal: {
                Moon().fill(look.accent).frame(width: 18, height: 18).accessibilityLabel(look.title)
            }
            .widgetURL(Self.link(context.state))
        }
    }
}

private struct Look {
    let title: String, short: String
    let sky: Color, hill: Color, ink: Color, accent: Color

    init(_ state: WatchAttributes.ContentState, _ isStale: Bool) {
        if isStale || state.mood == .paused {
            (title, short, sky, hill, ink, accent) = (state.mood == .paused ? "Überwachung pausiert" : "Keine aktuelle Meldung", "Pause", .danger, Color(rgb: 0x8A121B), .white, .white)
            return
        }
        switch state.mood {
        case .sound: (title, short, sky, hill, ink, accent) = ("Geräusch", state.db.map { "\(Int($0.rounded())) dB" } ?? "Laut", .alarm, .ink, .ink, .alarm)
        case .lost: (title, short, sky, hill, ink, accent) = ("Keine Verbindung", "Weg", .danger, Color(rgb: 0x8A121B), .white, .white)
        case .mic: (title, short, sky, hill, ink, accent) = ("Mikrofon ohne Ton", "Stumm", .danger, Color(rgb: 0x8A121B), .white, .white)
        case .listeningNoMic: (title, short, sky, hill, ink, accent) = ("Du hörst live mit", "Stumm", .danger, Color(rgb: 0x8A121B), .white, .white)
        case .searching: (title, short, sky, hill, ink, accent) = ("Verbinde …", "…", .night, .hill, .white, .butter)
        case .listening: (title, short, sky, hill, ink, accent) = ("Du hörst live mit", "Ton", .hill, .night, .white, .butter)
        default: (title, short, sky, hill, ink, accent) = (state.count.map { "\($0) Babyphones ruhig" } ?? "Alles ruhig", "Ruhig", .night, .hill, .white, .butter)
        }
    }
}

private struct LockScreenCard: View {
    let state: WatchAttributes.ContentState
    let isStale: Bool

    var body: some View {
        let look = Look(state, isStale)
        HStack(alignment: .top) {
            VStack(alignment: .leading, spacing: 3) {
                Text(look.title).font(.app(24, bold: true))
                Text(line).font(.app(16))
                Spacer(minLength: 10)
                Text(isStale || state.mood == .paused ? "Tippen, damit es weitergeht" : state.name == nil ? "Tippen zum Öffnen" : "Tippen und live mithören").font(.app(16, bold: true))
            }
            Spacer()
            Moon().fill(look.accent == .alarm ? Color.butter : look.accent).frame(width: 40, height: 40).accessibilityHidden(true)
        }
        .foregroundStyle(look.ink)
        .padding(18)
        .background(alignment: .bottom) {
            Ridge(heights: state.mood == .sound && !isStale ? [0.2, 0.24, 0.2, 0.26, 0.22, 0.3, 0.25, 0.4, 0.95, 0.5, 0.3]
                : [0.2, 0.26, 0.22, 0.3, 0.24, 0.28, 0.34, 0.27, 0.3, 0.24, 0.28])
                .fill(look.hill)
                // Auf Orange ist der Berg so dunkel wie die Schrift und muss dahinter zurücktreten
                .opacity(look.accent == .alarm ? 0.2 : 0.55)
                .accessibilityHidden(true)
        }
        .accessibilityElement(children: .combine)
        .dynamicTypeSize(...DynamicTypeSize.accessibility1)
    }

    private var line: String {
        let time = state.since.formatted(date: .omitted, time: .shortened)
        if isStale, state.mood != .paused {
            // Nur was wirklich zuletzt gemeldet war. „Ruhig“ wäre nach einem Ausfall falsch.
            return state.title + (state.mood == .sound ? ", zuletzt: Geräusch" : state.mood == .calm ? ", zuletzt: ruhig" : "")
        }
        switch state.mood {
        case .sound: return "\(state.title), \(time) Uhr" + (state.db.map { ", \(Int($0.rounded())) dB" } ?? "")
        case .searching: return state.title
        case .listeningNoMic: return "\(state.title), Mikrofon ohne Ton"
        default: return "\(state.title), seit \(time) Uhr"
        }
    }
}
