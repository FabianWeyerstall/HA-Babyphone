import ImageIO
import PhotosUI
import SwiftUI

/// Bild des Babyphones: Hintergrund auf dem runden Display und Profilbild in Home Assistant.
/// Es liegt im Babyphone (GET und POST /picture). Watch behält eine Kopie für die Hauptseite und die Liste.
struct PictureView: View {
    @Environment(Monitor.self) private var monitor
    @State private var current: UIImage?
    @State private var loaded = false
    @State private var problem: String?
    @State private var note: String?
    @State private var busy = false
    @State private var photo: PhotosPickerItem?
    @State private var cropping: Photo?
    @State private var confirmRemove = false

    struct Photo: Identifiable {
        let id = UUID()
        let image: UIImage
    }

    var body: some View {
        Form {
            if monitor.needsWifi {
                WifiNeeded()
            } else {
                content
            }
        }
        .font(.app(18))
        .disabled(busy)
        .navigationTitle("Bild")
        .task(id: monitor.needsWifi) { if !monitor.needsWifi, !loaded { await load() } }
        .onChange(of: photo) { _, item in
            guard let item else { return }
            photo = nil
            Task { await open(item) }
        }
        .sheet(item: $cropping) { photo in
            CropView(image: photo.image) { jpeg in save(jpeg) }
        }
    }

    @ViewBuilder private var content: some View {
        if busy { ProgressView() }
        if let note { Text(note) }
        if let problem { Text(problem).foregroundStyle(.red) }
        if !loaded, problem != nil { Button("Noch einmal versuchen") { Task { await load() } } }
        if loaded {
            Section {
                if let current {
                    Image(uiImage: current)
                        .resizable()
                        .frame(width: 180, height: 180)
                        .clipShape(.circle)
                        .frame(maxWidth: .infinity)
                        .accessibilityLabel("Bild dieses Babyphones")
                }
                PhotosPicker(current == nil ? "Bild auswählen" : "Anderes Bild auswählen", selection: $photo, matching: .images)
                if current != nil {
                    Button("Bild löschen", role: .destructive) { confirmRemove = true }
                        .confirmationDialog("Bild vom Babyphone löschen?", isPresented: $confirmRemove, titleVisibility: .visible) {
                            Button("Löschen", role: .destructive, action: remove)
                        }
                }
            } footer: {
                Text("Das Bild gehört zu diesem Babyphone, zum Beispiel ein Foto deines Kindes. Es erscheint hier in der App neben dem Namen, als Hintergrund auf dem runden Display und als Profilbild in Home Assistant. Gespeichert wird es nur im Babyphone, auf den gekoppelten iPhones und in deinem Home Assistant.")
                    .font(.app(15))
            }
            ForEach(Sample.groups, id: \.title) { group in
                Section("Beispielbilder: \(group.title)") {
                    SampleGrid(samples: group.samples) { sample in
                        note = nil
                        problem = nil
                        cropping = UIImage(named: sample.asset).map(Photo.init)
                    }
                }
            }
        } else if problem == nil, !busy {
            ProgressView()
        }
    }

    private func load() async {
        problem = nil
        do {
            current = UIImage(data: try await monitor.picture())
            loaded = true
        } catch is CancellationError {
        } catch {
            problem = text(for: error)
        }
    }

    private func open(_ item: PhotosPickerItem) async {
        busy = true
        defer { busy = false }
        note = nil
        problem = nil
        guard let data = try? await item.loadTransferable(type: Data.self) else {
            problem = "Das Foto ließ sich nicht laden. Liegt es nur in iCloud, öffne es zuerst in der App Fotos."
            return
        }
        guard let image = smaller(data) else {
            problem = "Dieses Bild lässt sich nicht öffnen. Nimm bitte ein anderes."
            return
        }
        cropping = Photo(image: image)
    }

    private func save(_ jpeg: Data) {
        run("Gespeichert. Das runde Display zeigt es, sobald es über WLAN mit dem Babyphone verbunden ist.") {
            try await monitor.setPicture(jpeg)
            current = UIImage(data: jpeg)
        }
    }

    private func remove() {
        run("Gelöscht.") {
            try await monitor.removePicture()
            current = nil
        }
    }

    private func run(_ done: String, _ work: @escaping () async throws -> Void) {
        Task {
            busy = true
            defer { busy = false }
            note = nil
            problem = nil
            do {
                try await work()
                note = done
            } catch {
                problem = "Vielleicht hat es nicht geklappt. \(text(for: error))"
            }
        }
    }

    private func text(for error: Error) -> String {
        if case LinkError.http(404) = error { return "Dieses Babyphone kann noch keine Bilder speichern. Es braucht zuerst ein Firmware-Update." }
        return userText(error)
    }
}

/// Aufrecht und höchstens 2400 Punkte lang, ohne das ganze Foto in den Speicher zu holen
private func smaller(_ data: Data) -> UIImage? {
    guard let source = CGImageSourceCreateWithData(data as CFData, nil) else { return nil }
    let options: [CFString: Any] = [
        kCGImageSourceCreateThumbnailFromImageAlways: true,
        kCGImageSourceCreateThumbnailWithTransform: true,
        kCGImageSourceThumbnailMaxPixelSize: 2400,
    ]
    return CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary).map { UIImage(cgImage: $0) }
}

/// Der Ausschnitt. Alles in Bruchteilen des Kreises, damit Anzeige und fertiges Bild gleich rechnen.
struct Crop: Equatable {
    static let side: CGFloat = 466  // so groß ist das runde Display
    static let maxBytes = 96 * 1024  // mehr nimmt das Babyphone nicht an
    static let maxZoom: CGFloat = 6

    var zoom: CGFloat = 1
    var offset = CGSize.zero

    /// Größe des ganzen Bildes, die kürzere Seite füllt bei Zoom 1 genau den Kreis
    func size(of image: CGSize) -> CGSize {
        let short = max(1, min(image.width, image.height))
        return CGSize(width: image.width / short * zoom, height: image.height / short * zoom)
    }

    /// Ohne leeren Rand
    func fitted(_ image: CGSize) -> Crop {
        var crop = self
        crop.zoom = min(max(zoom, 1), Self.maxZoom)
        let size = crop.size(of: image)
        let x = (size.width - 1) / 2, y = (size.height - 1) / 2
        crop.offset = CGSize(width: min(max(offset.width, -x), x), height: min(max(offset.height, -y), y))
        return crop
    }

    /// Fertiges Bild fürs Babyphone. Notfalls mit geringerer Qualität, damit es hineinpasst.
    func jpeg(from image: UIImage) -> Data? {
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        format.preferredRange = .standard
        let side = Self.side, size = size(of: image.size)
        let small = UIGraphicsImageRenderer(size: CGSize(width: side, height: side), format: format).image { context in
            UIColor.black.setFill()
            context.fill(CGRect(x: 0, y: 0, width: side, height: side))
            image.draw(in: CGRect(x: ((1 - size.width) / 2 + offset.width) * side, y: ((1 - size.height) / 2 + offset.height) * side,
                                  width: size.width * side, height: size.height * side))
        }
        for quality in stride(from: 0.85, to: 0.1, by: -0.1) {
            if let data = small.jpegData(compressionQuality: quality), data.count <= Self.maxBytes { return data }
        }
        return nil
    }
}

private struct CropView: View {
    @Environment(\.dismiss) private var dismiss
    let image: UIImage
    let done: (Data) -> Void

    @State private var crop = Crop()
    /// Stand vor der laufenden Geste
    @State private var before: Crop?
    @State private var problem: String?

    var body: some View {
        NavigationStack {
            VStack(spacing: 20) {
                GeometryReader { space in
                    let side = min(space.size.width, space.size.height)
                    circle(side)
                        .position(x: space.size.width / 2, y: space.size.height / 2)
                }
                Slider(value: Binding(get: { log(crop.zoom) }, set: { crop.zoom = exp($0); fit() }), in: 0 ... log(Crop.maxZoom)) { Text("Größe") }
                    minimumValueLabel: { Image(systemName: "minus.magnifyingglass").accessibilityHidden(true) }
                    maximumValueLabel: { Image(systemName: "plus.magnifyingglass").accessibilityHidden(true) }
                    .accessibilityValue("\(Int(crop.zoom * 100)) Prozent")
                Text("Verschieb das Bild mit dem Finger. So ähnlich sieht es auf dem runden Display aus, hinter der Schrift wird es dort zusätzlich unscharf.")
                    .font(.app(15))
                    .frame(maxWidth: .infinity, alignment: .leading)
                if let problem { Text(problem).font(.app(16)).foregroundStyle(.red) }
            }
            .padding(20)
            .navigationTitle("Ausschnitt")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Abbrechen") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) { Button("Speichern", action: save) }
            }
        }
        // Sonst zöge ein Wisch nach unten das Blatt zu statt das Bild zu verschieben
        .interactiveDismissDisabled()
    }

    private func circle(_ side: CGFloat) -> some View {
        let size = crop.size(of: image.size)
        return Image(uiImage: image)
            .resizable()
            .frame(width: size.width * side, height: size.height * side)
            .offset(x: crop.offset.width * side, y: crop.offset.height * side)
            .frame(width: side, height: side)
            .overlay { preview(side) }
            .clipShape(.circle)
            .contentShape(.circle)
            .gesture(
                DragGesture(minimumDistance: 1).simultaneously(with: MagnifyGesture())
                    .onChanged { value in
                        let start = before ?? crop
                        before = start
                        var next = start
                        next.zoom = min(max(start.zoom * (value.second?.magnification ?? 1), 1), Crop.maxZoom)
                        // Die Mitte bleibt beim Vergrößern in der Mitte
                        let grown = next.zoom / start.zoom
                        let move = value.first?.translation ?? .zero
                        next.offset = CGSize(width: start.offset.width * grown + move.width / side, height: start.offset.height * grown + move.height / side)
                        crop = next.fitted(image.size)
                    }
                    .onEnded { _ in before = nil }
            )
            .accessibilityElement()
            .accessibilityLabel("Ausschnitt des Bildes")
            .accessibilityAction(named: "Nach links schieben") { move(-0.1, 0) }
            .accessibilityAction(named: "Nach rechts schieben") { move(0.1, 0) }
            .accessibilityAction(named: "Nach oben schieben") { move(0, -0.1) }
            .accessibilityAction(named: "Nach unten schieben") { move(0, 0.1) }
    }

    /// Dunkel wie auf dem Display, oben bleibt ein helleres Fenster
    private func preview(_ side: CGFloat) -> some View {
        ZStack {
            LinearGradient(stops: [
                .init(color: .black.opacity(0.62), location: 0.13), .init(color: .black.opacity(0.25), location: 0.22),
                .init(color: .black.opacity(0.25), location: 0.36), .init(color: .black.opacity(0.66), location: 0.46),
            ], startPoint: .top, endPoint: .bottom)
            VStack(spacing: 0) {
                Text("Alles ruhig").font(.system(size: side * 0.11, weight: .bold))
                Text("34 dB").font(.system(size: side * 0.056, weight: .bold))
            }
            .foregroundStyle(.white)
            .offset(y: side * 0.05)
        }
        .allowsHitTesting(false)
    }

    private func fit() { crop = crop.fitted(image.size) }

    private func move(_ x: CGFloat, _ y: CGFloat) {
        crop.offset.width += x
        crop.offset.height += y
        fit()
    }

    private func save() {
        guard let data = crop.jpeg(from: image) else {
            problem = "Aus diesem Bild lässt sich kein passendes machen. Nimm bitte ein anderes."
            return
        }
        done(data)
        dismiss()
    }
}

/// Warum eine Einstellung gerade nicht geht, die nur über WLAN ankommt. Eine ausgegraute Zeile sagt das nicht.
struct WifiNeeded: View {
    @Environment(Monitor.self) private var monitor

    var body: some View {
        Section {
            Label(text, systemImage: "wifi.exclamationmark").fixedSize(horizontal: false, vertical: true)
            if monitor.link == .off { Button("Überwachung einschalten") { monitor.start() } }
        }
    }

    private var text: String {
        if monitor.link == .off { return "Diese Einstellung steht im Babyphone selbst. Um sie zu ändern, muss die Überwachung dieses Babyphones an sein." }
        if monitor.link != .connected { return "Das Babyphone ist gerade nicht verbunden. Sobald es wieder da ist, geht es hier weiter." }
        return "Das iPhone ist gerade nur über Bluetooth mit dem Babyphone verbunden. Dafür brauchen aber beide WLAN. Sobald es da ist, geht es hier weiter."
    }
}

/// Das Bild rund und klein, neben dem Namen
struct Portrait: View {
    let image: UIImage
    var size: CGFloat = 40

    var body: some View {
        Image(uiImage: image)
            .resizable()
            .scaledToFill()
            .frame(width: size, height: size)
            .clipShape(.circle)
            .accessibilityHidden(true)
    }
}
