import Foundation
import Observation

/// Drives the person-following simulation through bridge.py, the same way
/// `simulation/remote.html` does: the held directions go out every 100 ms and
/// right away on any change, and each reply carries the page's telemetry. The
/// page stops the car when commands stop for 0.6 s; this model also sends an
/// explicit stop whenever it stops sending.
@MainActor
@Observable
final class RemoteViewModel {
    static let speedStep = 10

    private(set) var response: RemoteResponse?
    private(set) var problem: ServiceError?
    private(set) var touchDirs: Set<Direction> = []
    private(set) var controllerDirs: Set<Direction> = []
    private(set) var speed = 60
    /// The command loop is running (tab visible, app active).
    private(set) var isRunning = false
    /// A request failed: the car was told to stop and the 100 ms loop is paused;
    /// a slow retry probes until the bridge answers again.
    private(set) var isHalted = false
    /// Bumped on each new press; drives the haptic tick.
    private(set) var presses = 0

    private let service: any BridgeService
    private let key: String
    private let interval: Duration
    private let retryInterval: Duration
    private var pendingDrive: DriveMode?
    private var pendingAction: String?
    private var busy = false
    private var again = false

    init(service: any BridgeService, key: String,
         interval: Duration = .milliseconds(100), retryInterval: Duration = .seconds(2)) {
        self.service = service
        self.key = key
        self.interval = interval
        self.retryInterval = retryInterval
    }

    // MARK: State for the screen

    var heldDirs: Set<Direction> { touchDirs.union(controllerDirs) }

    /// The simulation page is open and posting telemetry.
    var simReady: Bool { response?.isFresh ?? false }

    var telemetry: RemoteTelemetry? { simReady ? response?.telemetry : nil }

    var canDrive: Bool { simReady && telemetry?.driveMode == .remote }

    var drive: DriveMode? { telemetry?.driveMode }

    // MARK: Loop

    /// Sends commands until the calling task is cancelled, then stops the car.
    func run() async {
        guard !isRunning else { return }
        isRunning = true
        let clock = ContinuousClock()
        while !Task.isCancelled {
            if isHalted {
                // Nothing is sent until the retry is due, unless Retry succeeds first.
                let due = clock.now.advanced(by: retryInterval)
                while isHalted && clock.now < due && !Task.isCancelled {
                    try? await clock.sleep(for: interval)
                }
                if Task.isCancelled { break }
                if isHalted { await send() }
                continue
            }
            let next = clock.now.advanced(by: interval)
            await send()
            try? await clock.sleep(until: next)
        }
        isRunning = false
        await stopCar()
    }

    /// Clears every held direction and sends one empty command, best effort. Runs
    /// outside the cancelled task so the request is not cancelled with it.
    func stopCar() async {
        touchDirs = []
        controllerDirs = []
        let command = RemoteCommand(key: key, dirs: [], speed: speed)
        let service = service
        await Task { _ = try? await service.send(command) }.value
    }

    private func command() -> RemoteCommand {
        let dirs = isRunning && !isHalted && canDrive ? heldDirs.sorted() : []
        defer { pendingDrive = nil; pendingAction = nil }
        return RemoteCommand(key: key, dirs: dirs, speed: speed, drive: pendingDrive, action: pendingAction)
    }

    /// One request at a time; a change while one is in flight is sent when it returns.
    func send() async {
        if busy { again = true; return }
        busy = true
        defer { busy = false }
        repeat {
            again = false
            do {
                response = try await service.send(command())
                problem = nil
                isHalted = false
            } catch {
                guard isRunning, !Task.isCancelled else { return }
                fail(error)
                return
            }
        } while again
    }

    private func fail(_ error: ServiceError) {
        problem = error
        guard !isHalted else { return }
        isHalted = true
        touchDirs = []
        controllerDirs = []
        let command = RemoteCommand(key: key, dirs: [], speed: speed)
        let service = service
        Task { _ = try? await service.send(command) }
    }

    private func sendNow() {
        guard isRunning else { return }
        Task { await send() }
    }

    // MARK: Input

    func press(_ dir: Direction) {
        guard isRunning, canDrive, !touchDirs.contains(dir) else { return }
        touchDirs.insert(dir)
        presses += 1
        sendNow()
    }

    func release(_ dir: Direction) {
        guard touchDirs.remove(dir) != nil else { return }
        sendNow()
    }

    func setControllerDirs(_ dirs: Set<Direction>) {
        let next = canDrive ? dirs : []
        guard next != controllerDirs else { return }
        if !next.subtracting(controllerDirs).isEmpty { presses += 1 }
        controllerDirs = next
        sendNow()
    }

    func stop() {
        touchDirs = []
        controllerDirs = []
        presses += 1
        sendNow()
    }

    func setDrive(_ mode: DriveMode) {
        if mode == .auto { touchDirs = []; controllerDirs = [] }
        pendingDrive = mode
        sendNow()
    }

    func setSpeed(_ value: Int) {
        let snapped = min(max(Int((Double(value) / Double(Self.speedStep)).rounded()) * Self.speedStep,
                              RemoteCommand.speedRange.lowerBound), RemoteCommand.speedRange.upperBound)
        guard snapped != speed else { return }
        speed = snapped
        sendNow()
    }

    func resetCar() {
        pendingAction = "reset"
        sendNow()
    }

    func retry() {
        sendNow()
    }
}
