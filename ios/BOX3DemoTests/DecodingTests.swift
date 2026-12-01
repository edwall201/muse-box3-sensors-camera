import Foundation
import Testing
@testable import BOX3Demo

private func decode<T: Decodable>(_ type: T.Type, _ json: String) throws -> T {
    try JSONDecoder().decode(T.self, from: Data(json.utf8))
}

@Suite("BOX-3 /status")
struct StatusDecodingTests {
    @Test func fullPayload() throws {
        let s = try decode(StatusPayload.self, """
        {"presence":{"camera":"ok","present":true,"arrived_s":123,"last_seen_s":2,"last_left_s":600,
          "events":[{"event":"arrived","s":123},{"event":"left","s":600}]},
         "sensors":{"temperature":{"value":22.4,"unit":"celsius","age_s":3},
                    "humidity":{"value":41.0,"unit":"percent_rh","age_s":3}}}
        """)
        let p = try #require(s.presence)
        #expect(p.camera == "ok")
        #expect(p.cameraState == .ok)
        #expect(p.present == true)
        #expect(p.arrivedSeconds == 123)
        #expect(p.lastSeenSeconds == 2)
        #expect(p.lastLeftSeconds == 600)
        #expect(p.events == [PresenceEvent(event: .arrived, seconds: 123), PresenceEvent(event: .left, seconds: 600)])
        #expect(s.sensors?.temperature == SensorReading(value: 22.4, unit: "celsius", ageSeconds: 3))
        #expect(s.sensors?.humidity?.value == 41)
    }

    @Test func presentNullBeforeFirstCheck() throws {
        let s = try decode(StatusPayload.self, """
        {"presence":{"camera":"starting","present":null,"arrived_s":null,"last_seen_s":null,
          "last_left_s":null,"events":[]}}
        """)
        let p = try #require(s.presence)
        #expect(p.present == nil)
        #expect(p.arrivedSeconds == nil)
        #expect(p.lastSeenSeconds == nil)
        #expect(p.lastLeftSeconds == nil)
        #expect(p.events.isEmpty)
        #expect(p.cameraState == .starting)
    }

    @Test func missingSensorsKey() throws {
        let s = try decode(StatusPayload.self, """
        {"presence":{"camera":"not answering","present":false,"last_left_s":600,"events":[{"event":"left","s":600}]}}
        """)
        #expect(s.sensors == nil)
        #expect(s.presence?.present == false)
        #expect(s.presence?.cameraState == .notAnswering)
        #expect(s.presence?.arrivedSeconds == nil)
    }

    @Test func missingKeysAndUnknownValuesAreTolerated() throws {
        let s = try decode(StatusPayload.self, """
        {"presence":{"camera":"paused during a call","events":[{"event":"arrived","s":5},{"event":"teleported","s":9},{"s":1}]},
         "sensors":{"temperature":{"unit":"celsius"},"humidity":{"value":40,"age_s":20}},
         "uptime_s":999}
        """)
        #expect(s.presence?.cameraState == .pausedDuringCall)
        #expect(s.presence?.present == nil)
        #expect(s.presence?.events == [PresenceEvent(event: .arrived, seconds: 5)])
        #expect(s.sensors?.temperature == nil)
        #expect(s.sensors?.humidity?.ageSeconds == 20)
    }

    @Test func emptyObject() throws {
        let s = try decode(StatusPayload.self, "{}")
        #expect(s.presence == nil)
        #expect(s.sensors == nil)
    }

    @Test func lightKey() throws {
        let on = try decode(StatusPayload.self, #"{"presence":{"events":[]},"light":{"on":true}}"#)
        #expect(on.light == LightStatus(on: true))
        let off = try decode(StatusPayload.self, #"{"light":{"on":false}}"#)
        #expect(off.light == LightStatus(on: false))
        // Firmware without a light leaves the key out; the card stays hidden.
        #expect(try decode(StatusPayload.self, #"{"presence":{"events":[]}}"#).light == nil)
        // A malformed value does not break the rest of the payload.
        let odd = try decode(StatusPayload.self, #"{"presence":{"present":true,"events":[]},"light":{"on":"yes"}}"#)
        #expect(odd.light == LightStatus(on: false))
        #expect(odd.presence?.present == true)
        #expect(try decode(LightStatus.self, #"{"on":true}"#).on)
    }

    @Test func unknownCameraString() throws {
        let s = try decode(StatusPayload.self, #"{"presence":{"camera":"rebooting","events":[]}}"#)
        #expect(s.presence?.cameraState == .other)
        #expect(s.presence?.camera == "rebooting")
    }
}

@Suite("ntfy JSON stream")
struct NtfyDecodingTests {
    @Test func openAndKeepaliveAreNotMessages() throws {
        let open = try #require(NtfyEvent.decode(line: #"{"id":"a1","time":1732900000,"event":"open","topic":"t"}"#))
        #expect(open.event == .open)
        #expect(open.asMessage == nil)
        let ka = try #require(NtfyEvent.decode(line: #"{"id":"a2","time":1732900045,"event":"keepalive","topic":"t"}"#))
        #expect(ka.event == .keepalive)
        #expect(ka.asMessage == nil)
    }

    @Test func messageWithAttachment() throws {
        let line = """
        {"id":"xYz12","time":1732900000,"expires":1732943200,"event":"message","topic":"t","title":"BOX-3",
         "message":"Someone arrived in front of the BOX-3.",
         "attachment":{"name":"arrival.jpg","type":"image/jpeg","size":31337,"expires":1732910800,
                       "url":"https://ntfy.sh/file/xYz12.jpg"}}
        """.replacingOccurrences(of: "\n", with: "")
        let m = try #require(NtfyEvent.decode(line: line)?.asMessage)
        #expect(m.id == "xYz12")
        #expect(m.date == Date(timeIntervalSince1970: 1_732_900_000))
        #expect(m.title == "BOX-3")
        #expect(m.message == "Someone arrived in front of the BOX-3.")
        #expect(m.attachment?.url == URL(string: "https://ntfy.sh/file/xYz12.jpg"))
        #expect(m.attachment?.isImage == true)
        #expect(m.attachment?.expires == 1_732_910_800)
    }

    @Test func messageWithoutAttachmentOrTitle() throws {
        let m = try #require(NtfyEvent.decode(line: #"{"id":"q","time":1,"event":"message","message":"hi"}"#)?.asMessage)
        #expect(m.attachment == nil)
        #expect(m.title == nil)
    }

    @Test func unknownEventAndGarbage() {
        #expect(NtfyEvent.decode(line: #"{"id":"p","event":"poll_request"}"#)?.event == .pollRequest)
        #expect(NtfyEvent.decode(line: #"{"event":"something_new"}"#)?.event == .other)
        #expect(NtfyEvent.decode(line: "") == nil)
        #expect(NtfyEvent.decode(line: "not json") == nil)
    }

    @Test func historyBodyParsesOnlyMessages() {
        let body = """
        {"id":"1","time":100,"event":"message","message":"first"}
        {"id":"k","time":101,"event":"keepalive"}

        {"id":"2","time":200,"event":"message","message":"second","attachment":{"name":"a.jpg","type":"image/jpeg","url":"https://ntfy.sh/file/2.jpg"}}
        """
        let messages = LiveNtfyClient.parse(lines: Data(body.utf8))
        #expect(messages.map(\.id) == ["1", "2"])
    }

    @Test func topicURLs() throws {
        let c = LiveNtfyClient(server: "https://ntfy.sh/", topic: "box3-secret")
        #expect(try c.historyURL().absoluteString == "https://ntfy.sh/box3-secret/json?poll=1&since=12h")
        #expect(try c.streamURL(since: nil).absoluteString == "https://ntfy.sh/box3-secret/json")
        #expect(try c.streamURL(since: "xYz12").absoluteString == "https://ntfy.sh/box3-secret/json?since=xYz12")
        #expect(LiveNtfyClient(server: "", topic: "").topicURL == nil)
        #expect(LiveNtfyClient(server: "ntfy.example.com", topic: "t").topicURL?.absoluteString
                == "https://ntfy.example.com/t/json")
    }
}

@Suite("Bridge /remote/cmd")
struct RemoteDecodingTests {
    @Test func fullResponse() throws {
        let r = try decode(RemoteResponse.self, """
        {"ok":true,"telemetry":{"drive":"remote","mode":"live","state":"REMOTE","cmd":"forward + left",
          "speed":60,"pwmL":45,"pwmR":-12,"v":0.36,"w":0.0,"dist":1.21,"tracked":true},"age_s":0.12}
        """)
        #expect(r.ok == true)
        #expect(r.ageSeconds == 0.12)
        #expect(r.isFresh)
        let t = try #require(r.telemetry)
        #expect(t.driveMode == .remote)
        #expect(t.state == "REMOTE")
        #expect(t.cmd == "forward + left")
        #expect(t.pwmL == 45)
        #expect(t.pwmR == -12)
        #expect(t.dist == 1.21)
        #expect(t.tracked == true)
    }

    @Test func noPageYet() throws {
        let r = try decode(RemoteResponse.self, #"{"ok":true,"telemetry":null,"age_s":null}"#)
        #expect(r.telemetry == nil)
        #expect(r.ageSeconds == nil)
        #expect(!r.isFresh)
    }

    @Test func staleTelemetry() throws {
        let r = try decode(RemoteResponse.self, #"{"ok":true,"telemetry":{"drive":"auto","state":"WAIT","dist":null},"age_s":1.51}"#)
        #expect(r.telemetry?.dist == nil)
        #expect(r.telemetry?.driveMode == .auto)
        #expect(!r.isFresh)
        let edge = try decode(RemoteResponse.self, #"{"ok":true,"telemetry":{"drive":"auto"},"age_s":1.5}"#)
        #expect(edge.isFresh)
    }

    @Test func wrongKeyBody() throws {
        let r = try decode(RemoteResponse.self, #"{"ok":false,"error":"wrong key"}"#)
        #expect(r.ok == false)
        #expect(r.telemetry == nil)
    }

    @Test func commandEncodingMatchesRemoteHTML() throws {
        let plain = RemoteCommand(key: "4821", dirs: [.up, .left], speed: 60)
        let json = try #require(try JSONSerialization.jsonObject(with: JSONEncoder().encode(plain)) as? [String: Any])
        #expect(json["key"] as? String == "4821")
        #expect(json["dirs"] as? [String] == ["up", "left"])
        #expect(json["speed"] as? Int == 60)
        #expect(json["drive"] == nil)
        #expect(json["action"] == nil)

        let oneShot = RemoteCommand(key: "4821", dirs: [], speed: 20, drive: .remote, action: "reset")
        let j2 = try #require(try JSONSerialization.jsonObject(with: JSONEncoder().encode(oneShot)) as? [String: Any])
        #expect(j2["drive"] as? String == "remote")
        #expect(j2["action"] as? String == "reset")
        #expect(j2["dirs"] as? [String] == [])
    }

    @Test func directionOrder() {
        #expect(Set<Direction>([.right, .left, .down, .up]).sorted() == [.up, .down, .left, .right])
    }
}

@Suite("Settings values")
struct ConfigTests {
    @Test func lanAddresses() {
        #expect(AppConfig.lanBaseURL("192.168.1.50")?.absoluteString == "http://192.168.1.50")
        #expect(AppConfig.lanBaseURL(" 192.168.1.20:8765/ ")?.absoluteString == "http://192.168.1.20:8765")
        #expect(AppConfig.lanBaseURL("http://10.0.0.2")?.absoluteString == "http://10.0.0.2")
        #expect(AppConfig.lanBaseURL("") == nil)
    }

    @Test func usable() {
        var c = AppConfig()
        #expect(!c.isUsable)
        c.demoMode = true
        #expect(c.isUsable)
        c = AppConfig(box3Host: "192.168.1.50")
        #expect(c.isUsable)
    }

    @Test func demoStatusIsConsistent() {
        for t in stride(from: 0.0, to: 1000, by: 7) {
            let s = MockBOX3Service.payload(at: t)
            let p = s.presence!
            #expect(p.events.count <= 10)
            if p.present == true { #expect(p.arrivedSeconds != nil) } else { #expect(p.lastLeftSeconds != nil) }
            #expect(p.events == p.events.sorted { $0.seconds < $1.seconds })
        }
    }
}
