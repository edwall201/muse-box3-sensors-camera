import Foundation

/// The three backends the tabs talk to: live clients, or Demo data that never
/// touches the network.
struct Services: Sendable {
    var box3: any BOX3Service
    var ntfy: any NtfyService
    var bridge: any BridgeService
    var remoteKey: String
    var isDemo: Bool
    var isPhysicalRemote = false

    static func make(for config: AppConfig) -> Services {
        if config.demoMode { return .demo }
        return Services(
            box3: LiveBOX3Client(host: config.box3Host, password: config.box3Password),
            ntfy: LiveNtfyClient(server: config.ntfyServer, topic: config.ntfyTopic),
            bridge: config.physicalRemote
                ? LiveBridgeClient(box3Host: config.box3Host, password: config.box3Password, port: config.motorPort)
                : LiveBridgeClient(host: config.bridgeHost),
            remoteKey: config.physicalRemote ? "" : config.remoteKey.trimmed,
            isDemo: false, isPhysicalRemote: config.physicalRemote
        )
    }

    static var demo: Services {
        Services(box3: MockBOX3Service(), ntfy: MockNtfyService(), bridge: MockBridgeService(),
                 remoteKey: "demo", isDemo: true)
    }
}
