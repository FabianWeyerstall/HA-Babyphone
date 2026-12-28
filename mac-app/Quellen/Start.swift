import SwiftUI

@main
enum Start {
    static func main() {
        // So startet macOS den stündlichen Lauf
        guard CommandLine.arguments.contains("--lauf") else { return ErneuererApp.main() }
        Task.detached {
            var offen: [(String, String)] = []
            Erneuerer.lauf(jetzt: false) { offen.append(($0, $1)) }
            for (titel, text) in offen { await Mitteilung.senden(titel, text) }
            if !offen.isEmpty { try? await Task.sleep(for: .seconds(2)) }
            exit(0)
        }
        dispatchMain()
    }
}

struct ErneuererApp: App {
    @State private var modell = Modell()

    var body: some Scene {
        Window("Babyphone-Erneuerer", id: "haupt") {
            Fenster(m: modell)
            #if TESTVERSION
                .task { await Test.lauf(modell) }
            #endif
        }
        .defaultSize(width: 600, height: 900)
    }
}

#if TESTVERSION
/// Nur in der Testversion: Schalten ohne Maus
@MainActor enum Test {
    static func lauf(_ m: Modell) async {
        let env = ProcessInfo.processInfo.environment
        if let p = env["TEST_PFAD"] { m.pfad = p }
        // an, aus, ja (übernehmen), nein (beim bisherigen bleiben), pfad=<Ordner>, warten
        for s in (env["TEST_SCHALTEN"] ?? "").split(separator: ",").map(String.init) {
            switch s {
            case "ja", "nein": m.frageStand = nil; await m.schalten(true, uebernehmen: s == "ja")
            case "warten": try? await Task.sleep(for: .seconds(40))
            case _ where s.hasPrefix("pfad="): m.pfad = String(s.dropFirst(5)); if m.e.an { await m.schalten(true) }
            default: await m.schalten(s == "an")
            }
            let h = (try? Data(contentsOf: Speicher.quelle.appendingPathComponent("Babyphone/Monitor.swift")))?.count ?? 0
            print((s as NSString).lastPathComponent, "| an:", m.e.an, "Lauf:", Hintergrund.laeuft, "Frage:", m.frageStand != nil, "Kopie:", h, "Ordner:", (m.e.pfad as NSString).lastPathComponent, "Fehler:", m.fehler ?? "-")
            fflush(stdout)
        }
        for _ in 0..<40 { try? await Task.sleep(for: .seconds(1)); if m.ios != .prueft { break } }
        try? await Task.sleep(for: .seconds(1))
        print("veraltet:", m.veraltet, "Dienst:", Hintergrund.laeuft)
        exit(0)
    }
}
#endif
