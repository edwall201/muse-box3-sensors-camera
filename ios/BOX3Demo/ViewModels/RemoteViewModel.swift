import Foundation
import Observation

/// Commands are serialized; a new screen loop waits for the previous STOP.
@MainActor
@Observable
final class RemoteViewModel {
    static let speedStep = 10
    private(set) var response: RemoteResponse?
    private(set) var problem: ServiceError?
    private(set) var notice: String?
    private(set) var touchDirs: Set<Direction> = []
    private(set) var controllerDirs: Set<Direction> = []
    private(set) var speed = 60
    private(set) var isRunning = false
    private(set) var isHalted = false
    private(set) var presses = 0
    let physical: Bool
    private let service: any BridgeService
    private let key: String
    private let interval: Duration
    private let retryInterval: Duration
    private let now: () -> TimeInterval
    private var receivedAt: TimeInterval = 0
    private var pendingDrive: DriveMode?
    private var pendingAction: String?
    private var pendingCalibration: Double?
    private var autoRequested = false
    private var generation = 0
    private var loopTask: Task<Void, Never>?
    private var sleeper: Task<Void, Never>?
    private var wakePending = false

    init(service: any BridgeService, key: String, physical: Bool = false,
         interval: Duration = .milliseconds(100), retryInterval: Duration = .seconds(2),
         now: @escaping () -> TimeInterval = { ProcessInfo.processInfo.systemUptime }) {
        self.service = service; self.key = key; self.physical = physical
        self.interval = interval; self.retryInterval = retryInterval; self.now = now
    }
    var heldDirs: Set<Direction> { touchDirs.union(controllerDirs) }
    /// Includes local elapsed time, so a stalled request cannot keep input armed.
    var simReady: Bool {
        guard let response, response.isFresh, let age = response.ageSeconds else { return false }
        return age + max(0, now() - receivedAt) <= RemoteResponse.staleAfterSeconds
    }
    var telemetry: RemoteTelemetry? { simReady ? response?.telemetry : nil }
    var canDrive: Bool { isRunning && !isHalted && simReady && telemetry?.driveMode == .remote }
    var drive: DriveMode? { telemetry?.driveMode }

    func run() async {
        let previous = loopTask
        previous?.cancel(); sleeper?.cancel()
        generation += 1
        let token = generation
        isRunning = true; response = nil
        touchDirs = []; controllerDirs = []
        pendingDrive = nil; pendingAction = "stop"; pendingCalibration = nil
        autoRequested = false; notice = nil
        let task = Task { @MainActor [self] in
            await previous?.value
            while !Task.isCancelled && token == generation {
                wakePending = false
                if !canDrive { touchDirs = []; controllerDirs = [] }
                let command = nextCommand()
                do {
                    let result = try await service.send(command)
                    guard token == generation, !Task.isCancelled else { break }
                    let changedMode = result.telemetry?.drive != response?.telemetry?.drive
                    response = result; receivedAt = now()
                    if !result.isFresh || changedMode { touchDirs = []; controllerDirs = [] }
                    if result.telemetry?.driveMode != .auto && result.telemetry?.driveMode != .preview { autoRequested = false }
                    if let message = result.notice { notice = message }
                    problem = nil; isHalted = false
                } catch {
                    guard token == generation, !Task.isCancelled else { break }
                    problem = ServiceError.from(error); isHalted = true
                    touchDirs = []; controllerDirs = []
                    pendingDrive = nil; pendingAction = "stop"; pendingCalibration = nil
                    autoRequested = false
                    await finalStop()
                }
                guard token == generation, !Task.isCancelled else { break }
                if wakePending { continue }
                let duration = isHalted ? retryInterval : interval
                let sleep = Task { _ = try? await Task.sleep(for: duration) }
                sleeper = sleep
                await sleep.value
                sleeper = nil
            }
            await finalStop()
            if token == generation {
                isRunning = false; autoRequested = false
                touchDirs = []; controllerDirs = []
            }
        }
        loopTask = task
        await withTaskCancellationHandler {
            await task.value
        } onCancel: {
            task.cancel()
            Task { @MainActor [weak self] in
                if self?.generation == token { self?.sleeper?.cancel() }
            }
        }
    }
    /// Changing settings must await STOP against the old service first.
    func shutdown() async {
        generation += 1
        isRunning = false; autoRequested = false
        touchDirs = []; controllerDirs = []
        pendingDrive = nil; pendingAction = nil; pendingCalibration = nil
        loopTask?.cancel(); sleeper?.cancel()
        await loopTask?.value
    }
    private func finalStop() async {
        let service = service
        let command = RemoteCommand(key: key, dirs: [], speed: speed, action: "stop")
        // This unstructured task survives cancellation of the screen task.
        await Task { _ = try? await service.send(command) }.value
    }
    private func nextCommand() -> RemoteCommand {
        let action = pendingAction ?? (physical && autoRequested && pendingDrive == nil && !isHalted && simReady
            && (drive == .auto || drive == .preview) ? "heartbeat" : nil)
        let dirs = canDrive && pendingDrive == nil && action == nil ? heldDirs.sorted() : []
        if let mode = pendingDrive { autoRequested = physical && (mode == .auto || mode == .preview) }
        let command = RemoteCommand(key: key, dirs: dirs, speed: speed, drive: pendingDrive,
                                    action: action, distanceMeters: pendingCalibration)
        pendingDrive = nil; pendingAction = nil; pendingCalibration = nil
        return command
    }
    private func wake() {
        guard isRunning else { return }
        wakePending = true; sleeper?.cancel()
    }
    func press(_ dir: Direction) {
        guard canDrive, !touchDirs.contains(dir) else { return }
        touchDirs.insert(dir); presses += 1; wake()
    }
    func release(_ dir: Direction) {
        guard touchDirs.remove(dir) != nil else { return }
        wake()
    }
    func setControllerDirs(_ dirs: Set<Direction>) {
        let next = canDrive ? dirs : []
        guard next != controllerDirs else { return }
        if !next.subtracting(controllerDirs).isEmpty { presses += 1 }
        controllerDirs = next; wake()
    }
    func stop() {
        touchDirs = []; controllerDirs = []; presses += 1
        pendingDrive = nil; pendingAction = "stop"; pendingCalibration = nil
        autoRequested = false; notice = nil; wake()
    }
    func setDrive(_ mode: DriveMode) {
        guard isRunning, simReady, !isHalted else { return }
        if mode == .preview && (!physical || drive != .remote || telemetry?.state == "stopping") { return }
        if physical && mode == .auto && (drive == .preview || telemetry?.state == "stopping") { return }
        touchDirs = []; controllerDirs = []
        autoRequested = false; notice = nil
        pendingDrive = mode; pendingAction = nil; pendingCalibration = nil; wake()
    }
    func calibrate(distance: Double) {
        guard physical, isRunning, simReady, !isHalted, drive == .preview,
              response?.follow?.ready == true, distance.isFinite, (0.25...5).contains(distance) else { return }
        touchDirs = []; controllerDirs = []
        autoRequested = false; pendingDrive = nil; pendingAction = "calibrate"
        pendingCalibration = distance; notice = nil; wake()
    }
    func setSpeed(_ value: Int) {
        let snapped = min(max(Int((Double(value) / Double(Self.speedStep)).rounded()) * Self.speedStep, 20), 100)
        guard snapped != speed else { return }
        speed = snapped; wake()
    }
    func resetCar() {
        guard !physical else { return }
        touchDirs = []; controllerDirs = []
        pendingAction = "reset"; wake()
    }
    func retry() { wake() }
}
