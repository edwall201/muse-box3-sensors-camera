// swift-tools-version: 6.0
import PackageDescription

// Portable validation of the production remote code. The SwiftUI application
// and complete iOS test suite are built with Xcode/project.yml on a Mac.
let package = Package(
    name: "BOX3RemoteCore",
    platforms: [.iOS(.v17), .macOS(.v14)],
    targets: [
        .target(name: "BOX3Demo", path: "BOX3Demo", exclude: [
            "App", "Resources", "Views", "Models/NtfyMessage.swift", "Models/StatusPayload.swift",
            "Services/BOX3Client.swift", "Services/DemoImages.swift", "Services/GameControllerInput.swift",
            "Services/Keychain.swift", "Services/LocalNotifier.swift", "Services/MockBOX3Service.swift",
            "Services/MockNtfyService.swift", "Services/NtfyClient.swift", "Services/Services.swift",
            "Services/SettingsStore.swift", "ViewModels/AlertsViewModel.swift",
            "ViewModels/CameraViewModel.swift", "ViewModels/HomeViewModel.swift"
        ], sources: [
            "Models/AppConfig.swift", "Models/RemoteModels.swift",
            "Services/ServiceError.swift", "Services/BridgeClient.swift",
            "Services/MockBridgeService.swift", "ViewModels/RemoteViewModel.swift"
        ]),
        .testTarget(name: "BOX3RemoteCoreTests", dependencies: ["BOX3Demo"],
                    path: "BOX3DemoTests", exclude: ["DecodingTests.swift", "HomeLightTests.swift", "HTTPStatusTests.swift"],
                    sources: ["RemoteLoopTests.swift", "RemoteParityTests.swift", "HTTPTestSupport.swift"])
    ]
)
