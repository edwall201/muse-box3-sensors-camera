import Foundation
import Observation
import UIKit

@MainActor
@Observable
final class AlertsViewModel {
    enum Connection: Equatable {
        case idle
        case connecting
        case connected
        case retrying(in: Int, reason: String)
    }

    enum Thumbnail: Equatable {
        case loading
        case loaded(UIImage)
        case expired
        case failed(String)
    }

    /// Newest first.
    private(set) var messages: [NtfyMessage] = []
    private(set) var connection: Connection = .idle
    private(set) var historyError: ServiceError?
    private(set) var thumbnails: [String: Thumbnail] = [:]
    /// Arrivals received over the stream while the Alerts tab was not showing.
    private(set) var unread = 0
    /// Bumped on every live arrival; drives the haptic.
    private(set) var arrivals = 0
    var isTabVisible = false {
        didSet { if isTabVisible { unread = 0 } }
    }

    private let service: any NtfyService
    private let notifier: any ArrivalNotifier
    private let maxBackoff: Double

    init(service: any NtfyService, notifier: any ArrivalNotifier = LocalNotifier(), maxBackoff: Double = 30) {
        self.service = service
        self.notifier = notifier
        self.maxBackoff = maxBackoff
    }

    /// Loads the last 12 h, then follows the stream until cancelled (app in background).
    func run() async {
        await loadHistory()
        var backoff = 1.0
        while !Task.isCancelled {
            connection = .connecting
            var opened = false
            var reason = "connection closed"
            do {
                for try await event in service.stream(since: messages.first?.id) {
                    switch event.event {
                    case .open:
                        opened = true
                        backoff = 1
                        connection = .connected
                    case .message:
                        if let m = event.asMessage { await receive(m) }
                    default:
                        break
                    }
                }
            } catch {
                reason = ServiceError.from(error).message
            }
            guard !Task.isCancelled else { break }
            if !opened { backoff = min(backoff * 2, maxBackoff) }
            // Count down so the screen says when the next try is.
            var left = Int(backoff.rounded())
            while left > 0 && !Task.isCancelled {
                connection = .retrying(in: left, reason: reason)
                try? await Task.sleep(for: .seconds(1))
                left -= 1
            }
        }
        connection = .idle
    }

    /// Asked the first time the Alerts tab opens rather than over the Home screen at launch.
    func requestNotificationPermission() async {
        await notifier.requestPermissionOnce()
    }

    func loadHistory() async {
        do {
            let history = try await service.history()
            merge(history)
            historyError = nil
        } catch {
            historyError = error
        }
    }

    private func merge(_ incoming: [NtfyMessage]) {
        var byID = Dictionary(messages.map { ($0.id, $0) }, uniquingKeysWith: { a, _ in a })
        for m in incoming { byID[m.id] = m }
        messages = byID.values.sorted { $0.date > $1.date }
    }

    private func receive(_ m: NtfyMessage) async {
        guard !messages.contains(where: { $0.id == m.id }) else { return }
        merge([m])
        arrivals += 1
        if !isTabVisible { unread += 1 }
        await notifier.post(m)
    }

    func loadThumbnail(for m: NtfyMessage) async {
        guard let url = m.attachment?.url, m.attachment?.isImage ?? false else { return }
        switch thumbnails[m.id] {
        case .loaded?, .expired?, .loading?: return
        default: break
        }
        thumbnails[m.id] = .loading
        do {
            let data = try await service.attachment(url)
            thumbnails[m.id] = UIImage(data: data).map(Thumbnail.loaded) ?? .failed("Not an image")
        } catch ServiceError.notFound {
            thumbnails[m.id] = .expired
        } catch {
            thumbnails[m.id] = .failed(error.short)
        }
    }
}
