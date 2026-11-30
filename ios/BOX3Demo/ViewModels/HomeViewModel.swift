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
        do {
            let s = try await service.status()
            status = s
            fetchedAt = .now
            error = nil
        } catch {
            guard !Task.isCancelled else { return }
            self.error = error
        }
    }

    /// Seconds since the BOX-3 reported `seconds`, counting on locally.
    func elapsed(_ seconds: Double?, now: Date) -> Double? {
        guard let seconds, let fetchedAt else { return nil }
        return seconds + max(0, now.timeIntervalSince(fetchedAt))
    }
}
