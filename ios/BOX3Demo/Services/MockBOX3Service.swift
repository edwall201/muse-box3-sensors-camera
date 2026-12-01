import Foundation

/// Demo data for the BOX-3: someone arrives every two minutes and stays for 70 s,
/// the DHT11 drifts slowly, and photos take as long as the real I²C capture.
actor MockBOX3Service: BOX3Service {
    static let period: Double = 120
    static let presentFor: Double = 70

    private let epoch: Date
    private let captureDelay: Duration
    private var capturing = false
    private var frame = 0
    private var lightOn = false

    /// - Parameter history: how far into the simulated day the demo starts, so the
    ///   events list is not empty.
    init(history: TimeInterval = 640, captureDelay: Duration = .milliseconds(3300), now: Date = .now) {
        epoch = now.addingTimeInterval(-history)
        self.captureDelay = captureDelay
    }

    func status() async throws(ServiceError) -> StatusPayload {
        try await pause(.milliseconds(120))
        var payload = Self.payload(at: Date.now.timeIntervalSince(epoch))
        payload.light = LightStatus(on: lightOn)
        return payload
    }

    func setLight(on: Bool) async throws(ServiceError) -> Bool {
        try await pause(.milliseconds(150))
        lightOn = on
        return lightOn
    }

    func photo() async throws(ServiceError) -> Data {
        guard !capturing else { throw .unavailable("A photo is already being taken") }
        capturing = true
        defer { capturing = false }
        try await pause(captureDelay)
        frame += 1
        let t = Date.now.timeIntervalSince(epoch)
        let phase = t.truncatingRemainder(dividingBy: Self.period)
        let personX: Double? = phase < Self.presentFor ? 0.5 + 0.35 * sin(t / 9) : nil
        return DemoImages.frame(personX: personX, date: .now, seed: frame)
    }

    private func pause(_ d: Duration) async throws(ServiceError) {
        do { try await Task.sleep(for: d) } catch { throw .transport("Cancelled") }
    }

    /// The simulated `/status` reply `t` seconds into the demo.
    static func payload(at t: Double) -> StatusPayload {
        let phase = t.truncatingRemainder(dividingBy: period)
        let present = phase < presentFor
        var events: [PresenceEvent] = []
        var cycle = (t / period).rounded(.down)
        while cycle >= 0 && events.count < 10 {
            let arrived = cycle * period, left = arrived + presentFor
            if left <= t { events.append(PresenceEvent(event: .left, seconds: (t - left).rounded())) }
            if events.count < 10 { events.append(PresenceEvent(event: .arrived, seconds: (t - arrived).rounded())) }
            cycle -= 1
        }
        let lastLeft = events.first { $0.event == .left }?.seconds
        let presence = Presence(
            camera: "ok",
            present: present,
            arrivedSeconds: present ? phase.rounded() : nil,
            lastSeenSeconds: present ? Double(Int(t) % 2) : nil,
            lastLeftSeconds: present ? lastLeft : (phase - presentFor).rounded(),
            events: events
        )
        let age = Double(Int(t) % 5)
        let sensors = Sensors(
            temperature: SensorReading(value: (224 + 3 * sin(t / 60)).rounded() / 10, unit: "celsius", ageSeconds: age),
            humidity: SensorReading(value: (41 + 1.5 * sin(t / 90)).rounded(), unit: "percent_rh", ageSeconds: age)
        )
        return StatusPayload(presence: presence, sensors: sensors)
    }
}
