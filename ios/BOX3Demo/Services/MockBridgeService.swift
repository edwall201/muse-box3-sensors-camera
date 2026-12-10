import Foundation

/// Demo data for the Remote tab: a small copy of the simulation page's car, with
/// the same speed limits, slew rates, differential drive and PWM as
/// `simulation/index.html`, and a person who wanders about in front of it.
actor MockBridgeService: BridgeService {
    private enum CFG {
        static let target = 1.0, deadband = 0.12, tooClose = 0.5
        static let wheelBase = 0.18, wheelMax = 0.8
        static let vMax = 0.6, vBack = 0.25, wMax = 2.5
        static let accel = 0.8, angAccel = 5.0
        static let kpD = 0.9, kiD = 0.15, kpH = 2.2
        static let phoneTimeout = 0.6
    }

    private var drive: DriveMode = .auto
    private var dirs: Set<Direction> = []
    private var speed = 60
    private var car = (x: 0.0, y: 0.0, th: Double.pi / 2)
    private var v = 0.0, w = 0.0, integral = 0.0
    private var pwmL = 0, pwmR = 0
    private var state = "WAIT"
    private var dist: Double?
    private var tracked = false
    private var lastCommand: Date?
    private var simTime = 0.0

    func send(_ command: RemoteCommand) async throws(ServiceError) -> RemoteResponse {
        do { try await Task.sleep(for: .milliseconds(25)) } catch { throw .transport("Cancelled") }

        let now = Date.now
        // Advance the world to now with the previous command, honouring the page's
        // 0.6 s watchdog for any gap in commands.
        if let last = lastCommand {
            let gap = now.timeIntervalSince(last)
            let held = min(gap, CFG.phoneTimeout)
            step(seconds: held)
            if gap > CFG.phoneTimeout { dirs = []; step(seconds: min(gap - held, 3)) }
        }
        lastCommand = now

        if let d = command.drive, d != drive { drive = d; dirs = []; integral = 0 }
        if command.action == "reset" { resetCar() }
        if command.action == "stop" {
            drive = .remote; dirs = []
            v = 0; w = 0; pwmL = 0; pwmR = 0; state = "REMOTE"
        }
        speed = max(20, min(100, command.speed))
        dirs = drive == .remote ? Set(command.dirs) : []

        let telemetry = RemoteTelemetry(
            drive: drive.rawValue, mode: "demo", state: state, cmd: label, speed: Double(speed),
            pwmL: Double(pwmL), pwmR: Double(pwmR),
            v: (v * 100).rounded() / 100, w: (w * 100).rounded() / 100,
            dist: dist.map { ($0 * 100).rounded() / 100 }, tracked: tracked)
        return RemoteResponse(ok: true, telemetry: telemetry, ageSeconds: 0.08 + 0.1 * Double.random(in: 0...1))
    }

    private var label: String {
        var parts: [String] = []
        if dirs.contains(.up) && !dirs.contains(.down) { parts.append("forward") }
        if dirs.contains(.down) && !dirs.contains(.up) { parts.append("reverse") }
        if dirs.contains(.left) && !dirs.contains(.right) { parts.append("left") }
        if dirs.contains(.right) && !dirs.contains(.left) { parts.append("right") }
        return parts.isEmpty ? "stop" : parts.joined(separator: " + ")
    }

    private func resetCar() {
        car = (0, 0, .pi / 2)
        v = 0; w = 0; integral = 0; pwmL = 0; pwmR = 0; state = "WAIT"
    }

    /// Where the person is, `t` seconds into the demo; `nil` while they are out of view.
    private func person(at t: Double) -> (x: Double, y: Double)? {
        if t.truncatingRemainder(dividingBy: 45) > 40 { return nil }
        return (0.8 * sin(t / 6.5), 1.6 + 0.7 * sin(t / 9.0 + 1))
    }

    private func step(seconds: Double) {
        var left = seconds
        while left > 0 {
            let dt = min(left, 0.02)
            control(dt: dt)
            left -= dt
        }
    }

    private func control(dt: Double) {
        simTime += dt
        var vCmd = 0.0, wCmd = 0.0
        let p = person(at: simTime)
        tracked = p != nil
        var bearing: Double?
        if let p {
            let dx = p.x - car.x, dy = p.y - car.y
            dist = hypot(dx, dy)
            bearing = wrap(atan2(dy, dx) - car.th)
        } else {
            dist = nil
        }

        if drive == .remote {
            let f = (dirs.contains(.up) ? 1.0 : 0) - (dirs.contains(.down) ? 1 : 0)
            let turn = (dirs.contains(.left) ? 1.0 : 0) - (dirs.contains(.right) ? 1 : 0)
            let s = Double(speed) / 100
            vCmd = f > 0 ? s * CFG.vMax : f < 0 ? -s * CFG.vMax * 0.6 : 0
            wCmd = turn * s * CFG.wMax
            state = "REMOTE"
            if vCmd > 0, let d = dist, let b = bearing, d < CFG.tooClose, abs(b) < .pi / 3 {
                vCmd = 0
                state = "GUARD"
            }
        } else if let d = dist, let b = bearing {
            wCmd = clamp(CFG.kpH * b, CFG.wMax)
            if d < CFG.tooClose {
                state = "TOO CLOSE"; vCmd = -CFG.vBack; integral = 0
            } else {
                let e = d - CFG.target
                if abs(e) < CFG.deadband {
                    state = "HOLD"; integral *= 0.9
                } else {
                    state = "FOLLOW"
                    integral = clamp(integral + e * dt, 0.5)
                    vCmd = min(max(CFG.kpD * e + CFG.kiD * integral, -CFG.vBack), CFG.vMax)
                }
                vCmd *= max(0, cos(b))
            }
        } else {
            state = state == "WAIT" ? "WAIT" : "LOST"
            integral = 0
        }

        v = approach(v, vCmd, CFG.accel * dt)
        w = approach(w, wCmd, CFG.angAccel * dt)
        var vl = v - w * CFG.wheelBase / 2, vr = v + w * CFG.wheelBase / 2
        let over = max(1, abs(vl) / CFG.wheelMax, abs(vr) / CFG.wheelMax)
        vl /= over; vr /= over
        pwmL = Int((vl / CFG.wheelMax * 100).rounded())
        pwmR = Int((vr / CFG.wheelMax * 100).rounded())
        let vv = (vl + vr) / 2, ww = (vr - vl) / CFG.wheelBase
        car.th = wrap(car.th + ww * dt)
        car.x = min(max(car.x + vv * cos(car.th) * dt, -2.5), 2.5)
        car.y = min(max(car.y + vv * sin(car.th) * dt, -1.0), 3.4)
    }

    private func approach(_ a: Double, _ b: Double, _ step: Double) -> Double {
        a < b ? min(b, a + step) : max(b, a - step)
    }

    private func clamp(_ x: Double, _ limit: Double) -> Double { min(max(x, -limit), limit) }

    private func wrap(_ a: Double) -> Double { atan2(sin(a), cos(a)) }
}
