import Foundation

/// Everything the user types into Settings, as a plain value.
struct AppConfig: Sendable, Equatable {
    var box3Host = ""
    var box3Password = ""
    var ntfyServer = AppConfig.defaultNtfyServer
    var ntfyTopic = ""
    var bridgeHost = ""
    var remoteKey = ""
    var demoMode = false

    static let defaultNtfyServer = "https://ntfy.sh"
    static let box3User = "box3"

    /// Enough to open the tabs: either demo data, or at least a BOX-3 address.
    var isUsable: Bool { demoMode || !box3Host.trimmed.isEmpty }

    /// `http://<host>` for an address typed as `192.168.1.50`, `192.168.1.50:80`
    /// or `http://192.168.1.50/`.
    static func lanBaseURL(_ typed: String) -> URL? {
        var s = typed.trimmed
        guard !s.isEmpty else { return nil }
        if !s.lowercased().hasPrefix("http://") && !s.lowercased().hasPrefix("https://") {
            s = "http://" + s
        }
        while s.hasSuffix("/") { s.removeLast() }
        guard let url = URL(string: s), url.host() != nil else { return nil }
        return url
    }

    /// The ntfy server as typed, defaulting to https when no scheme is given.
    static func ntfyBaseURL(_ typed: String) -> URL? {
        var s = typed.trimmed
        if s.isEmpty { s = defaultNtfyServer }
        if !s.contains("://") { s = "https://" + s }
        while s.hasSuffix("/") { s.removeLast() }
        guard let url = URL(string: s), url.host() != nil else { return nil }
        return url
    }
}

extension String {
    var trimmed: String { trimmingCharacters(in: .whitespacesAndNewlines) }
}
