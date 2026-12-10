import GameController

/// Maps a connected game controller's d-pad or left stick to remote directions.
@MainActor
final class GameControllerInput {
    private var onChange: ((Set<Direction>) -> Void)?
    private var onStop: (() -> Void)?
    private var onSpeed: ((Int) -> Void)?
    private var observers: [NSObjectProtocol] = []
    private var waitForNeutral = false
    private(set) var controllerName: String?

    func start(onStop: @escaping () -> Void = {}, onSpeed: @escaping (Int) -> Void = { _ in },
               onChange: @escaping (Set<Direction>) -> Void) {
        stop()
        self.onChange = onChange
        self.onStop = onStop
        self.onSpeed = onSpeed
        let center = NotificationCenter.default
        observers = [
            center.addObserver(forName: .GCControllerDidConnect, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.attach() }
            },
            center.addObserver(forName: .GCControllerDidDisconnect, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.attach() }
            },
        ]
        attach()
    }

    func stop() {
        observers.forEach(NotificationCenter.default.removeObserver)
        observers = []
        for c in GCController.controllers() {
            c.extendedGamepad?.valueChangedHandler = nil
        }
        onChange?([])
        onChange = nil
        onStop = nil; onSpeed = nil
    }

    private func attach() {
        onChange?([])
        let pad = GCController.controllers().compactMap(\.extendedGamepad).first
        controllerName = pad?.controller?.vendorName
        guard let pad else { onChange?([]); return }
        waitForNeutral = !Self.directions(dpad: pad.dpad, stick: pad.leftThumbstick).isEmpty
        pad.valueChangedHandler = { [weak self] gamepad, element in
            let dirs = Self.directions(dpad: gamepad.dpad, stick: gamepad.leftThumbstick)
            let stop = element === gamepad.buttonB && gamepad.buttonB.isPressed
            let speedStep = element === gamepad.leftShoulder && gamepad.leftShoulder.isPressed ? -10
                : element === gamepad.rightShoulder && gamepad.rightShoulder.isPressed ? 10 : 0
            MainActor.assumeIsolated {
                if stop {
                    self?.waitForNeutral = true; self?.onStop?(); return
                }
                if self?.waitForNeutral == true {
                    if dirs.isEmpty { self?.waitForNeutral = false }
                    self?.onChange?([]); return
                }
                if speedStep != 0 { self?.onSpeed?(speedStep) }
                self?.onChange?(dirs)
            }
        }
    }

    nonisolated static func directions(dpad: GCControllerDirectionPad,
                                       stick: GCControllerDirectionPad) -> Set<Direction> {
        let x = abs(dpad.xAxis.value) > abs(stick.xAxis.value) ? dpad.xAxis.value : stick.xAxis.value
        let y = abs(dpad.yAxis.value) > abs(stick.yAxis.value) ? dpad.yAxis.value : stick.yAxis.value
        var dirs: Set<Direction> = []
        if y > 0.4 { dirs.insert(.up) }
        if y < -0.4 { dirs.insert(.down) }
        if x < -0.4 { dirs.insert(.left) }
        if x > 0.4 { dirs.insert(.right) }
        return dirs
    }
}
