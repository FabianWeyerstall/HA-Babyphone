import SwiftUI

/// Beispielbilder für alle, die kein eigenes Foto nehmen wollen. Dieselben wie in Home Assistant (www/bilder).
struct Sample: Identifiable {
    let id: String
    let name: String

    var asset: String { "beispiel-\(id)" }

    static let groups: [(title: String, samples: [Sample])] = [
        ("Kinderzimmer", [Sample(id: "kinderzimmer", name: "Fenster mit Mond"), Sample(id: "mobile", name: "Mobile"), Sample(id: "teddy", name: "Teddy im Bett")]),
        ("Tiere", [Sample(id: "fuchs", name: "Fuchs"), Sample(id: "eule", name: "Eule"), Sample(id: "hase", name: "Hase"), Sample(id: "elefant", name: "Elefant")]),
        ("Wald", [Sample(id: "waldnacht", name: "Wald bei Nacht"), Sample(id: "waldtag", name: "Wald am Morgen"), Sample(id: "reh", name: "Reh im Wald")]),
    ]
}

/// Die Bilder eines Themas. Sie brechen um, damit keines außer Sicht liegt.
struct SampleGrid: View {
    let samples: [Sample]
    let choose: (Sample) -> Void

    var body: some View {
        LazyVGrid(columns: [GridItem(.adaptive(minimum: 88), spacing: 8, alignment: .top)], spacing: 14) {
            ForEach(samples) { sample in
                Button { choose(sample) } label: {
                    VStack(spacing: 6) {
                        Image(sample.asset)
                            .resizable()
                            .frame(width: 84, height: 84)
                            .clipShape(.circle)
                            .accessibilityHidden(true)
                        Text(sample.name)
                            .font(.app(14))
                            .multilineTextAlignment(.center)
                    }
                }
                .buttonStyle(.plain)
            }
        }
        .padding(.vertical, 4)
    }
}
