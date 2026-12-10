import Foundation
import Observation

/// Holds the saved settings and one view model per tab, rebuilt whenever the
/// settings (or the Demo data switch) change.
@MainActor
@Observable
final class AppModel {
    private(set) var config: AppConfig
    private(set) var services: Services
    private(set) var home: HomeViewModel
    private(set) var camera: CameraViewModel
    private(set) var alerts: AlertsViewModel
    private(set) var remote: RemoteViewModel
    /// Changes with every rebuild so running loops restart against the new services.
    private(set) var generation = 0

    private let store: SettingsStore

    init(store: SettingsStore = SettingsStore()) {
        self.store = store
        let config = store.load()
        let services = Services.make(for: config)
        self.config = config
        self.services = services
        home = HomeViewModel(service: services.box3)
        camera = CameraViewModel(service: services.box3)
        alerts = AlertsViewModel(service: services.ntfy)
        remote = RemoteViewModel(service: services.bridge, key: services.remoteKey, physical: services.isPhysicalRemote)
    }

    func apply(_ newConfig: AppConfig) async {
        await remote.shutdown()
        store.save(newConfig)
        guard newConfig != config else { return }
        config = newConfig
        camera.stopLive()
        services = Services.make(for: newConfig)
        home = HomeViewModel(service: services.box3)
        camera = CameraViewModel(service: services.box3)
        alerts = AlertsViewModel(service: services.ntfy)
        remote = RemoteViewModel(service: services.bridge, key: services.remoteKey, physical: services.isPhysicalRemote)
        generation += 1
    }
}
