import Foundation

/// `simulation/bridge.py`'s phone-remote endpoint.
protocol BridgeService: Sendable {
    /// `POST /remote/cmd`. Returns the simulation page's latest telemetry.
    func send(_ command: RemoteCommand) async throws(ServiceError) -> RemoteResponse
}

struct LiveBridgeClient: BridgeService {
    let commandURL: URL?
    let session: URLSession

    /// Commands go out ten times a second; a reply slower than this is no use for driving.
    static let timeout: TimeInterval = 2

    static let sharedSession: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.httpMaximumConnectionsPerHost = 2
        config.timeoutIntervalForRequest = timeout
        config.requestCachePolicy = .reloadIgnoringLocalCacheData
        config.urlCache = nil
        return URLSession(configuration: config)
    }()

    init(host: String, session: URLSession = LiveBridgeClient.sharedSession) {
        commandURL = AppConfig.lanBaseURL(host)?.appending(path: "remote").appending(path: "cmd")
        self.session = session
    }

    func request(for command: RemoteCommand) throws(ServiceError) -> URLRequest {
        guard let commandURL else { throw .notConfigured("The bridge address") }
        var request = URLRequest(url: commandURL, timeoutInterval: Self.timeout)
        request.httpMethod = "POST"
        request.setValue("application/json", forHTTPHeaderField: "Content-Type")
        do {
            request.httpBody = try JSONEncoder().encode(command)
        } catch {
            throw .decoding(String(describing: error))
        }
        return request
    }

    func send(_ command: RemoteCommand) async throws(ServiceError) -> RemoteResponse {
        let request = try request(for: command)
        let data: Data, response: URLResponse
        do {
            (data, response) = try await session.data(for: request)
        } catch {
            throw ServiceError.from(error)
        }
        try HTTP.check(response, body: data)
        do {
            return try JSONDecoder().decode(RemoteResponse.self, from: data)
        } catch {
            throw ServiceError.from(error)
        }
    }

    func testConnection(key: String) async -> ConnectionTestResult {
        do {
            let request = try request(for: RemoteCommand(key: key, dirs: [], speed: 60))
            let (data, response) = try await session.data(for: request)
            let code = (response as? HTTPURLResponse)?.statusCode ?? 0
            var text = HTTP.describe(status: code)
            if code == 403 { text += " — wrong key" }
            if code == 200, let reply = try? JSONDecoder().decode(RemoteResponse.self, from: data) {
                text += reply.isFresh ? ", simulation page open" : ", simulation page not open"
            }
            return ConnectionTestResult(ok: code == 200, text: text)
        } catch {
            return ConnectionTestResult(ok: false, text: ServiceError.from(error).message)
        }
    }
}
