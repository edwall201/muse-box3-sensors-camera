import Foundation

/// Loads and saves `AppConfig`: addresses in UserDefaults, the BOX-3 password and
/// the ntfy server and topic in the Keychain.
struct SettingsStore: Sendable {
    var keychain = Keychain()
    var defaultsSuite: String?

    private enum Key {
        static let box3Host = "box3Host"
        static let bridgeHost = "bridgeHost"
        static let remoteKey = "remoteKey"
        static let demoMode = "demoMode"
        static let box3Password = "box3Password"
        static let ntfyServer = "ntfyServer"
        static let ntfyTopic = "ntfyTopic"
    }

    private var defaults: UserDefaults {
        defaultsSuite.flatMap(UserDefaults.init(suiteName:)) ?? .standard
    }

    func load() -> AppConfig {
        var c = AppConfig()
        c.box3Host = defaults.string(forKey: Key.box3Host) ?? ""
        c.bridgeHost = defaults.string(forKey: Key.bridgeHost) ?? ""
        c.remoteKey = defaults.string(forKey: Key.remoteKey) ?? ""
        c.demoMode = defaults.bool(forKey: Key.demoMode)
        c.box3Password = keychain.string(for: Key.box3Password) ?? ""
        c.ntfyServer = keychain.string(for: Key.ntfyServer) ?? AppConfig.defaultNtfyServer
        c.ntfyTopic = keychain.string(for: Key.ntfyTopic) ?? ""
        return c
    }

    func save(_ c: AppConfig) {
        defaults.set(c.box3Host.trimmed, forKey: Key.box3Host)
        defaults.set(c.bridgeHost.trimmed, forKey: Key.bridgeHost)
        defaults.set(c.remoteKey.trimmed, forKey: Key.remoteKey)
        defaults.set(c.demoMode, forKey: Key.demoMode)
        keychain.set(c.box3Password, for: Key.box3Password)
        keychain.set(c.ntfyServer.trimmed, for: Key.ntfyServer)
        keychain.set(c.ntfyTopic.trimmed, for: Key.ntfyTopic)
    }
}
