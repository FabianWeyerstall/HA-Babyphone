import SwiftUI

@main
struct BabyphoneApp: App {
    @UIApplicationDelegateAdaptor private var delegate: AppDelegate
    @Environment(\.scenePhase) private var phase

    var body: some Scene {
        WindowGroup {
            RootView()
                .environment(delegate.monitor)
                .onChange(of: phase, initial: true) { _, new in
                    switch new {
                    case .active:
                        if !delegate.monitor.isDimmed { DimView.restoreBrightness() }
                        delegate.monitor.appBecameActive()
                    case .background: delegate.monitor.appWentToBackground()
                    default: break
                    }
                }
        }
    }
}

final class AppDelegate: NSObject, UIApplicationDelegate {
    @MainActor let monitor = Monitor()

    func application(_ application: UIApplication,
                     didFinishLaunchingWithOptions options: [UIApplication.LaunchOptionsKey: Any]? = nil) -> Bool {
        monitor.launched(restored: options?[.bluetoothCentrals] as? [String] ?? [])
        Notifier.shared.onOpen = { [monitor] name, listen in monitor.opened(name, listen: listen) }
        return true
    }
}

struct RootView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.scenePhase) private var phase
    @State private var showSetup = false

    var body: some View {
        Group {
            if monitor.device == nil {
                PlugPage(title: "Steck das Babyphone ein", action: "Es steckt") { showSetup = true }
            } else {
                MonitorView { showSetup = true }
                    // App öffnen genügt: Es laufen genau die wieder an, die überwacht werden sollen, beim Einrichten erst am Ende
                    .task(id: [showSetup, phase == .active]) {
                        guard !showSetup, phase == .active else { return }
                        monitor.startSaved()
                    }
            }
        }
        .fullScreenCover(isPresented: $showSetup) { SetupView(isFirst: monitor.device == nil) }
        .onChange(of: showSetup, initial: true) { _, open in
            monitor.hasSetup = open
        }
        // Tippen auf die Live-Aktivität
        .onOpenURL { url in
            // Eine noch laufende Live-Aktivität von vor 4.1.0 nennt kein Babyphone
            let name = url.lastPathComponent.trimmingCharacters(in: .init(charactersIn: "/"))
            monitor.opened(name.isEmpty ? nil : name, listen: true)
        }
        #if DEBUG
        .onAppear { if UserDefaults.standard.string(forKey: "simStep") != nil { showSetup = true } }
        #endif
    }
}
