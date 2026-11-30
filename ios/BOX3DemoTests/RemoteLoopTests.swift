import Foundation
import Testing
@testable import BOX3Demo

/// Records every command and answers like the bridge with a simulation page open.
actor RecordingBridge: BridgeService {
    private(set) var commands: [RemoteCommand] = []
    var drive = "remote"
    var age: Double? = 0.1
    var failure: ServiceError?

    func send(_ command: RemoteCommand) async throws(ServiceError) -> RemoteResponse {
        commands.append(command)
        if let failure { throw failure }
        return RemoteResponse(telemetry: RemoteTelemetry(drive: drive, state: drive == "remote" ? "REMOTE" : "FOLLOW"),
                              ageSeconds: age)
    }

    func setFailure(_ f: ServiceError?) { failure = f }
    func setDrive(_ d: String) { drive = d }
    func setAge(_ a: Double?) { age = a }
    var count: Int { commands.count }
    var last: RemoteCommand? { commands.last }
}

@MainActor
private func waitUntil(timeout: Duration = .seconds(2), _ condition: () async -> Bool) async -> Bool {
    let deadline = ContinuousClock.now.advanced(by: timeout)
    while ContinuousClock.now < deadline {
        if await condition() { return true }
        try? await Task.sleep(for: .milliseconds(5))
    }
    return false
}

@Suite("Remote command loop", .serialized)
@MainActor
struct RemoteLoopTests {
    let bridge = RecordingBridge()

    private func model() -> RemoteViewModel {
        RemoteViewModel(service: bridge, key: "4821", interval: .milliseconds(20), retryInterval: .seconds(30))
    }

    @Test func sendsHeldDirectionsRepeatedly() async throws {
        let vm = model()
        let loop = Task { await vm.run() }
        #expect(await waitUntil { vm.canDrive })
        vm.press(.up)
        vm.press(.left)
        #expect(await waitUntil { await bridge.last?.dirs == [.up, .left] })
        let n = await bridge.count
        #expect(await waitUntil { await bridge.count >= n + 3 })
        #expect(await bridge.last?.dirs == [.up, .left])
        #expect(await bridge.last?.key == "4821")
        loop.cancel()
        await loop.value
    }

    @Test func backgroundingSendsOneStopAndStopsTheTimer() async throws {
        let vm = model()
        let loop = Task { await vm.run() }
        #expect(await waitUntil { vm.canDrive })
        vm.press(.up)
        #expect(await waitUntil { await bridge.last?.dirs == [.up] })

        // The app going to the background (or the tab disappearing) cancels the loop's task.
        loop.cancel()
        await loop.value

        #expect(!vm.isRunning)
        #expect(vm.heldDirs.isEmpty)
        let last = try #require(await bridge.last)
        #expect(last.dirs.isEmpty)
        let n = await bridge.count
        try await Task.sleep(for: .milliseconds(150))
        #expect(await bridge.count == n, "no commands after the loop stopped")

        // Presses after the loop stopped do nothing.
        vm.press(.up)
        try await Task.sleep(for: .milliseconds(50))
        #expect(await bridge.count == n)
        #expect(vm.heldDirs.isEmpty)
    }

    @Test func failedRequestStopsTheCarAndPausesTheTimer() async throws {
        let vm = model()
        let loop = Task { await vm.run() }
        #expect(await waitUntil { vm.canDrive })
        vm.press(.up)
        #expect(await waitUntil { await bridge.last?.dirs == [.up] })

        await bridge.setFailure(.transport("The network connection was lost."))
        #expect(await waitUntil { vm.isHalted })
        #expect(await waitUntil { await bridge.last?.dirs == [] })
        #expect(vm.heldDirs.isEmpty)
        #expect(vm.problem == .transport("The network connection was lost."))
        let n = await bridge.count
        try await Task.sleep(for: .milliseconds(150))
        #expect(await bridge.count == n, "the 100 ms timer is paused after a failure")

        // Retry brings it back; directions must be pressed again.
        await bridge.setFailure(nil)
        vm.retry()
        #expect(await waitUntil { !vm.isHalted })
        #expect(vm.problem == nil)
        #expect(await waitUntil { await bridge.count > n + 2 })
        #expect(await bridge.last?.dirs == [])

        loop.cancel()
        await loop.value
    }

    @Test func wrongKeyShowsClearly() async {
        await bridge.setFailure(.wrongKey)
        let vm = model()
        let loop = Task { await vm.run() }
        #expect(await waitUntil { vm.problem == .wrongKey })
        #expect(vm.isHalted)
        #expect(vm.problem?.message.contains("403") == true)
        loop.cancel()
        await loop.value
    }

    @Test func noDirectionsUnlessDriveIsRemote() async throws {
        await bridge.setDrive("auto")
        let vm = model()
        let loop = Task { await vm.run() }
        #expect(await waitUntil { vm.simReady })
        #expect(!vm.canDrive)
        vm.press(.up)
        try await Task.sleep(for: .milliseconds(80))
        #expect(await bridge.commands.allSatisfy { $0.dirs.isEmpty })
        loop.cancel()
        await loop.value
    }

    @Test func staleTelemetryBlocksDriving() async throws {
        await bridge.setAge(nil)
        let vm = model()
        let loop = Task { await vm.run() }
        #expect(await waitUntil { vm.response != nil })
        #expect(!vm.simReady)
        vm.press(.up)
        await bridge.setAge(2.0)
        try await Task.sleep(for: .milliseconds(80))
        #expect(!vm.simReady)
        #expect(await bridge.commands.allSatisfy { $0.dirs.isEmpty })
        loop.cancel()
        await loop.value
    }

    @Test func oneShotFieldsAreSentOnce() async throws {
        let vm = model()
        let loop = Task { await vm.run() }
        #expect(await waitUntil { vm.simReady })
        vm.setDrive(.auto)
        vm.resetCar()
        #expect(await waitUntil { await bridge.commands.contains { $0.drive == .auto } })
        #expect(await waitUntil { await bridge.commands.contains { $0.action == "reset" } })
        let n = await bridge.count
        #expect(await waitUntil { await bridge.count >= n + 3 })
        let after = await bridge.commands.suffix(2)
        #expect(after.allSatisfy { $0.drive == nil && $0.action == nil })
        loop.cancel()
        await loop.value
    }

    @Test func speedIsClampedAndStepped() {
        let vm = model()
        vm.setSpeed(5)
        #expect(vm.speed == 20)
        vm.setSpeed(87)
        #expect(vm.speed == 90)
        vm.setSpeed(250)
        #expect(vm.speed == 100)
    }
}
