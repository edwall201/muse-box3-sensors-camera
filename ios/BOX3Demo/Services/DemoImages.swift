import UIKit

/// Draws stand-in camera frames for Demo data: a room, a person when someone is
/// present, and the timestamp overlay a security camera would print.
enum DemoImages {
    static let size = CGSize(width: 640, height: 480)

    /// - Parameters:
    ///   - personX: 0…1 across the frame, or `nil` for an empty room.
    static func frame(personX: Double?, date: Date, seed: Int = 0) -> Data {
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        let renderer = UIGraphicsImageRenderer(size: size, format: format)
        let image = renderer.image { ctx in
            let cg = ctx.cgContext
            let w = size.width, h = size.height

            // Wall and floor.
            let wall = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(), colors: [
                UIColor(red: 0.80, green: 0.78, blue: 0.72, alpha: 1).cgColor,
                UIColor(red: 0.62, green: 0.60, blue: 0.55, alpha: 1).cgColor,
            ] as CFArray, locations: [0, 1])!
            cg.drawLinearGradient(wall, start: .zero, end: CGPoint(x: 0, y: h * 0.68), options: [])
            UIColor(red: 0.42, green: 0.33, blue: 0.25, alpha: 1).setFill()
            cg.fill(CGRect(x: 0, y: h * 0.68, width: w, height: h * 0.32))

            // A door and a picture frame so the room reads as a room.
            UIColor(red: 0.52, green: 0.40, blue: 0.30, alpha: 1).setFill()
            cg.fill(CGRect(x: w * 0.70, y: h * 0.20, width: w * 0.17, height: h * 0.48))
            UIColor(white: 0.95, alpha: 1).setFill()
            cg.fillEllipse(in: CGRect(x: w * 0.72, y: h * 0.45, width: 10, height: 10))
            UIColor(red: 0.35, green: 0.45, blue: 0.55, alpha: 1).setFill()
            cg.fill(CGRect(x: w * 0.14, y: h * 0.18, width: w * 0.20, height: h * 0.16))

            if let personX {
                let cx = w * (0.15 + 0.7 * personX)
                let body = UIColor(red: 0.16 + 0.1 * Double(seed % 3), green: 0.30, blue: 0.55, alpha: 1)
                body.setFill()
                cg.addPath(UIBezierPath(roundedRect: CGRect(x: cx - 62, y: h * 0.42, width: 124, height: h * 0.58),
                                        cornerRadius: 46).cgPath)
                cg.fillPath()
                UIColor(red: 0.87, green: 0.70, blue: 0.56, alpha: 1).setFill()
                cg.fillEllipse(in: CGRect(x: cx - 42, y: h * 0.20, width: 84, height: 96))
                UIColor(red: 0.20, green: 0.14, blue: 0.10, alpha: 1).setFill()
                cg.addPath(UIBezierPath(ovalIn: CGRect(x: cx - 44, y: h * 0.18, width: 88, height: 44)).cgPath)
                cg.fillPath()
            }

            // Sensor noise, deterministic per frame.
            var rng = SplitMix(seed: UInt64(seed) &+ UInt64(date.timeIntervalSince1970 * 10))
            for _ in 0..<500 {
                UIColor(white: rng.unit() > 0.5 ? 1 : 0, alpha: 0.05).setFill()
                cg.fill(CGRect(x: rng.unit() * w, y: rng.unit() * h, width: 2, height: 2))
            }

            // Overlay.
            let stamp = date.formatted(.dateTime.year().month(.twoDigits).day(.twoDigits)
                .hour(.twoDigits(amPM: .omitted)).minute(.twoDigits).second(.twoDigits))
            let attrs: [NSAttributedString.Key: Any] = [
                .font: UIFont.monospacedSystemFont(ofSize: 18, weight: .semibold),
                .foregroundColor: UIColor.white,
                .strokeColor: UIColor.black,
                .strokeWidth: -3,
            ]
            ("BOX-3  " + stamp as NSString).draw(at: CGPoint(x: 14, y: h - 34), withAttributes: attrs)
            ("DEMO" as NSString).draw(at: CGPoint(x: w - 70, y: 12), withAttributes: attrs)
        }
        return image.jpegData(compressionQuality: 0.8) ?? Data()
    }
}

/// Small deterministic RNG so demo frames are reproducible.
struct SplitMix {
    private var state: UInt64

    init(seed: UInt64) { state = seed }

    mutating func next() -> UInt64 {
        state &+= 0x9E37_79B9_7F4A_7C15
        var z = state
        z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
        z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
        return z ^ (z >> 31)
    }

    mutating func unit() -> Double { Double(next() >> 11) / Double(1 << 53) }
}
