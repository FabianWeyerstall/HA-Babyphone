import ActivityKit
import Foundation

/// Live-Aktivität auf dem Sperrbildschirm und in der Dynamic Island. Sie zeigt nur an und hält die App nicht am Laufen.
/// Kommen keine Lebenszeichen mehr, kennzeichnet iOS sie nach `patience` von selbst als veraltet.
@MainActor
final class LiveActivityController {
    private static let patience: TimeInterval = 90
    private static let name = "alle"
    private var activity: Activity<WatchAttributes>?
    private var last: WatchAttributes.ContentState?
    private var lastUpdate = Date.distantPast
    private var dismissed = false
    /// Schon beendet. iOS führt sie noch kurz als aktiv.
    private var ended: Set<String> = []

    func update(_ new: WatchAttributes.ContentState) {
        // Zeiten, die nur "jetzt" bedeuten, sollen keine neue Fassung auslösen
        let keep = last.map { old in
            var same = new
            same.since = old.since
            return same == old && abs(old.since.timeIntervalSince(new.since)) < 120
        } ?? false
        let state = keep ? last! : new
        guard !keep || Date().timeIntervalSince(lastUpdate) > 12 else { return }
        last = state
        lastUpdate = Date()
        // Angehalten bekommt sie keine neue Fassung mehr, soll aber nicht noch zusätzlich als veraltet gelten
        let content = ActivityContent(state: state, staleDate: new.mood == .paused ? nil : Date().addingTimeInterval(Self.patience))

        if activity?.activityState == .dismissed {
            dismissed = true  // weggewischt: nicht gleich wieder zeigen
            activity = nil
        }
        guard !dismissed else { return }
        if activity == nil || activity?.activityState == .ended {
            activity = Activity<WatchAttributes>.activities.first { $0.attributes.name == Self.name && !ended.contains($0.id) && $0.activityState != .ended && $0.activityState != .dismissed }
        }
        if let activity, activity.attributes.name == Self.name {
            Task { await activity.update(content) }
            return
        }
        end()
        last = state
        lastUpdate = Date()
        guard ActivityAuthorizationInfo().areActivitiesEnabled else { return }
        // Klappt nur bei offener App. Im Hintergrund bleibt es ohne Folgen beim Versuch.
        activity = try? Activity.request(attributes: WatchAttributes(name: Self.name), content: content)
    }

    /// Beim nächsten Öffnen der App darf sie wieder erscheinen
    func allowAgain() { dismissed = false }

    func end() {
        activity = nil
        last = nil
        for old in Activity<WatchAttributes>.activities {
            ended.insert(old.id)
            Task { await old.end(nil, dismissalPolicy: .immediate) }
        }
    }
}
