import Foundation
import Testing
@testable import BOX3Demo

/// Serves canned responses per host, so suites can run in parallel.
final class StubURLProtocol: URLProtocol, @unchecked Sendable {
    struct Reply: Sendable {
        var status: Int
        var body: Data
        var headers: [String: String] = [:]
    }

    private static let lock = NSLock()
    nonisolated(unsafe) private static var replies: [String: Reply] = [:]
    nonisolated(unsafe) private static var requests: [String: [URLRequest]] = [:]

    static func set(_ reply: Reply, for host: String) {
        lock.withLock { replies[host] = reply; requests[host] = [] }
    }

    static func requests(for host: String) -> [URLRequest] {
        lock.withLock { requests[host] ?? [] }
    }

    static func session() -> URLSession {
        let config = URLSessionConfiguration.ephemeral
        config.protocolClasses = [StubURLProtocol.self]
        return URLSession(configuration: config)
    }

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }

    override func startLoading() {
        let host = request.url?.host() ?? ""
        var recorded = request
        if recorded.httpBody == nil, let stream = request.httpBodyStream {
            stream.open()
            var data = Data()
            var buf = [UInt8](repeating: 0, count: 4096)
            while stream.hasBytesAvailable {
                let n = stream.read(&buf, maxLength: buf.count)
                if n <= 0 { break }
                data.append(buf, count: n)
            }
            stream.close()
            recorded.httpBody = data
        }
        let reply = Self.lock.withLock { () -> Reply? in
            Self.requests[host, default: []].append(recorded)
            return Self.replies[host]
        }
        guard let reply, let url = request.url,
              let response = HTTPURLResponse(url: url, statusCode: reply.status, httpVersion: "HTTP/1.1",
                                             headerFields: reply.headers) else {
            client?.urlProtocol(self, didFailWithError: URLError(.cannotConnectToHost))
            return
        }
        client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
        client?.urlProtocol(self, didLoad: reply.body)
        client?.urlProtocolDidFinishLoading(self)
    }

    override func stopLoading() {}
}

@Suite("HTTP status handling")
struct HTTPStatusTests {
    let session = StubURLProtocol.session()

    @Test func statusSendsBasicAuthAndDecodes() async throws {
        StubURLProtocol.set(.init(status: 200, body: Data(#"{"presence":{"present":null,"events":[]}}"#.utf8),
                                  headers: ["Content-Type": "application/json"]), for: "10.0.0.1")
        let client = LiveBOX3Client(host: "10.0.0.1", password: "s3cret", session: session)
        let s = try await client.status()
        #expect(s.presence?.present == nil)
        let req = try #require(StubURLProtocol.requests(for: "10.0.0.1").first)
        #expect(req.url?.absoluteString == "http://10.0.0.1/status")
        #expect(req.value(forHTTPHeaderField: "Authorization") == "Basic " + Data("box3:s3cret".utf8).base64EncodedString())
    }

    @Test func wrongPasswordIs401() async {
        StubURLProtocol.set(.init(status: 401, body: Data("Unauthorized".utf8),
                                  headers: ["WWW-Authenticate": #"Basic realm="BOX-3""#]), for: "10.0.0.2")
        let client = LiveBOX3Client(host: "10.0.0.2", password: "nope", session: session)
        await #expect(throws: ServiceError.unauthorized) { try await client.status() }
        await #expect(throws: ServiceError.unauthorized) { try await client.photo() }
        let test = await client.testConnection()
        #expect(!test.ok)
        #expect(test.text.hasPrefix("HTTP 401 Unauthorized"))
    }

    @Test func photoBusyIs503WithText() async {
        StubURLProtocol.set(.init(status: 503, body: Data("A photo is already being taken".utf8),
                                  headers: ["Content-Type": "text/plain"]), for: "10.0.0.3")
        let client = LiveBOX3Client(host: "10.0.0.3", password: "x", session: session)
        await #expect(throws: ServiceError.unavailable("A photo is already being taken")) { try await client.photo() }
        #expect(ServiceError.unavailable("A photo is already being taken").message == "A photo is already being taken")
    }

    @Test func photoReturnsJPEG() async throws {
        let jpeg = Data([0xFF, 0xD8, 0xFF, 0xE0, 0, 0x10])
        StubURLProtocol.set(.init(status: 200, body: jpeg, headers: ["Content-Type": "image/jpeg"]), for: "10.0.0.4")
        let client = LiveBOX3Client(host: "10.0.0.4", password: "x", session: session)
        #expect(try await client.photo() == jpeg)
        let req = try #require(StubURLProtocol.requests(for: "10.0.0.4").first)
        #expect(req.timeoutInterval == 25)
    }

    @Test func photoRejectsNonImage() async {
        StubURLProtocol.set(.init(status: 200, body: Data("<html>".utf8), headers: ["Content-Type": "text/html"]),
                            for: "10.0.0.5")
        let client = LiveBOX3Client(host: "10.0.0.5", password: "x", session: session)
        await #expect(throws: ServiceError.self) { try await client.photo() }
    }

    @Test func lightSendsPostWithHeaderAndAuth() async throws {
        StubURLProtocol.set(.init(status: 200, body: Data(#"{"on":true}"#.utf8),
                                  headers: ["Content-Type": "application/json"]), for: "10.0.0.8")
        let client = LiveBOX3Client(host: "10.0.0.8", password: "s3cret", session: session)
        #expect(try await client.setLight(on: true))
        let req = try #require(StubURLProtocol.requests(for: "10.0.0.8").first)
        #expect(req.url?.absoluteString == "http://10.0.0.8/light/on")
        #expect(req.httpMethod == "POST")
        #expect(req.value(forHTTPHeaderField: "X-BOX3") == "1")
        #expect(req.value(forHTTPHeaderField: "Authorization") == "Basic " + Data("box3:s3cret".utf8).base64EncodedString())

        StubURLProtocol.set(.init(status: 200, body: Data(#"{"on":false}"#.utf8)), for: "10.0.0.8")
        #expect(try await client.setLight(on: false) == false)
        #expect(StubURLProtocol.requests(for: "10.0.0.8").first?.url?.path() == "/light/off")
    }

    @Test func lightOnOldFirmwareOrWrongPassword() async {
        StubURLProtocol.set(.init(status: 404, body: Data("Nothing matches the given URI".utf8)), for: "10.0.0.9")
        let old = LiveBOX3Client(host: "10.0.0.9", password: "x", session: session)
        await #expect(throws: ServiceError.unavailable("This BOX-3 firmware has no light. Flash the light branch to add one.")) {
            try await old.setLight(on: true)
        }
        StubURLProtocol.set(.init(status: 401, body: Data()), for: "10.0.0.10")
        let wrong = LiveBOX3Client(host: "10.0.0.10", password: "nope", session: session)
        await #expect(throws: ServiceError.unauthorized) { try await wrong.setLight(on: true) }
    }

    @Test func ntfyTestCountsTheTopicsMessages() async throws {
        let body = """
        {"id":"1","time":100,"event":"message","message":"Someone arrived in front of the BOX-3."}
        {"id":"2","time":200,"event":"message","message":"Someone arrived in front of the BOX-3."}
        """
        StubURLProtocol.set(.init(status: 200, body: Data(body.utf8)), for: "ntfy-count.test")
        let right = LiveNtfyClient(server: "https://ntfy-count.test", topic: "box3-right", session: session)
        let found = await right.testConnection()
        #expect(found.ok)
        #expect(found.text == "HTTP 200 OK, 2 messages in the last 12 h")
        let req = try #require(StubURLProtocol.requests(for: "ntfy-count.test").first)
        #expect(req.url?.absoluteString == "https://ntfy-count.test/box3-right/json?poll=1&since=12h")

        // A mistyped topic still answers 200, but with nothing in it.
        StubURLProtocol.set(.init(status: 200, body: Data()), for: "ntfy-empty.test")
        let wrong = LiveNtfyClient(server: "https://ntfy-empty.test", topic: "box3-Right", session: session)
        let empty = await wrong.testConnection()
        #expect(!empty.ok)
        #expect(empty.text.contains("no messages in the last 12 h"))
    }

    @Test func missingAddressIsNotConfigured() async {
        let client = LiveBOX3Client(host: "", password: "", session: session)
        await #expect(throws: ServiceError.notConfigured("The BOX-3 address")) { try await client.status() }
    }

    @Test func bridgeWrongKeyIs403() async throws {
        StubURLProtocol.set(.init(status: 403, body: Data(#"{"ok": false, "error": "wrong key"}"#.utf8)), for: "10.0.0.6")
        let client = LiveBridgeClient(host: "10.0.0.6:8765", session: session)
        await #expect(throws: ServiceError.wrongKey) {
            try await client.send(RemoteCommand(key: "0000", dirs: [], speed: 60))
        }
        let req = try #require(StubURLProtocol.requests(for: "10.0.0.6").first)
        #expect(req.url?.absoluteString == "http://10.0.0.6:8765/remote/cmd")
        #expect(req.httpMethod == "POST")
        #expect(req.value(forHTTPHeaderField: "Content-Type") == "application/json")
        let body = try #require(req.httpBody)
        let json = try #require(try JSONSerialization.jsonObject(with: body) as? [String: Any])
        #expect(json["key"] as? String == "0000")
    }

    @Test func bridgeOK() async throws {
        StubURLProtocol.set(.init(status: 200, body: Data(#"{"ok": true, "telemetry": null, "age_s": null}"#.utf8)),
                            for: "10.0.0.7")
        let client = LiveBridgeClient(host: "10.0.0.7:8765", session: session)
        let r = try await client.send(RemoteCommand(key: "4821", dirs: [.up], speed: 60))
        #expect(!r.isFresh)
    }

    @Test func expiredAttachmentIs404() async throws {
        StubURLProtocol.set(.init(status: 404, body: Data(#"{"code":40401,"http":404,"error":"page not found"}"#.utf8)),
                            for: "ntfy.test")
        let client = LiveNtfyClient(server: "https://ntfy.test", topic: "t", session: session, attachmentSession: session)
        await #expect(throws: ServiceError.notFound) {
            try await client.attachment(URL(string: "https://ntfy.test/file/gone.jpg")!)
        }
    }
}
