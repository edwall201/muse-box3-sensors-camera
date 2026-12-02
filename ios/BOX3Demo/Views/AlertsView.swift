import SwiftUI

struct AlertsView: View {
    let model: AlertsViewModel
    @State private var selected: NtfyMessage?

    var body: some View {
        List {
            Section {
                connectionRow
                if let error = model.historyError {
                    NoticeView(text: error.message)
                        .listRowInsets(EdgeInsets(top: 6, leading: 12, bottom: 6, trailing: 12))
                }
            } footer: {
                Text("Shows arrivals while the app is open. For push notifications when it is closed, subscribe to the same topic in the ntfy app.")
            }

            Section("Last 12 hours") {
                if model.messages.isEmpty {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("No arrivals in the last 12 hours.")
                        if model.historyError == nil {
                            Text("If the ntfy app shows some, the topic in Settings does not match it exactly. Tap the eye in Settings to compare.")
                                .font(.footnote)
                        }
                    }
                    .foregroundStyle(.secondary)
                }
                ForEach(model.messages) { m in
                    Button { selected = m } label: {
                        AlertRow(message: m, thumbnail: model.thumbnails[m.id])
                    }
                    .buttonStyle(.plain)
                    .task { await model.loadThumbnail(for: m) }
                }
            }
        }
        .navigationTitle("Alerts")
        .refreshable { await model.loadHistory() }
        .task { await model.requestNotificationPermission() }
        .sensoryFeedback(.impact(weight: .light), trigger: model.arrivals)
        .fullScreenCover(item: $selected) { m in
            AlertPhotoView(message: m, model: model)
        }
    }

    @ViewBuilder
    private var connectionRow: some View {
        HStack {
            switch model.connection {
            case .connected:
                Label("Listening for arrivals", systemImage: "dot.radiowaves.up.forward")
                    .foregroundStyle(Palette.ok)
            case .connecting:
                Label("Connecting…", systemImage: "antenna.radiowaves.left.and.right")
                    .foregroundStyle(.secondary)
            case .retrying(let s, let reason):
                Label("Reconnecting in \(s) s — \(reason)", systemImage: "arrow.clockwise")
                    .foregroundStyle(Palette.warn)
            case .idle:
                Label("Paused", systemImage: "pause.circle")
                    .foregroundStyle(.secondary)
            }
            Spacer()
            DemoBadge()
        }
        .font(.subheadline)
    }
}

private struct AlertRow: View {
    let message: NtfyMessage
    let thumbnail: AlertsViewModel.Thumbnail?

    var body: some View {
        HStack(spacing: 12) {
            thumb
                .frame(width: 72, height: 54)
                .clipShape(RoundedRectangle(cornerRadius: 8))
            VStack(alignment: .leading, spacing: 3) {
                Text(message.title ?? "BOX-3")
                    .font(.headline)
                Text(message.message)
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
                    .lineLimit(2)
                Text("\(message.date, format: .relative(presentation: .named)) · \(message.date.formatted(date: .omitted, time: .shortened))")
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
            Spacer(minLength: 0)
        }
        .contentShape(Rectangle())
        .accessibilityElement(children: .combine)
        .accessibilityHint(message.attachment == nil ? "" : "Opens the photo")
    }

    @ViewBuilder
    private var thumb: some View {
        ZStack {
            Color(.tertiarySystemFill)
            switch thumbnail {
            case .loaded(let image)?:
                Image(uiImage: image).resizable().scaledToFill()
            case .expired?:
                Image(systemName: "clock.badge.xmark").foregroundStyle(.secondary)
                    .accessibilityLabel("Photo expired")
            case .failed?:
                Image(systemName: "photo.badge.exclamationmark").foregroundStyle(.secondary)
            case .loading?:
                ProgressView()
            case nil:
                Image(systemName: message.attachment == nil ? "bell.fill" : "photo")
                    .foregroundStyle(.secondary)
            }
        }
    }
}

private struct AlertPhotoView: View {
    let message: NtfyMessage
    let model: AlertsViewModel
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            ZStack {
                Color.black.ignoresSafeArea()
                switch model.thumbnails[message.id] {
                case .loaded(let image)?:
                    ZoomableImage(image: image)
                        .accessibilityLabel("Arrival photo")
                case .expired?:
                    unavailable("Photo expired",
                                "ntfy keeps attachments for a few hours. This one is no longer on the server (HTTP 404).")
                case .failed(let reason)?:
                    unavailable("Could not load the photo", reason)
                case .loading?:
                    ProgressView().tint(.white)
                case nil:
                    unavailable("No photo", "The BOX-3 sent this alert without a photo.")
                }
            }
            .navigationTitle(message.date.formatted(date: .abbreviated, time: .shortened))
            .navigationBarTitleDisplayMode(.inline)
            .toolbarBackground(.visible, for: .navigationBar)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
            .safeAreaInset(edge: .bottom) {
                Text(message.message)
                    .font(.callout)
                    .foregroundStyle(.white)
                    .padding()
                    .frame(maxWidth: .infinity)
                    .background(.black.opacity(0.6))
            }
        }
        .task { await model.loadThumbnail(for: message) }
    }

    private func unavailable(_ title: String, _ text: String) -> some View {
        ContentUnavailableView(title, systemImage: "photo", description: Text(text))
            .foregroundStyle(.white)
    }
}
