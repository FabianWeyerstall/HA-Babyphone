import SwiftUI

/// Farben und Schrift, für App und Live-Aktivität
extension Color {
    init(rgb: UInt32) {
        self.init(.sRGB, red: Double(rgb >> 16 & 0xFF) / 255, green: Double(rgb >> 8 & 0xFF) / 255, blue: Double(rgb & 0xFF) / 255)
    }

    static let night = Color(rgb: 0x161B45)
    static let hill = Color(rgb: 0x3A45A0)
    static let farHill = Color(rgb: 0x2A3377)
    static let butter = Color(rgb: 0xFFE094)
    static let ink = Color(rgb: 0x14183A)
    static let paper = Color(rgb: 0xF4F5FF)
    static let alarm = Color(rgb: 0xFF9A3C)
    static let alarmHill = Color(rgb: 0xE5761A)
    static let danger = Color(rgb: 0xBE222C)
    static let muted = Color(rgb: 0xC9CEF2)
    static let dark = Color(rgb: 0x0B0E26)
}

extension Font {
    /// Gabarito, wächst mit der eingestellten Textgröße mit
    static func app(_ size: CGFloat, bold: Bool = false, relativeTo style: TextStyle = .body) -> Font {
        .custom(bold ? "Gabarito-Bold" : "Gabarito-Medium", size: size, relativeTo: style)
    }
}

/// Mondsichel
struct Moon: Shape {
    func path(in rect: CGRect) -> Path {
        let r = min(rect.width, rect.height) / 2, c = CGPoint(x: rect.midX, y: rect.midY)
        // Zwei Kreise: der volle Mond und der Schatten, der oben rechts hineinragt
        let full = Path(ellipseIn: CGRect(x: c.x - r, y: c.y - r, width: 2 * r, height: 2 * r))
        let s = r * 0.78, o = CGPoint(x: c.x + r * 0.56, y: c.y - r * 0.56)
        return full.subtracting(Path(ellipseIn: CGRect(x: o.x - s, y: o.y - s, width: 2 * s, height: 2 * s)))
    }
}

/// Bergrücken aus Höhenwerten von links nach rechts (0 = unten, 1 = oben)
struct Ridge: Shape {
    var heights: [Double]

    func path(in rect: CGRect) -> Path {
        var path = Path()
        path.move(to: CGPoint(x: rect.minX, y: rect.maxY))
        let step = rect.width / CGFloat(max(1, heights.count - 1))
        let points = heights.enumerated().map { CGPoint(x: rect.minX + CGFloat($0) * step, y: rect.maxY - rect.height * CGFloat($1)) }
        if let first = points.first { path.addLine(to: first) }
        for (a, b) in zip(points, points.dropFirst()) {
            path.addQuadCurve(to: CGPoint(x: (a.x + b.x) / 2, y: (a.y + b.y) / 2), control: a)
        }
        if let last = points.last { path.addLine(to: last) }
        path.addLine(to: CGPoint(x: rect.maxX, y: rect.maxY))
        path.closeSubpath()
        return path
    }
}
