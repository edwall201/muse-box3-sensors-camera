import GameController

/// Maps a connected game controller's d-pad or left stick to remote directions.
@MainActor
final class GameControllerInput {
    private var onChange: ((Set<Direction>) -> Void)?
    private var observers: [NSObjectProtocol] = []
    private(set) var controllerName: String?

    func start(onChange: @escaping (Set<Direction>) -> Void) {
        self.onChange = onChange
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
    }

    private func attach() {
        let pad = GCController.controllers().compactMap(\.extendedGamepad).first
        controllerName = pad?.controller?.vendorName
        guard let pad else { onChange?([]); return }
        pad.valueChangedHandler = { [weak self] gamepad, _ in
            let dirs = Self.directions(dpad: gamepad.dpad, stick: gamepad.leftThumbstick)
            MainActor.assumeIsolated { self?.onChange?(dirs) }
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
