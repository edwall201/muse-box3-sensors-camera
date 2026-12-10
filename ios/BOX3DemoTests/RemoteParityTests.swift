import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif
import Testing
@testable import BOX3Demo

@Suite("Physical remote protocol")
struct PhysicalRemoteProtocolTests {
    @Test func offlineDemoStopAlsoLeavesAutomaticMode() async throws {
        let demo = MockBridgeService()
        _ = try await demo.send(RemoteCommand(key: "demo", dirs: [], speed: 60, drive: .auto))
        let stopped = try await demo.send(RemoteCommand(key: "demo", dirs: [], speed: 60, action: "stop"))
        #expect(stopped.telemetry?.driveMode == .remote)
        #expect(stopped.telemetry?.pwmL == 0 && stopped.telemetry?.pwmR == 0)
    }
    @Test func connectionTestSendsOnlyAuthenticatedStop() async throws {
        let host = "10.22.0.1"
        StubURLProtocol.set(.init(status: 200, body: Data(#"{"ok":true,"age_s":0,"telemetry":{"drive":"remote","state":"STOP"}}"#.utf8)), for: host)
        let session = StubURLProtocol.session()
        defer { session.invalidateAndCancel() }
        let client = LiveBridgeClient(box3Host: host, password: "test", session: session)
        let result = await client.testConnection(key: "")
        #expect(result.ok)
        let requests = StubURLProtocol.requests(for: host)
        #expect(requests.count == 1)
        let request = try #require(requests.first)
        let body = try #require(request.httpBody)
        let json = try #require(JSONSerialization.jsonObject(with: body) as? [String: Any])
        #expect(json["action"] as? String == "stop")
        #expect(json["dirs"] as? [String] == [])
        #expect(request.value(forHTTPHeaderField: "X-BOX3") == "1")
        #expect(request.url?.port == 50000)
    }
    @Test func malformedConnectionReplyDoesNotPass() async {
        let host = "10.22.0.2"
        StubURLProtocol.set(.init(status: 200, body: Data("not a controller".utf8)), for: host)
        let session = StubURLProtocol.session()
        defer { session.invalidateAndCancel() }
        let result = await LiveBridgeClient(box3Host: host, password: "test", session: session).testConnection(key: "")
        #expect(!result.ok)
    }
    @Test func passwordAndBusyErrorsRemainVisible() async {
        let session = StubURLProtocol.session()
        defer { session.invalidateAndCancel() }
        StubURLProtocol.set(.init(status: 401, body: Data()), for: "10.22.0.3")
        do {
            _ = try await LiveBridgeClient(box3Host: "10.22.0.3", password: "bad", session: session)
                .send(RemoteCommand(key: "", dirs: [], speed: 60))
            Issue.record("Wrong password must fail")
        } catch { #expect(error == .unauthorized) }
        StubURLProtocol.set(.init(status: 503, body: Data("Motor busy".utf8)), for: "10.22.0.4")
        do {
            _ = try await LiveBridgeClient(box3Host: "10.22.0.4", password: "test", session: session)
                .send(RemoteCommand(key: "", dirs: [], speed: 60))
            Issue.record("Busy controller must fail")
        } catch { #expect(error == .unavailable("Motor busy")) }
    }
    @Test func motorURLAndAuthenticationUseSavedPort() throws {
        let client = LiveBridgeClient(box3Host: "http://192.168.1.50:80", password: "test-password", port: 50123)
        let request = try client.request(for: RemoteCommand(key: "", dirs: [.up], speed: 60))
        #expect(request.url?.absoluteString == "http://192.168.1.50:50123/motor/remote")
        #expect(request.value(forHTTPHeaderField: "Authorization") == HTTP.basicAuth(user: "box3", password: "test-password"))
        #expect(request.value(forHTTPHeaderField: "X-BOX3") == "1")
        #expect(request.timeoutInterval == 2)
        let body = try #require(request.httpBody)
        let json = try #require(JSONSerialization.jsonObject(with: body) as? [String: Any])
        #expect(json["dirs"] as? [String] == ["up"])
        #expect(json["speed"] as? Int == 60)
    }
    @Test func simulationDoesNotReceiveBOX3Credentials() throws {
        let client = LiveBridgeClient(host: "192.168.1.20:8765")
        let request = try client.request(for: RemoteCommand(key: "4821", dirs: [], speed: 60))
        #expect(request.url?.path == "/remote/cmd")
        #expect(request.value(forHTTPHeaderField: "Authorization") == nil)
        #expect(request.value(forHTTPHeaderField: "X-BOX3") == nil)
    }
    @Test func portsAndUnsafeAddressesAreRejected() {
        #expect(AppConfig().motorPort == 50000)
        #expect(!AppConfig().physicalRemote)
        #expect(AppConfig.motorPort(from: " 50001 ") == 50001)
        for value in ["", "0", "65536", "1.5", "-1", "abc"] { #expect(AppConfig.motorPort(from: value) == nil) }
        #expect(AppConfig.motorCommandURL(host: "192.168.1.50", port: 0) == nil)
        #expect(AppConfig.lanBaseURL("http://example.com") == nil)
        #expect(AppConfig.lanBaseURL("http://user:pass@192.168.1.50") == nil)
        #expect(AppConfig.lanBaseURL("192.168.1.50?key=secret") == nil)
        #expect(AppConfig.lanBaseURL("https://example.com") != nil)
    }
    @Test func previewCalibrationAndPWMDecode() throws {
        let data = Data(#"{"ok":true,"age_s":0,"telemetry":{"drive":"preview","state":"preview","pwmL":0,"pwmR":0,"dist":1.5},"follow":{"calibration_ready":true,"box_label":"person","calibrated":false,"box_width":0.3},"notice":"Saved"}"#.utf8)
        let result = try JSONDecoder().decode(RemoteResponse.self, from: data)
        #expect(result.telemetry?.driveMode == .preview)
        #expect(result.follow?.ready == true)
        #expect(result.follow?.label == "person")
        #expect(result.notice == "Saved")
        #expect(result.isFresh)
        #expect(!RemoteResponse(telemetry: RemoteTelemetry(drive: "remote"), ageSeconds: -1).isFresh)
    }
    @Test func calibrationEncodingUsesFirmwareField() throws {
        let command = RemoteCommand(key: "", dirs: [], speed: 60, action: "calibrate", distanceMeters: 1.5)
        let json = try #require(JSONSerialization.jsonObject(with: JSONEncoder().encode(command)) as? [String: Any])
        #expect(json["distance_m"] as? Double == 1.5)
        #expect(json["drive"] == nil)
        #expect(json["dirs"] as? [String] == [])
    }
}
