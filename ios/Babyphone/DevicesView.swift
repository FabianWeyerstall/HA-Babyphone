import SwiftUI

extension Watch.Status {
    var color: Color {
        switch kind {
        case .connected, .mic: Color(rgb: 0x1E8E4E)
        case .sound: Color(rgb: 0xE5761A)
        case .lost, .paused: .danger
        case .searching: .butter
        case .off: Color(rgb: 0x8A8FAE)
        }
    }
}

/// Alle Babyphones mit ihrem Zustand. Antippen zeigt eines auf der Hauptseite, der Schalter überwacht es oder nicht.
struct DevicesView: View {
    @Environment(Monitor.self) private var monitor
    @Environment(\.dismiss) private var dismiss
    @Environment(\.dynamicTypeSize) private var typeSize
    let addDevice: () -> Void

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                HStack(alignment: .top) {
                    Headline(title: "Deine Babyphones", text: "Tippe auf eines, um es zu zeigen. Mit dem Schalter bestimmst du, ob es überwacht wird.", size: 32)
                    RoundButton(name: "Schließen", symbol: "xmark", ink: .ink) { dismiss() }
                }
                .padding(.bottom, 6)
                TimelineView(.periodic(from: .now, by: 1)) { context in
                    VStack(spacing: 10) {
                        ForEach(monitor.allWatches, id: \.name) { row($0, $0.status(at: context.date)) }
                    }
                }
                ForEach(monitor.stations.filter { $0.deviceName == nil }) { station in
                    Label {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(station.battery.title).font(.app(18, bold: true))
                            Text("Bei „\(station.babyTitle)“, \(station.battery.text)").font(.app(16))
                        }
                    } icon: {
                        Image(systemName: station.battery.symbol)
                    }
                    .fixedSize(horizontal: false, vertical: true)
                    .padding(.horizontal, 18)
                    .accessibilityElement(children: .combine)
                }
                Button(action: addDevice) { Label("Babyphone hinzufügen", systemImage: "plus") }
                    .buttonStyle(BigButtonStyle(fill: .hill, ink: .white))
                    .padding(.top, 6)
            }
            .padding(24)
        }
        .scrollBounceBehavior(.basedOnSize)
        .foregroundStyle(Color.ink)
        .presentationDetents(typeSize.isAccessibilitySize ? [.large] : [.medium, .large])
        .presentationBackground(Color.paper)
        .presentationCornerRadius(36)
        .onAppear { monitor.hasPicker = true }
        .onDisappear { monitor.hasPicker = false }
    }

    private func row(_ watch: Watch, _ status: Watch.Status) -> some View {
        let isShown = watch.name == monitor.device?.name
        let text = watch.isRunning ? status.text : monitor.station(watch.name).map { "\(status.text), \($0.battery.text)" } ?? status.text
        return HStack(spacing: 12) {
            Button {
                monitor.select(watch.name)
                dismiss()
            } label: {
                HStack(spacing: 14) {
                    if let image = watch.portrait {
                        Portrait(image: image, size: 48)
                            .overlay(alignment: .bottomTrailing) {
                                Circle().fill(status.color).stroke(.white, lineWidth: 2).frame(width: 16, height: 16)
                            }
                    } else {
                        Circle().fill(status.color).frame(width: 14, height: 14)
                    }
                    VStack(alignment: .leading, spacing: 2) {
                        HStack(spacing: 8) {
                            Text(watch.title).font(.app(20, bold: true))
                            if isShown { Image(systemName: "checkmark").font(.system(size: 15, weight: .bold)) }
                        }
                        Text(text).font(.app(16))
                    }
                    .multilineTextAlignment(.leading)
                    Spacer(minLength: 0)
                }
                .padding(.vertical, 12)
                .contentShape(.rect)
            }
            .buttonStyle(.plain)
            .accessibilityElement(children: .ignore)
            .accessibilityAddTraits(isShown ? [.isButton, .isSelected] : .isButton)
            .accessibilityLabel(watch.title)
            .accessibilityValue(text)
            .accessibilityHint("Zeigt dieses Babyphone.")
            Toggle("\(watch.title) überwachen", isOn: Binding(
                get: { watch.isRunning },
                set: { on in on ? monitor.start(watch.name) : monitor.stop(watch.name) }
            ))
            .labelsHidden()
            .tint(.hill)
        }
        .padding(.horizontal, 18)
        .frame(minHeight: 68)
        .background(.white, in: .rect(cornerRadius: 28))
        .environment(\.colorScheme, .light)
    }
}

/// Was bei einem anderen überwachten Babyphone los ist. Antippen zeigt es.
struct OthersNote: View {
    @Environment(Monitor.self) private var monitor
    let watch: Watch
    let status: Watch.Status

    var body: some View {
        Button { monitor.select(watch.name) } label: {
            HStack(spacing: 12) {
                Image(systemName: status.kind == .sound ? "waveform" : "exclamationmark.triangle.fill")
                Text("\(watch.title): \(status.text)")
                    .multilineTextAlignment(.leading)
                    .fixedSize(horizontal: false, vertical: true)
                Spacer(minLength: 4)
                Image(systemName: "chevron.right").font(.system(size: 14, weight: .bold))
            }
            .font(.app(18, bold: true))
            .foregroundStyle(status.kind == .sound ? Color.ink : .white)
            .padding(.horizontal, 18)
            .padding(.vertical, 10)
            .frame(minHeight: 52)
            .background(status.kind == .sound ? Color.alarm : .danger, in: .rect(cornerRadius: 26))
            // Auf Orange und Rot höbe es sich sonst nicht ab
            .overlay { RoundedRectangle(cornerRadius: 26).stroke(status.kind == .sound ? Color.ink : .white, lineWidth: 2) }
            .contentShape(.rect(cornerRadius: 26))
        }
        .buttonStyle(.plain)
        .accessibilityElement(children: .ignore)
        .accessibilityAddTraits(.isButton)
        .accessibilityLabel("\(watch.title): \(status.text)")
        .accessibilityHint("Zeigt dieses Babyphone.")
    }
}
