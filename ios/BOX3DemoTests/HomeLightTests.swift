import Foundation
import Testing
@testable import BOX3Demo

/// A BOX-3 whose /status can be held back, to race a poll against a switch.
actor ScriptedBOX3: BOX3Service {
    var lightOn = false
    var failLight: ServiceError?
    private var holdStatus = false
    private var waiting: [CheckedContinuation<Void, Never>] = []

    func status() async throws(ServiceError) -> StatusPayload {
        let snapshot = lightOn
        if holdStatus { await withCheckedContinuation { waiting.append($0) } }
        return StatusPayload(presence: Presence(events: []), light: LightStatus(on: snapshot))
    }

    func photo() async throws(ServiceError) -> Data { Data() }

    func setLight(on: Bool) async throws(ServiceError) -> Bool {
        if let failLight { throw failLight }
        lightOn = on
        return on
    }

    func hold() { holdStatus = true }
    func release() { holdStatus = false; waiting.forEach { $0.resume() }; waiting = [] }
    func setFailure(_ e: ServiceError?) { failLight = e }
    var waitingCount: Int { waiting.count }
}

@Suite("Home light switch")
@MainActor
struct HomeLightTests {
    @Test func switchUpdatesTheCardRightAway() async {
        let box = ScriptedBOX3()
        let vm = HomeViewModel(service: box)
        await vm.refresh()
        #expect(vm.status?.light == LightStatus(on: false))
        await vm.setLight(on: true)
        #expect(vm.status?.light == LightStatus(on: true))
        #expect(vm.lightSwitches == 1 && vm.lightError == nil && !vm.isSwitchingLight)
        #expect(await box.lightOn)
    }

    @Test func aPollThatStartedBeforeTheSwitchDoesNotFlickItBack() async throws {
        let box = ScriptedBOX3()
        let vm = HomeViewModel(service: box)
        await vm.refresh()
        // A poll starts while the light is off and is held in flight...
        await box.hold()
        let poll = Task { await vm.refresh() }
        while await box.waitingCount == 0 { try await Task.sleep(for: .milliseconds(2)) }
        // ...the user switches the light on, then the stale poll returns "off".
        await vm.setLight(on: true)
        await box.release()
        await poll.value
        #expect(vm.status?.light == LightStatus(on: true))
        // The next poll reports the device's state again.
        await vm.refresh()
        #expect(vm.status?.light == LightStatus(on: true))
    }

    @Test func failureIsShownAndStateKept() async {
        let box = ScriptedBOX3()
        let vm = HomeViewModel(service: box)
        await vm.refresh()
        await box.setFailure(.unauthorized)
        await vm.setLight(on: true)
        #expect(vm.lightError == .unauthorized)
        #expect(vm.status?.light == LightStatus(on: false))
        #expect(vm.lightSwitches == 0)
    }

    @Test func demoDataHasALight() async throws {
        let demo = MockBOX3Service(captureDelay: .milliseconds(1))
        #expect(try await demo.status().light == LightStatus(on: false))
        #expect(try await demo.setLight(on: true))
        #expect(try await demo.status().light == LightStatus(on: true))
    }
}
