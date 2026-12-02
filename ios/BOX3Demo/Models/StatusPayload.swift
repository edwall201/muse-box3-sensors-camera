import Foundation

/// `GET /status` on the BOX-3. Every field is optional so a firmware that adds,
/// drops or nulls a key still decodes.
struct StatusPayload: Codable, Sendable, Equatable {
    var presence: Presence?
    /// Absent when the DHT11 has no reading yet.
    var sensors: Sensors?
    /// Absent when the firmware has no light.
    var light: LightStatus?
}

/// `"light": {"on": true}` in `/status`, and the reply to `POST /light/on|off`.
struct LightStatus: Codable, Sendable, Equatable {
    var on: Bool

    init(on: Bool) {
        self.on = on
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        // A malformed value reads as off rather than failing the whole /status.
        on = (try? c.decodeIfPresent(Bool.self, forKey: .on)) ?? false
    }
}

struct Presence: Codable, Sendable, Equatable {
    var camera: String?
    /// `nil` before the first check.
    var present: Bool?
    var arrivedSeconds: Double?
    var lastSeenSeconds: Double?
    var lastLeftSeconds: Double?
    /// Newest first.
    var events: [PresenceEvent]

    enum CodingKeys: String, CodingKey {
        case camera, present, events
        case arrivedSeconds = "arrived_s"
        case lastSeenSeconds = "last_seen_s"
        case lastLeftSeconds = "last_left_s"
    }

    init(camera: String? = nil, present: Bool? = nil, arrivedSeconds: Double? = nil,
         lastSeenSeconds: Double? = nil, lastLeftSeconds: Double? = nil, events: [PresenceEvent] = []) {
        self.camera = camera
        self.present = present
        self.arrivedSeconds = arrivedSeconds
        self.lastSeenSeconds = lastSeenSeconds
        self.lastLeftSeconds = lastLeftSeconds
        self.events = events
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        camera = try c.decodeIfPresent(String.self, forKey: .camera)
        present = try c.decodeIfPresent(Bool.self, forKey: .present)
        arrivedSeconds = try c.decodeIfPresent(Double.self, forKey: .arrivedSeconds)
        lastSeenSeconds = try c.decodeIfPresent(Double.self, forKey: .lastSeenSeconds)
        lastLeftSeconds = try c.decodeIfPresent(Double.self, forKey: .lastLeftSeconds)
        // Skip events that do not parse instead of failing the whole payload.
        events = (try? c.decodeIfPresent([Lossy<PresenceEvent>].self, forKey: .events))?
            .compactMap(\.value) ?? []
    }

    /// The camera field as a known state, for colouring the status chip.
    var cameraState: CameraState { CameraState(rawValue: camera ?? "") ?? .other }
}

enum CameraState: String, Sendable {
    case starting
    case ok
    case notAnswering = "not answering"
    case pausedDuringCall = "paused during a call"
    case other
}

struct PresenceEvent: Codable, Sendable, Equatable, Hashable {
    enum Kind: String, Codable, Sendable {
        case arrived, left
    }

    var event: Kind
    /// Seconds ago, as of the poll that returned it.
    var seconds: Double

    enum CodingKeys: String, CodingKey {
        case event
        case seconds = "s"
    }
}

struct Sensors: Codable, Sendable, Equatable {
    var temperature: SensorReading?
    var humidity: SensorReading?

    init(temperature: SensorReading? = nil, humidity: SensorReading? = nil) {
        self.temperature = temperature
        self.humidity = humidity
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        temperature = try? c.decodeIfPresent(SensorReading.self, forKey: .temperature)
        humidity = try? c.decodeIfPresent(SensorReading.self, forKey: .humidity)
    }
}

struct SensorReading: Codable, Sendable, Equatable {
    var value: Double
    var unit: String?
    var ageSeconds: Double?

    enum CodingKeys: String, CodingKey {
        case value, unit
        case ageSeconds = "age_s"
    }

    static let staleAfterSeconds: Double = 15
}

/// Decodes an element if it can, otherwise yields `nil`, so one bad array entry
/// does not throw away the rest.
struct Lossy<T: Decodable>: Decodable {
    let value: T?

    init(from decoder: Decoder) throws {
        value = try? T(from: decoder)
    }
}

extension Lossy: Sendable where T: Sendable {}
