import SwiftUI

struct RemoteView: View {
    let model: RemoteViewModel
    let runKey: RunKey
    @State private var controller = GameControllerInput()
    @State private var speed: Double = 60
    @State private var knownDistance = "1.5"
    @State private var inputGeneration = 0

    private var physical: Bool { model.physical }
    private var measuredDistance: Double? {
        guard let distance = Double(knownDistance.replacingOccurrences(of: ",", with: ".")),
              distance.isFinite, (0.25...5).contains(distance) else { return nil }
        return distance
    }
    var body: some View {
        ScrollView {
            VStack(spacing: 14) {
                connectionCard
                if physical { calibrationCard }
                Card {
                    VStack(spacing: 14) {
                        DPad(model: model).padding(.vertical, 4)
                        Text("Hold an arrow to drive. You can hold forward and a turn together.")
                            .font(.subheadline).foregroundStyle(.secondary)
                        speedRow
                        Text("Gamepad: D-pad or left stick · B stops · L1/R1 changes speed")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                }
                telemetryCard
            }
            .padding()
        }
        .scrollDisabled(!model.heldDirs.isEmpty)
        .background(Color(.systemGroupedBackground))
        .navigationTitle("Remote")
        .sensoryFeedback(.impact(weight: .light, intensity: 0.8), trigger: model.presses)
        .task(id: runKey) {
            inputGeneration += 1
            let token = inputGeneration
            guard runKey.active else { controller.stop(); return }
            controller.start(onStop: { [model] in model.stop() },
                             onSpeed: { [model] step in model.setSpeed(model.speed + step) }) {
                [model] dirs in model.setControllerDirs(dirs)
            }
            await model.run()
            if token == inputGeneration { controller.stop() }
        }
        .onAppear { speed = Double(model.speed) }
        .onChange(of: model.speed) { _, value in speed = Double(value) }
    }

    private var connectionCard: some View {
        Card {
            VStack(alignment: .leading, spacing: 12) {
                HStack {
                    Text(physical ? "L298N robot remote" : "Simulation remote").font(.headline)
                    Spacer()
                    DemoBadge()
                }
                Text(physical
                     ? "Auto estimates distance from the camera's detected box size, stopping around 0.5 m and resuming beyond 0.6 m. Calibrate below for your camera and subject. Keep this screen open; STOP, leaving Remote, or losing the connection ends following."
                     : "Controls the browser simulation through bridge.py. Physical robot tracking is configured separately.")
                    .font(.subheadline).foregroundStyle(.secondary)
                HStack {
                    Button("Auto: follow") { model.setDrive(.auto) }
                        .buttonStyle(.borderedProminent)
                        .tint(model.drive == .auto ? Palette.accent : .gray)
                        .disabled(!model.simReady || model.isHalted || model.telemetry?.state == "stopping" || (physical && model.drive == .preview))
                    Button("Remote control") { model.setDrive(.remote) }
                        .buttonStyle(.borderedProminent)
                        .tint(model.drive == .remote ? Palette.accent : .gray)
                        .disabled(!model.simReady || model.isHalted)
                }
                Text(statusText).font(.title3.bold())
                    .foregroundStyle(model.isHalted ? Palette.bad : Palette.color(for: model.telemetry?.state))
                if !model.simReady {
                    Text(physical ? "Check the BOX-3 address and web password in Settings." : "Open the simulation page on the computer. Directions require telemetry newer than 1.5 s.")
                        .font(.subheadline).foregroundStyle(.secondary)
                } else if model.drive == .preview {
                    Text("Preview keeps the motors off. Calibrate or press STOP, then select Auto: follow.")
                        .font(.subheadline).foregroundStyle(.secondary)
                } else if !model.canDrive {
                    Text(physical && model.drive == .auto
                         ? "Auto-follow is active. STOP ends following; select Remote control to drive manually."
                         : "Select Remote control to drive.")
                        .font(.subheadline).foregroundStyle(.secondary)
                }
                if let problem = model.problem { NoticeView(text: problem.message) }
                if let notice = model.notice { Text(notice).foregroundStyle(Palette.ok) }
                if model.isHalted { Button("Retry") { model.retry() }.buttonStyle(.bordered) }
            }
        }
    }
    private var statusText: String {
        guard let state = model.telemetry?.state else {
            return model.isHalted ? "Connection lost" : physical ? "Waiting for BOX-3" : "Waiting for simulation"
        }
        guard physical else { return state }
        switch state {
        case "DRIVING": return "Manual driving"
        case "STOP", "off": return "Stopped"
        case "checking", "acquiring": return "Confirming person"
        case "no_person": return "Looking for a person"
        case "camera_error": return "Camera unavailable · stopped"
        case "range_error": return "Camera estimate outside range · stopped"
        case "box_clipped": return "Center the person in the camera · stopped"
        case "preview": return "Camera preview · motors off"
        case "stale": return "Waiting for fresh sensor readings"
        case "hold": return "Holding distance"
        case "stopping": return "Stopping following"
        case "link_timeout": return "Connection lost · following stopped"
        default: return state
        }
    }
    private var calibrationCard: some View {
        let camera = model.simReady ? model.response?.follow : nil
        return Card {
            VStack(alignment: .leading, spacing: 12) {
                Text("Camera calibration").font(.headline)
                Text("Distance is approximate and depends on body size and pose. Start Preview with the motors off, stand at a measured distance, and keep the whole detection box inside the image.")
                    .font(.subheadline).foregroundStyle(.secondary)
                Text(camera?.label.map { "\($0) · \(camera?.calibrated == true ? "calibrated" : "default size estimate")" }
                     ?? "Waiting for a person, face or human box")
                if model.drive == .preview {
                    Text(camera?.ready == true ? "Box fully visible · ready to calibrate"
                         : "Center yourself and step back until the detected box is fully visible.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                VStack(alignment: .leading) {
                    Text("Known distance (m)").font(.subheadline)
                    TextField("1.5", text: $knownDistance)
                        .keyboardType(.decimalPad).textFieldStyle(.roundedBorder)
                        .accessibilityLabel("Known distance in metres")
                    if !knownDistance.isEmpty && measuredDistance == nil {
                        Text("Enter a distance from 0.25 to 5 m.").font(.footnote).foregroundStyle(Palette.bad)
                    }
                }
                Button("Preview (motors off)") { model.setDrive(.preview) }
                    .buttonStyle(.bordered)
                    .disabled(!model.simReady || model.isHalted || model.drive != .remote || model.telemetry?.state == "stopping")
                Button("Calibrate detected box") {
                    if let distance = measuredDistance { model.calibrate(distance: distance) }
                }
                .buttonStyle(.borderedProminent)
                .disabled(!model.simReady || model.isHalted || model.drive != .preview || camera?.ready != true || measuredDistance == nil)
                Text("Use 0.25–5 m; stand farther back if the full body does not fit. Calibration is saved per label on the BOX-3. It stops Preview and never starts following.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
        }
    }
    private var speedRow: some View {
        VStack(alignment: .leading) {
            Text("\(physical ? "Manual speed level" : "Speed") \(Int(speed))%")
                .font(.subheadline.bold())
            Slider(value: $speed, in: 20...100, step: Double(RemoteViewModel.speedStep))
                .onChange(of: speed) { _, value in model.setSpeed(Int(value)) }
                .disabled(physical && model.drive != .remote)
                .accessibilityLabel(physical ? "Manual speed level" : "Speed")
                .accessibilityValue("\(Int(speed)) percent")
        }
    }
    private var telemetryCard: some View {
        let t = model.telemetry
        return Card {
            VStack(alignment: .leading, spacing: 12) {
                Text("Telemetry").font(.headline)
                Text("\(physical ? "Camera estimate" : "Person")  \(number(t?.dist, suffix: " m"))")
                PWMBar(label: "L", value: t?.pwmL, color: Palette.wheelLeft)
                PWMBar(label: "R", value: t?.pwmR, color: Palette.wheelRight)
                Text("v  \(number(t?.v, suffix: " m/s"))    ω  \(number(t?.w, suffix: " rad/s"))")
                    .font(.footnote.monospacedDigit()).foregroundStyle(.secondary)
                Text("Command  \(t?.cmd ?? "—")").font(.footnote)
                if !physical {
                    Button("Reset car") { model.resetCar() }
                        .buttonStyle(.bordered).disabled(!model.simReady)
                }
            }
        }
    }
    private func number(_ value: Double?, suffix: String) -> String {
        value.map { String(format: "%.2f", $0) + suffix } ?? "—"
    }
}

func signed(_ v: Double, _ digits: Int = 0) -> String {
    (v >= 0 ? "+" : "−") + String(format: "%.\(digits)f", abs(v))
}

private struct PWMBar: View {
    let label: String
    let value: Double?
    let color: Color
    var body: some View {
        HStack(spacing: 8) {
            Text(label).font(.subheadline.bold()).frame(width: 16)
            GeometryReader { geo in
                let half = geo.size.width / 2
                let pct = max(-100, min(100, value ?? 0)) / 100
                ZStack(alignment: .leading) {
                    Capsule().fill(Palette.grid)
                    Capsule().fill(color).frame(width: abs(pct) * half)
                        .offset(x: pct >= 0 ? half : half + pct * half)
                    Rectangle().fill(Palette.muted).frame(width: 1).offset(x: half)
                }
                .animation(.linear(duration: 0.1), value: value)
            }
            .frame(height: 10)
            Text(value.map { signed($0) + "%" } ?? "—")
                .font(.footnote.monospacedDigit()).frame(width: 56, alignment: .trailing)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(label == "L" ? "Left wheel" : "Right wheel")
        .accessibilityValue(value.map { "\(Int($0)) percent" } ?? "Unavailable")
    }
}

/// Up / left / stop / right / down. Each arrow tracks its own finger, so forward
/// and a turn can be held at the same time.
private struct DPad: View {
    let model: RemoteViewModel
    @ScaledMetric(relativeTo: .largeTitle) private var size: CGFloat = 80

    var body: some View {
        let s = min(size, 104)
        Grid(horizontalSpacing: 10, verticalSpacing: 10) {
            GridRow {
                Color.clear.frame(width: s, height: s)
                PadButton(dir: .up, symbol: "arrowtriangle.up.fill", label: "Forward", model: model, size: s)
                Color.clear.frame(width: s, height: s)
            }
            GridRow {
                PadButton(dir: .left, symbol: "arrowtriangle.left.fill", label: "Turn left", model: model, size: s)
                Button {
                    model.stop()
                } label: {
                    Text("STOP")
                        .font(.system(size: s * 0.2, weight: .bold))
                        .frame(width: s, height: s)
                        .background(Color(.secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 18))
                        .overlay(RoundedRectangle(cornerRadius: 18).strokeBorder(Color(.separator)))
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Stop")
                .accessibilityHint("Stops manual driving and automatic following")
                PadButton(dir: .right, symbol: "arrowtriangle.right.fill", label: "Turn right", model: model, size: s)
            }
            GridRow {
                Color.clear.frame(width: s, height: s)
                PadButton(dir: .down, symbol: "arrowtriangle.down.fill", label: "Reverse", model: model, size: s)
                Color.clear.frame(width: s, height: s)
            }
        }
        .accessibilityElement(children: .contain)
        .accessibilityLabel("Remote control pad")
    }
}

private struct PadButton: View {
    let dir: Direction
    let symbol: String
    let label: String
    let model: RemoteViewModel
    let size: CGFloat
    @State private var touching = false

    private var held: Bool { model.heldDirs.contains(dir) }

    var body: some View {
        Image(systemName: symbol)
            .font(.system(size: size * 0.36))
            .foregroundStyle(held ? Color.white : Color.primary)
            .frame(width: size, height: size)
            .background(held ? Palette.accent : Color(.secondarySystemGroupedBackground),
                        in: RoundedRectangle(cornerRadius: 18))
            .overlay(RoundedRectangle(cornerRadius: 18).strokeBorder(held ? Palette.accent : Color(.separator)))
            .contentShape(RoundedRectangle(cornerRadius: 18))
            .opacity(model.canDrive ? 1 : 0.35)
            .simultaneousGesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .local)
                    .onChanged { _ in
                        guard !touching else { return }
                        touching = true
                        model.press(dir)
                    }
                    .onEnded { _ in
                        touching = false
                        model.release(dir)
                    }
            )
            .onChange(of: model.canDrive) { _, can in
                if !can { touching = false }
            }
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(label)
            .accessibilityValue(held ? "held" : "not held")
            .accessibilityAddTraits(.isButton)
            .accessibilityHint(model.canDrive ? "Double-tap to hold, double-tap again to release" : "Switch to Remote control first")
            // VoiceOver cannot hold a finger down, so activation latches the direction.
            .accessibilityAction {
                if held { model.release(dir) } else { model.press(dir) }
            }
    }
}
