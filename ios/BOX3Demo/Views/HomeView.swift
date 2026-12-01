import SwiftUI

struct HomeView: View {
    let model: HomeViewModel
    let runKey: RunKey

    var body: some View {
        ScrollView {
            // Ticks every second so "arrived 2 min ago" and reading ages move between polls.
            TimelineView(.periodic(from: .now, by: 1)) { context in
                VStack(spacing: 14) {
                    DemoBadge()
                    if let error = model.error {
                        NoticeView(text: error.message,
                                   systemImage: error == .unauthorized ? "lock.fill" : "wifi.exclamationmark")
                    }
                    PresenceCard(model: model, now: context.date)
                    sensorTiles(now: context.date)
                    if let light = model.status?.light {
                        LightCard(model: model, isOn: light.on)
                    }
                    EventsCard(model: model, now: context.date)
                    if let fetchedAt = model.fetchedAt {
                        Text("Updated \(Ago.text(context.date.timeIntervalSince(fetchedAt))) ago · every 3 s")
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                    }
                }
                .padding()
            }
        }
        .background(Color(.systemGroupedBackground))
        .navigationTitle("BOX-3")
        .refreshable { await model.refresh() }
        .sensoryFeedback(.impact(weight: .light), trigger: model.lightSwitches)
        .task(id: runKey) {
            guard runKey.active else { return }
            await model.run()
        }
    }

    @ViewBuilder
    private func sensorTiles(now: Date) -> some View {
        let sensors = model.status?.sensors
        ViewThatFits(in: .horizontal) {
            HStack(spacing: 14) {
                temperatureTile(sensors?.temperature, now: now)
                humidityTile(sensors?.humidity, now: now)
            }
            VStack(spacing: 14) {
                temperatureTile(sensors?.temperature, now: now)
                humidityTile(sensors?.humidity, now: now)
            }
        }
    }

    private func temperatureTile(_ r: SensorReading?, now: Date) -> some View {
        let f = r.map { $0.value * 9 / 5 + 32 }
        return SensorTile(
            title: "Temperature", systemImage: "thermometer.medium",
            value: r.map { String(format: "%.1f °C", $0.value) },
            secondary: f.map { String(format: "%.1f °F", $0) },
            age: model.elapsed(r?.ageSeconds, now: now),
            spokenValue: r.map { String(format: "%.1f degrees Celsius, %.1f Fahrenheit", $0.value, f ?? 0) }
        )
    }

    private func humidityTile(_ r: SensorReading?, now: Date) -> some View {
        SensorTile(
            title: "Humidity", systemImage: "humidity",
            value: r.map { String(format: "%.0f %%", $0.value) },
            secondary: "relative",
            age: model.elapsed(r?.ageSeconds, now: now),
            spokenValue: r.map { String(format: "%.0f percent relative humidity", $0.value) }
        )
    }
}

/// The light on the BOX-3's GPIO38, shown only when the firmware has one.
private struct LightCard: View {
    let model: HomeViewModel
    let isOn: Bool

    var body: some View {
        Card {
            VStack(alignment: .leading, spacing: 8) {
                HStack(spacing: 14) {
                    Image(systemName: isOn ? "lightbulb.max.fill" : "lightbulb")
                        .font(.system(size: 30))
                        .foregroundStyle(isOn ? Color.yellow : .secondary)
                        .frame(width: 40)
                        .accessibilityHidden(true)
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Light")
                            .font(.headline)
                        Text(isOn ? "On" : "Off")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                    if model.isSwitchingLight {
                        ProgressView()
                    }
                    Toggle("Light", isOn: Binding(
                        get: { isOn },
                        set: { on in Task { await model.setLight(on: on) } }
                    ))
                    .labelsHidden()
                    .disabled(model.isSwitchingLight)
                    .accessibilityLabel("Light")
                }
                if let error = model.lightError {
                    Text(error.message)
                        .font(.footnote)
                        .foregroundStyle(Palette.bad)
                }
            }
        }
    }
}

private struct PresenceCard: View {
    let model: HomeViewModel
    let now: Date

    private var presence: Presence? { model.status?.presence }

    var body: some View {
        let present = presence?.present
        let tint: Color = present == true ? Palette.ok : present == false ? Palette.muted : Palette.warn
        VStack(alignment: .leading, spacing: 12) {
            HStack(alignment: .top) {
                Image(systemName: present == true ? "person.fill.checkmark" : present == false ? "person.slash" : "questionmark.circle")
                    .font(.system(size: 40, weight: .semibold))
                    .foregroundStyle(tint)
                    .accessibilityHidden(true)
                Spacer()
                if let presence {
                    CameraChip(state: presence.cameraState, text: presence.camera ?? "unknown")
                }
            }
            Text(present == true ? "Someone is here" : present == false ? "Nobody here" : "Unknown")
                .font(.largeTitle.bold())
                .foregroundStyle(present == nil ? .secondary : .primary)
            if let detail {
                Text(detail)
                    .font(.title3)
                    .foregroundStyle(.secondary)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(20)
        .background(tint.opacity(0.14), in: RoundedRectangle(cornerRadius: 20))
        .overlay(RoundedRectangle(cornerRadius: 20).strokeBorder(tint.opacity(0.35)))
        .accessibilityElement(children: .combine)
    }

    private var detail: String? {
        guard let presence else { return model.isLoading ? "Checking…" : nil }
        switch presence.present {
        case true?:
            if let a = model.elapsed(presence.arrivedSeconds, now: now) { return "Arrived \(Ago.text(a)) ago" }
            return "Arrived just now"
        case false?:
            if let l = model.elapsed(presence.lastLeftSeconds, now: now) { return "Left \(Ago.text(l)) ago" }
            return "No one seen since start-up"
        case nil:
            return "Waiting for the first camera check"
        }
    }
}

private struct CameraChip: View {
    let state: CameraState
    let text: String

    var body: some View {
        Label(text, systemImage: "camera.fill")
            .font(.caption.weight(.semibold))
            .padding(.horizontal, 10)
            .padding(.vertical, 5)
            .foregroundStyle(Palette.color(for: state))
            .background(Palette.color(for: state).opacity(0.15), in: Capsule())
            .accessibilityLabel("Camera: \(text)")
    }
}

private struct SensorTile: View {
    let title: String
    let systemImage: String
    let value: String?
    let secondary: String?
    let age: Double?
    let spokenValue: String?

    private var isStale: Bool { (age ?? .infinity) > SensorReading.staleAfterSeconds }

    var body: some View {
        Card {
            VStack(alignment: .leading, spacing: 6) {
                Label(title, systemImage: systemImage)
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(.secondary)
                Text(value ?? "—")
                    .font(.title.bold().monospacedDigit())
                    .foregroundStyle(isStale ? .secondary : .primary)
                if value != nil, let secondary {
                    Text(secondary)
                        .font(.subheadline.monospacedDigit())
                        .foregroundStyle(.secondary)
                }
                Text(value == nil ? "No reading" : age.map { "Read \(Ago.text($0)) ago" + (isStale ? " · stale" : "") } ?? "")
                    .font(.caption)
                    .foregroundStyle(isStale ? Palette.warn : .secondary)
            }
        }
        .opacity(value != nil && isStale ? 0.6 : 1)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(title)
        .accessibilityValue(spokenValue.map { v in
            v + (age.map { ", read \(Ago.spoken($0)) ago" } ?? "") + (isStale ? ", stale" : "")
        } ?? "No reading")
    }
}

private struct EventsCard: View {
    let model: HomeViewModel
    let now: Date

    var body: some View {
        Card {
            VStack(alignment: .leading, spacing: 0) {
                Text("Recent activity")
                    .font(.headline)
                    .padding(.bottom, 10)
                let events = model.status?.presence?.events ?? []
                if events.isEmpty {
                    Text("No arrivals or departures yet.")
                        .foregroundStyle(.secondary)
                } else {
                    ForEach(Array(events.enumerated()), id: \.offset) { i, e in
                        TimelineRow(event: e, ago: model.elapsed(e.seconds, now: now) ?? e.seconds,
                                    isLast: i == events.count - 1)
                    }
                }
            }
        }
    }
}

private struct TimelineRow: View {
    let event: PresenceEvent
    let ago: Double
    let isLast: Bool

    var body: some View {
        let arrived = event.event == .arrived
        HStack(alignment: .top, spacing: 12) {
            VStack(spacing: 0) {
                Circle()
                    .fill(arrived ? Palette.ok : Palette.muted)
                    .frame(width: 12, height: 12)
                    .padding(.top, 5)
                if !isLast {
                    Rectangle()
                        .fill(Color(.separator))
                        .frame(width: 2)
                        .frame(maxHeight: .infinity)
                }
            }
            .frame(width: 12)
            VStack(alignment: .leading, spacing: 2) {
                Text(arrived ? "Someone arrived" : "Left")
                    .font(.body.weight(.medium))
                Text("\(Ago.text(ago)) ago · \(Date.now.addingTimeInterval(-ago).formatted(date: .omitted, time: .shortened))")
                    .font(.subheadline.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
            .padding(.bottom, isLast ? 0 : 14)
            Spacer(minLength: 0)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("\(arrived ? "Someone arrived" : "Left") \(Ago.spoken(ago)) ago")
    }
}
