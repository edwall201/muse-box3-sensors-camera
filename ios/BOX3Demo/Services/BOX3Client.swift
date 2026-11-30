import Foundation

/// The BOX-3's home-network web console.
protocol BOX3Service: Sendable {
    /// `GET /status`.
    func status() async throws(ServiceError) -> StatusPayload
    /// `GET /photo.jpg`: JPEG bytes, 640×480.
    func photo() async throws(ServiceError) -> Data
}

/// Result of a Settings "Test connection" button.
struct ConnectionTestResult: Sendable, Equatable {
    var ok: Bool
    var text: String
}

struct LiveBOX3Client: BOX3Service {
    let baseURL: URL?
    let password: String
    let session: URLSession

    static let statusTimeout: TimeInterval = 8
    static let photoTimeout: TimeInterval = 25

    /// One session for the BOX-3. Its web server keeps at most three sockets, so
    /// the app never opens more than two to it.
    static let sharedSession: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.httpMaximumConnectionsPerHost = 2
        config.timeoutIntervalForRequest = photoTimeout
        config.timeoutIntervalForResource = 30
        config.requestCachePolicy = .reloadIgnoringLocalCacheData
        config.urlCache = nil
        config.waitsForConnectivity = false
        return URLSession(configuration: config)
    }()

    init(host: String, password: String, session: URLSession = LiveBOX3Client.sharedSession) {
        self.baseURL = AppConfig.lanBaseURL(host)
        self.password = password
        self.session = session
    }

    func status() async throws(ServiceError) -> StatusPayload {
        let data = try await get("status", timeout: Self.statusTimeout).0
        do {
            return try JSONDecoder().decode(StatusPayload.self, from: data)
        } catch {
            throw ServiceError.from(error)
        }
    }

    func photo() async throws(ServiceError) -> Data {
        let (data, response) = try await get("photo.jpg", timeout: Self.photoTimeout)
        let type = (response as? HTTPURLResponse)?.value(forHTTPHeaderField: "Content-Type") ?? ""
        guard type.hasPrefix("image/") || data.starts(with: [0xFF, 0xD8]) else {
            throw .decoding("expected a JPEG, got \(type.isEmpty ? "no content type" : type)")
        }
        return data
    }

    func testConnection() async -> ConnectionTestResult {
        do {
            let (_, response) = try await get("status", timeout: Self.statusTimeout, checkStatus: false)
            let code = (response as? HTTPURLResponse)?.statusCode ?? 0
            var text = HTTP.describe(status: code)
            if code == 401 { text += " — wrong password" }
            return ConnectionTestResult(ok: code == 200, text: text)
        } catch {
            return ConnectionTestResult(ok: false, text: error.message)
        }
    }

    private func get(_ path: String, timeout: TimeInterval,
                     checkStatus: Bool = true) async throws(ServiceError) -> (Data, URLResponse) {
        guard let baseURL else { throw .notConfigured("The BOX-3 address") }
        var request = URLRequest(url: baseURL.appending(path: path), timeoutInterval: timeout)
        request.setValue(HTTP.basicAuth(user: AppConfig.box3User, password: password),
                         forHTTPHeaderField: "Authorization")
        let data: Data, response: URLResponse
        do {
            (data, response) = try await session.data(for: request)
        } catch {
            throw ServiceError.from(error)
        }
        if checkStatus { try HTTP.check(response, body: data) }
        return (data, response)
    }
}
