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
    var physicalRemote = false
    var motorPort = 50000

    static let defaultNtfyServer = "https://ntfy.sh"
    static let box3User = "box3"

    /// Enough to open the tabs: either demo data, or at least a BOX-3 address.
    var isUsable: Bool { demoMode || !box3Host.trimmed.isEmpty }

    static func motorPort(from text: String) -> Int? {
        guard let port = Int(text.trimmed), (1...65535).contains(port) else { return nil }
        return port
    }

    static func motorCommandURL(host: String, port: Int) -> URL? {
        guard (1...65535).contains(port), let base = lanBaseURL(host),
              var components = URLComponents(url: base, resolvingAgainstBaseURL: false) else { return nil }
        components.port = port
        return components.url?.appending(path: "motor").appending(path: "remote")
    }

    /// `http://<host>` for an address typed as `192.168.1.50`, `192.168.1.50:80`
    /// or `http://192.168.1.50/`.
    static func lanBaseURL(_ typed: String) -> URL? {
        var s = typed.trimmed
        guard !s.isEmpty else { return nil }
        if !s.lowercased().hasPrefix("http://") && !s.lowercased().hasPrefix("https://") {
            s = "http://" + s
        }
        while s.hasSuffix("/") { s.removeLast() }
        guard let url = URL(string: s), let components = URLComponents(url: url, resolvingAgainstBaseURL: false),
              let host = components.host, !host.isEmpty, components.user == nil, components.password == nil,
              components.query == nil, components.fragment == nil,
              components.port.map({ (1...65535).contains($0) }) ?? true,
              components.scheme == "https" || (components.scheme == "http" && isLocalHost(host)) else { return nil }
        return url
    }

    private static func isLocalHost(_ host: String) -> Bool {
        let host = host.lowercased().trimmingCharacters(in: CharacterSet(charactersIn: "[]"))
        if host == "localhost" || host == "::1" || host.hasSuffix(".local") { return true }
        if host.contains(":") { return host.hasPrefix("fc") || host.hasPrefix("fd") || host.hasPrefix("fe80:") }
        let octets = host.split(separator: ".", omittingEmptySubsequences: false)
        guard octets.count == 4 else { return false }
        let parts = octets.compactMap { Int($0) }
        guard parts.count == 4, parts.allSatisfy({ (0...255).contains($0) }) else { return false }
        return parts[0] == 10 || parts[0] == 127 || (parts[0] == 192 && parts[1] == 168)
            || (parts[0] == 172 && (16...31).contains(parts[1])) || (parts[0] == 169 && parts[1] == 254)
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
