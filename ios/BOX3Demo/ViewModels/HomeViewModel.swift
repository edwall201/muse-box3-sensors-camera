import Foundation
import Observation

@MainActor
@Observable
final class HomeViewModel {
    static let pollInterval: Duration = .seconds(3)

    private(set) var status: StatusPayload?
    /// When `status` arrived; ages in it are counted forward from here between polls.
    private(set) var fetchedAt: Date?
    private(set) var error: ServiceError?
    private(set) var isLoading = false
    /// A light switch request is in flight.
    private(set) var isSwitchingLight = false
    private(set) var lightError: ServiceError?
    /// Bumped on every successful switch; drives the haptic.
    private(set) var lightSwitches = 0
    /// When the app last switched the light. A poll that started before this
    /// keeps the app's value, so the switch does not flick back.
    private var lightSetAt: Date?

    private let service: any BOX3Service

    init(service: any BOX3Service) {
        self.service = service
    }

    /// Polls until the calling task is cancelled (tab hidden or app in background).
    func run() async {
        while !Task.isCancelled {
            await refresh()
            try? await Task.sleep(for: Self.pollInterval)
        }
    }

    /// One `/status` request. A poll that is still waiting is not doubled up, so the
    /// BOX-3 never sees more than one status request from the app at a time.
    func refresh() async {
        guard !isLoading else { return }
        isLoading = true
        defer { isLoading = false }
        let started = Date.now
        do {
            var s = try await service.status()
            if let lightSetAt, lightSetAt > started { s.light = status?.light }
            status = s
            fetchedAt = .now
            error = nil
        } catch {
            guard !Task.isCancelled else { return }
            self.error = error
        }
    }

    func setLight(on: Bool) async {
        guard !isSwitchingLight else { return }
        isSwitchingLight = true
        defer { isSwitchingLight = false }
        do {
            let now = try await service.setLight(on: on)
            status?.light = LightStatus(on: now)
            lightSetAt = .now
            lightError = nil
            lightSwitches += 1
        } catch {
            lightError = error
        }
    }

    /// Seconds since the BOX-3 reported `seconds`, counting on locally.
    func elapsed(_ seconds: Double?, now: Date) -> Double? {
        guard let seconds, let fetchedAt else { return nil }
        return seconds + max(0, now.timeIntervalSince(fetchedAt))
    }
}
