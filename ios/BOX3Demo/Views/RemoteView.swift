import SwiftUI

struct RemoteView: View {
    let model: RemoteViewModel
    let runKey: RunKey
    @State private var controller = GameControllerInput()
    @State private var speed: Double = 60

    var body: some View {
        ScrollView {
            VStack(spacing: 14) {
                connection
                drivePicker
                statusBar
                DPad(model: model)
                    .padding(.vertical, 4)
                hint
                speedRow
                wheelBars
                Button {
                    model.resetCar()
                } label: {
                    Label("Reset car", systemImage: "arrow.counterclockwise")
                        .frame(maxWidth: .infinity)
                }
                .buttonStyle(.bordered)
                .controlSize(.large)
            }
            .padding()
        }
        .scrollDisabled(!model.heldDirs.isEmpty)
        .background(Color(.systemGroupedBackground))
        .navigationTitle("Remote")
        .sensoryFeedback(.impact(weight: .light, intensity: 0.8), trigger: model.presses)
        .task(id: runKey) {
            guard runKey.active else { return }
            controller.start { [model] dirs in model.setControllerDirs(dirs) }
            await model.run()
            controller.stop()
        }
        .onAppear { speed = Double(model.speed) }
    }

    private var connection: some View {
        HStack(spacing: 8) {
            Circle()
                .fill(model.problem == nil && model.simReady ? Palette.ok : Palette.bad)
                .frame(width: 10, height: 10)
                .accessibilityHidden(true)
            Text(connectionText)
                .font(.subheadline)
                .foregroundStyle(.secondary)
            Spacer()
            if model.isHalted {
                Button("Retry") { model.retry() }
                    .buttonStyle(.bordered)
                    .controlSize(.small)
            }
            DemoBadge()
        }
    }

    private var connectionText: String {
        if let problem = model.problem {
            if case .transport = problem { return "No connection to bridge.py — \(problem.message)" }
            return problem.message
        }
        if model.simReady { return "Connected" + (model.telemetry?.mode.map { " · \($0) mode" } ?? "") }
        if model.response != nil { return "Open the simulation page on the computer" }
        return "Connecting…"
    }

    private var drivePicker: some View {
        Picker("Drive", selection: Binding(
            get: { model.drive ?? .auto },
            set: { model.setDrive($0) }
        )) {
            Text("Auto: follow").tag(DriveMode.auto)
            Text("Remote control").tag(DriveMode.remote)
        }
        .pickerStyle(.segmented)
        .disabled(!model.simReady)
    }

    private var statusBar: some View {
        let t = model.telemetry
        return HStack {
            Text(t?.state.map { "Controller: \($0)" } ?? "—")
                .font(.headline)
                .foregroundStyle(Palette.color(for: t?.state))
            Spacer()
            Text(personText(t))
                .font(.subheadline.monospacedDigit())
                .foregroundStyle(.secondary)
        }
        .padding(12)
        .background(Color(.secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 12))
        .accessibilityElement(children: .combine)
    }

    private func personText(_ t: RemoteTelemetry?) -> String {
        guard let t else { return "" }
        if let d = t.dist { return String(format: "person %.2f m", d) }
        return t.tracked == true ? "person tracked" : "no person in view"
    }

    private var hint: some View {
        let text: String
        if !model.simReady {
            text = ""
        } else if model.canDrive {
            let cmd = model.telemetry?.cmd ?? "stop"
            text = cmd != "stop" ? cmd : "Hold an arrow to drive. Hold ▲ and ◀ together to turn while driving."
        } else {
            text = "Tap Remote control to drive"
        }
        return Text(text)
            .font(.subheadline)
            .foregroundStyle(.secondary)
            .multilineTextAlignment(.center)
            .frame(minHeight: 20)
    }

    private var speedRow: some View {
        HStack(spacing: 12) {
            Text("Speed")
                .foregroundStyle(.secondary)
            Slider(value: $speed, in: 20...100, step: Double(RemoteViewModel.speedStep))
                .onChange(of: speed) { _, v in model.setSpeed(Int(v)) }
                .accessibilityValue("\(Int(speed)) percent")
            Text("\(Int(speed))%")
                .font(.body.monospacedDigit())
                .frame(minWidth: 48, alignment: .trailing)
        }
    }

    private var wheelBars: some View {
        let t = model.telemetry
        let l = t?.pwmL ?? 0, r = t?.pwmR ?? 0
        return VStack(alignment: .leading, spacing: 8) {
            PWMBar(label: "L", value: l, color: Palette.wheelLeft)
            PWMBar(label: "R", value: r, color: Palette.wheelRight)
            Text(String(format: "v = %@ m/s    ω = %@ rad/s", signed(t?.v ?? 0, 2), signed(t?.w ?? 0, 2)))
                .font(.footnote.monospaced())
                .foregroundStyle(.secondary)
                .accessibilityLabel(String(format: "Speed %.2f metres per second, turn rate %.2f radians per second",
                                           t?.v ?? 0, t?.w ?? 0))
        }
        .padding(12)
        .background(Color(.secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 12))
    }
}

func signed(_ v: Double, _ digits: Int = 0) -> String {
    (v >= 0 ? "+" : "−") + String(format: "%.\(digits)f", abs(v))
}

/// A −100…100 % bar centred on zero, as in remote.html.
private struct PWMBar: View {
    let label: String
    let value: Double
    let color: Color

    var body: some View {
        HStack(spacing: 8) {
            Text(label).font(.subheadline.bold()).frame(width: 16)
            GeometryReader { geo in
                let half = geo.size.width / 2
                let pct = max(-100, min(100, value)) / 100
                ZStack(alignment: .leading) {
                    Capsule().fill(Palette.grid)
                    Capsule()
                        .fill(color)
                        .frame(width: abs(pct) * half)
                        .offset(x: pct >= 0 ? half : half + pct * half)
                    Rectangle()
                        .fill(Palette.muted)
                        .frame(width: 1)
                        .offset(x: half)
                }
                .animation(.linear(duration: 0.1), value: value)
            }
            .frame(height: 10)
            Text(signed(value) + "%")
                .font(.footnote.monospacedDigit())
                .frame(width: 56, alignment: .trailing)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(label == "L" ? "Left wheel" : "Right wheel")
        .accessibilityValue("\(Int(value)) percent")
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
                    Image(systemName: "stop.fill")
                        .font(.system(size: s * 0.3))
                        .frame(width: s, height: s)
                        .background(Color(.secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 18))
                        .overlay(RoundedRectangle(cornerRadius: 18).strokeBorder(Color(.separator)))
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Stop")
                .accessibilityHint("Releases every direction")
                PadButton(dir: .right, symbol: "arrowtriangle.right.fill", label: "Turn right", model: model, size: s)
            }
            GridRow {
                Color.clear.frame(width: s, height: s)
                PadButton(dir: .down, symbol: "arrowtriangle.down.fill", label: "Reverse", model: model, size: s)
                Color.clear.frame(width: s, height: s)
            }
        }
        .opacity(model.canDrive ? 1 : 0.35)
        .animation(.easeOut(duration: 0.2), value: model.canDrive)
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
