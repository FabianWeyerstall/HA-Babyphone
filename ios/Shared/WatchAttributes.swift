import ActivityKit
import Foundation

/// Was die Live-Aktivität auf dem Sperrbildschirm zeigt
struct WatchAttributes: ActivityAttributes {
    enum Mood: String, Codable { case calm, sound, listening, searching, lost, mic, listeningNoMic, paused }

    struct ContentState: Codable, Hashable {
        var mood: Mood
        /// Seit wann es so ist
        var since: Date
        var db: Double?
        /// Name des Babyphones, bei mehreren ruhigen alle Namen
        var title: String
        /// Kennung des Babyphones, bei dem das Antippen mithört. nil: mehrere
        var name: String?
        /// So viele sind ruhig, wenn es mehr als eines ist
        var count: Int?
    }

    /// Immer gleich, eine Live-Aktivität gilt für alle Babyphones
    var name: String
}
