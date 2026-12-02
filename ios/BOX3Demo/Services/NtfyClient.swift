import Foundation

/// An ntfy topic, read in the foreground (phone push stays with the ntfy app).
protocol NtfyService: Sendable {
    /// `GET <server>/<topic>/json?poll=1&since=12h`, oldest first as ntfy returns them.
    func history() async throws(ServiceError) -> [NtfyMessage]
    /// `GET <server>/<topic>/json[?since=<id>]`, kept open. Ends when the server
    /// closes the connection; throws on errors. The caller reconnects.
    func stream(since id: String?) -> AsyncThrowingStream<NtfyEvent, Error>
    /// An attachment's bytes. Throws `.notFound` once the server has expired it.
    func attachment(_ url: URL) async throws(ServiceError) -> Data
}

struct LiveNtfyClient: NtfyService {
    let topicURL: URL?
    let session: URLSession
    let attachmentSession: URLSession

    static let historyWindow = "12h"

    /// ntfy.sh sends a keepalive every 45 s; anything quieter than this is a dead connection.
    static let streamSession: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.timeoutIntervalForRequest = 100
        config.timeoutIntervalForResource = 24 * 3600
        config.requestCachePolicy = .reloadIgnoringLocalCacheData
        config.urlCache = nil
        return URLSession(configuration: config)
    }()

    static let sharedAttachmentSession: URLSession = {
        let config = URLSessionConfiguration.default
        config.timeoutIntervalForRequest = 20
        config.urlCache = URLCache(memoryCapacity: 16 << 20, diskCapacity: 64 << 20)
        return URLSession(configuration: config)
    }()

    init(server: String, topic: String, session: URLSession = LiveNtfyClient.streamSession,
         attachmentSession: URLSession = LiveNtfyClient.sharedAttachmentSession) {
        let t = topic.trimmed.trimmingCharacters(in: CharacterSet(charactersIn: "/"))
        if !t.isEmpty, let base = AppConfig.ntfyBaseURL(server) {
            topicURL = base.appending(path: t).appending(path: "json")
        } else {
            topicURL = nil
        }
        self.session = session
        self.attachmentSession = attachmentSession
    }

    func historyURL(since: String = LiveNtfyClient.historyWindow) throws(ServiceError) -> URL {
        guard let topicURL else { throw .notConfigured("The ntfy topic") }
        return topicURL.appending(queryItems: [
            URLQueryItem(name: "poll", value: "1"),
            URLQueryItem(name: "since", value: since),
        ])
    }

    func streamURL(since id: String?) throws(ServiceError) -> URL {
        guard let topicURL else { throw .notConfigured("The ntfy topic") }
        guard let id else { return topicURL }
        return topicURL.appending(queryItems: [URLQueryItem(name: "since", value: id)])
    }

    func history() async throws(ServiceError) -> [NtfyMessage] {
        let request = URLRequest(url: try historyURL(), timeoutInterval: 15)
        let data: Data, response: URLResponse
        do {
            (data, response) = try await session.data(for: request)
        } catch {
            throw ServiceError.from(error)
        }
        try HTTP.check(response, body: data)
        return Self.parse(lines: data)
    }

    static func parse(lines data: Data) -> [NtfyMessage] {
        String(decoding: data, as: UTF8.self)
            .split(whereSeparator: \.isNewline)
            .compactMap { NtfyEvent.decode(line: String($0))?.asMessage }
    }

    func stream(since id: String?) -> AsyncThrowingStream<NtfyEvent, Error> {
        let session = session
        let url: URL
        do {
            url = try streamURL(since: id)
        } catch {
            return AsyncThrowingStream { $0.finish(throwing: error) }
        }
        return AsyncThrowingStream { continuation in
            let task = Task {
                do {
                    let (bytes, response) = try await session.bytes(for: URLRequest(url: url))
                    if let http = response as? HTTPURLResponse, !(200..<300).contains(http.statusCode) {
                        var body = Data()
                        for try await b in bytes.prefix(300) { body.append(b) }
                        try HTTP.check(response, body: body)
                    }
                    for try await line in bytes.lines {
                        if let event = NtfyEvent.decode(line: line) { continuation.yield(event) }
                    }
                    continuation.finish()
                } catch {
                    continuation.finish(throwing: ServiceError.from(error))
                }
            }
            continuation.onTermination = { _ in task.cancel() }
        }
    }

    func attachment(_ url: URL) async throws(ServiceError) -> Data {
        let data: Data, response: URLResponse
        do {
            (data, response) = try await attachmentSession.data(from: url)
        } catch {
            throw ServiceError.from(error)
        }
        try HTTP.check(response, body: Data())
        return data
    }

    /// Every ntfy topic exists, so a mistyped one still answers 200. Counting the
    /// last 12 hours of messages is what shows whether it is the BOX-3's topic.
    func testConnection() async -> ConnectionTestResult {
        do {
            let request = URLRequest(url: try historyURL(), timeoutInterval: 15)
            let (data, response) = try await session.data(for: request)
            let code = (response as? HTTPURLResponse)?.statusCode ?? 0
            var text = HTTP.describe(status: code)
            guard code == 200 else { return ConnectionTestResult(ok: false, text: text) }
            let count = Self.parse(lines: data).count
            switch count {
            case 0: text += ", no messages in the last 12 h. If the ntfy app has some, this topic does not match it."
            case 1: text += ", 1 message in the last 12 h"
            default: text += ", \(count) messages in the last 12 h"
            }
            return ConnectionTestResult(ok: count > 0, text: text)
        } catch {
            return ConnectionTestResult(ok: false, text: ServiceError.from(error).message)
        }
    }
}
