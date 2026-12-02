import Foundation

/// Demo data for the Alerts tab: a morning's worth of arrivals, then a new one
/// shortly after the stream opens and every `interval` after that.
struct MockNtfyService: NtfyService {
    var firstArrival: Duration = .seconds(8)
    var interval: Duration = .seconds(40)
    var now: @Sendable () -> Date = { .now }

    static let scheme = "demo"
    static let text = "Someone arrived in front of the BOX-3."

    func history() async throws(ServiceError) -> [NtfyMessage] {
        do { try await Task.sleep(for: .milliseconds(250)) } catch { throw .transport("Cancelled") }
        let t = now()
        // Minutes ago; the oldest photo has already expired on the "server".
        return [412, 236, 95, 31, 6].enumerated().map { i, minutes in
            message(id: "demo-h\(i)", date: t.addingTimeInterval(-Double(minutes) * 60), photo: i != 2)
        }
    }

    func stream(since id: String?) -> AsyncThrowingStream<NtfyEvent, Error> {
        let firstArrival = firstArrival, interval = interval, now = now
        return AsyncThrowingStream { continuation in
            let task = Task {
                continuation.yield(NtfyEvent(id: "demo-open", time: Int(now().timeIntervalSince1970), event: .open))
                var delay = firstArrival
                var n = 0
                while !Task.isCancelled {
                    do { try await Task.sleep(for: delay) } catch { break }
                    n += 1
                    let t = now()
                    let m = message(id: "demo-s\(Int(t.timeIntervalSince1970))-\(n)", date: t, photo: true)
                    continuation.yield(NtfyEvent(id: m.id, time: Int(t.timeIntervalSince1970), event: .message,
                                                 title: m.title, message: m.message, attachment: m.attachment))
                    delay = interval
                }
                continuation.finish()
            }
            continuation.onTermination = { _ in task.cancel() }
        }
    }

    func attachment(_ url: URL) async throws(ServiceError) -> Data {
        do { try await Task.sleep(for: .milliseconds(300)) } catch { throw .transport("Cancelled") }
        guard url.scheme == Self.scheme, url.host() != "expired" else { throw .notFound }
        let seed = Int(url.lastPathComponent) ?? 0
        let stamp = Date(timeIntervalSince1970: TimeInterval(seed))
        return DemoImages.frame(personX: Double(seed % 7) / 6, date: stamp, seed: seed)
    }

    private func message(id: String, date: Date, photo: Bool) -> NtfyMessage {
        let stamp = Int(date.timeIntervalSince1970)
        let host = photo ? "photo" : "expired"
        return NtfyMessage(
            id: id,
            date: date,
            title: "BOX-3",
            message: Self.text,
            attachment: NtfyAttachment(name: "arrival-\(stamp).jpg", type: "image/jpeg",
                                       url: URL(string: "\(Self.scheme)://\(host)/\(stamp)"),
                                       expires: stamp + 3 * 3600)
        )
    }
}
