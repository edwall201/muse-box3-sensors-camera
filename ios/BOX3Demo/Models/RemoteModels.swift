import Foundation

/// A direction on the remote pad, in the order the bridge expects them.
enum Direction: String, CaseIterable, Codable, Sendable, Comparable {
    case up, down, left, right

    static func < (a: Direction, b: Direction) -> Bool {
        allCases.firstIndex(of: a)! < allCases.firstIndex(of: b)!
    }
}

enum DriveMode: String, Codable, Sendable, CaseIterable {
    case auto, remote
}

/// `POST /remote/cmd` body, exactly as `simulation/remote.html` sends it.
struct RemoteCommand: Encodable, Sendable, Equatable {
    var key: String
    var dirs: [Direction]
    var speed: Int
    /// One-shot fields; omitted from the JSON when `nil`.
    var drive: DriveMode?
    var action: String?

    static let speedRange = 20...100
}

struct RemoteResponse: Decodable, Sendable, Equatable {
    var ok: Bool?
    var telemetry: RemoteTelemetry?
    var ageSeconds: Double?

    enum CodingKeys: String, CodingKey {
        case ok, telemetry
        case ageSeconds = "age_s"
    }

    init(ok: Bool? = true, telemetry: RemoteTelemetry?, ageSeconds: Double?) {
        self.ok = ok
        self.telemetry = telemetry
        self.ageSeconds = ageSeconds
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        ok = try c.decodeIfPresent(Bool.self, forKey: .ok)
        telemetry = try? c.decodeIfPresent(RemoteTelemetry.self, forKey: .telemetry)
        ageSeconds = try c.decodeIfPresent(Double.self, forKey: .ageSeconds)
    }

    /// The simulation page stopped posting telemetry (or never has).
    static let staleAfterSeconds = 1.5

    var isFresh: Bool {
        guard telemetry != nil, let ageSeconds else { return false }
        return ageSeconds <= Self.staleAfterSeconds
    }
}

/// The simulation page's state as it last posted it to the bridge.
struct RemoteTelemetry: Codable, Sendable, Equatable {
    var drive: String?
    var mode: String?
    var state: String?
    var cmd: String?
    var speed: Double?
    var pwmL: Double?
    var pwmR: Double?
    var v: Double?
    var w: Double?
    var dist: Double?
    var tracked: Bool?

    var driveMode: DriveMode? { drive.flatMap(DriveMode.init(rawValue:)) }
}

/// The controller states the simulation reports, with the colours remote.html uses.
enum ControllerState: String, Sendable {
    case follow = "FOLLOW"
    case hold = "HOLD"
    case tooClose = "TOO CLOSE"
    case lost = "LOST"
    case wait = "WAIT"
    case remote = "REMOTE"
    case guardStop = "GUARD"
}
