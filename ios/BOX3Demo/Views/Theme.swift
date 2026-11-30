import SwiftUI
import UIKit

/// The palette from `simulation/remote.html`, light and dark.
enum Palette {
    static let accent = dynamic(0x2563EB, 0x60A5FA)
    static let car = dynamic(0x0F766E, 0x2DD4BF)
    static let ok = dynamic(0x15803D, 0x4ADE80)
    static let warn = dynamic(0xB45309, 0xFBBF24)
    static let bad = dynamic(0xB91C1C, 0xF87171)
    static let muted = dynamic(0x5D6876, 0x98A3AF)
    static let wheelLeft = dynamic(0x2563EB, 0x60A5FA)
    static let wheelRight = dynamic(0xA21CAF, 0xE879F9)
    static let grid = dynamic(0xECEFF3, 0x1D232B)

    static func color(for state: String?) -> Color {
        switch state.flatMap(ControllerState.init(rawValue:)) {
        case .follow: ok
        case .hold: accent
        case .tooClose, .guardStop: warn
        case .lost: bad
        case .wait: muted
        case .remote: car
        case nil: .primary
        }
    }

    static func color(for camera: CameraState) -> Color {
        switch camera {
        case .ok: ok
        case .starting: muted
        case .notAnswering: bad
        case .pausedDuringCall: warn
        case .other: muted
        }
    }

    private static func dynamic(_ light: UInt32, _ dark: UInt32) -> Color {
        Color(UIColor { traits in
            let hex = traits.userInterfaceStyle == .dark ? dark : light
            return UIColor(red: CGFloat((hex >> 16) & 0xFF) / 255,
                           green: CGFloat((hex >> 8) & 0xFF) / 255,
                           blue: CGFloat(hex & 0xFF) / 255, alpha: 1)
        })
    }
}

/// "45 s", "2 min", "1 h 5 min".
enum Ago {
    static func text(_ seconds: Double) -> String {
        let s = max(0, Int(seconds.rounded()))
        if s < 60 { return "\(s) s" }
        if s < 3600 { return "\(s / 60) min" }
        let h = s / 3600, m = (s % 3600) / 60
        return m == 0 ? "\(h) h" : "\(h) h \(m) min"
    }

    static func spoken(_ seconds: Double) -> String {
        let s = max(0, Int(seconds.rounded()))
        let f = DateComponentsFormatter()
        f.unitsStyle = .full
        f.allowedUnits = s < 60 ? [.second] : s < 3600 ? [.minute] : [.hour, .minute]
        return f.string(from: TimeInterval(s)) ?? text(seconds)
    }
}

struct Card<Content: View>: View {
    @ViewBuilder var content: Content

    var body: some View {
        content
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding()
            .background(Color(.secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 16))
    }
}

/// A full-width error/notice line.
struct NoticeView: View {
    var text: String
    var systemImage = "exclamationmark.triangle.fill"
    var tint: Color = Palette.bad

    var body: some View {
        Label(text, systemImage: systemImage)
            .font(.callout)
            .foregroundStyle(tint)
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(12)
            .background(tint.opacity(0.12), in: RoundedRectangle(cornerRadius: 12))
    }
}
