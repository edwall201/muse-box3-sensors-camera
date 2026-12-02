import SwiftUI
import UniformTypeIdentifiers

struct CameraView: View {
    let model: CameraViewModel
    let isActive: Bool

    var body: some View {
        ScrollView {
            VStack(spacing: 14) {
                DemoBadge()
                photo
                if model.isLive {
                    liveStats
                    NoticeView(text: "Presence checks pause on the BOX-3 while Live runs.",
                               systemImage: "info.circle.fill", tint: Palette.accent)
                }
                if let error = model.error {
                    NoticeView(text: error.message)
                }
                controls
                if let saved = model.saveResult {
                    Text(saved)
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                        .task(id: saved) {
                            try? await Task.sleep(for: .seconds(3))
                            model.clearSaveResult()
                        }
                }
                Text("A capture takes 3–4 s over I²C. Live takes one photo after another; it is a slideshow, not video.")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
            .padding()
        }
        .background(Color(.systemGroupedBackground))
        .navigationTitle("Camera")
        .onChange(of: isActive) { _, active in
            if !active { model.stopLive() }
        }
        .onDisappear { model.stopLive() }
    }

    private var photo: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 16)
                .fill(Color(.secondarySystemGroupedBackground))
            if let image = model.image {
                ZoomableImage(image: image)
                    .clipShape(RoundedRectangle(cornerRadius: 16))
                    .accessibilityLabel("Photo from the BOX-3")
                    .accessibilityHint("Pinch to zoom, double-tap to reset")
            } else if !model.isCapturing {
                ContentUnavailableView("No photo yet", systemImage: "camera",
                                       description: Text("Tap Take photo."))
            }
            if model.isCapturing {
                CaptureProgress(started: model.captureStartedAt ?? .now, overImage: model.image != nil)
            }
        }
        .aspectRatio(4 / 3, contentMode: .fit)
        .frame(maxWidth: .infinity)
    }

    private var liveStats: some View {
        HStack {
            Label("LIVE", systemImage: "dot.radiowaves.left.and.right")
                .font(.caption.bold())
                .foregroundStyle(Palette.bad)
            Spacer()
            Text("Frame \(model.liveFrames)")
            Text("·")
            Text(model.secondsPerFrame.map { String(format: "%.1f s/frame", $0) } ?? "— s/frame")
        }
        .font(.subheadline.monospacedDigit())
        .accessibilityElement(children: .combine)
    }

    private var controls: some View {
        VStack(spacing: 10) {
            HStack(spacing: 10) {
                Button {
                    model.takePhoto()
                } label: {
                    Label("Take photo", systemImage: "camera.shutter.button")
                        .frame(maxWidth: .infinity)
                }
                .buttonStyle(.borderedProminent)
                .disabled(model.isCapturing || model.isLive || !isActive)

                Button {
                    model.toggleLive()
                } label: {
                    Label(model.isLive ? "Stop Live" : "Live", systemImage: model.isLive ? "stop.fill" : "play.fill")
                        .frame(maxWidth: .infinity)
                }
                .buttonStyle(.bordered)
                .tint(model.isLive ? Palette.bad : Palette.accent)
                .disabled(!isActive || (model.isCapturing && !model.isLive))
            }
            .controlSize(.large)

            HStack(spacing: 10) {
                Button {
                    Task { await model.saveToPhotos() }
                } label: {
                    Label("Save to Photos", systemImage: "square.and.arrow.down")
                        .frame(maxWidth: .infinity)
                }
                .buttonStyle(.bordered)
                .disabled(model.jpeg == nil)

                if let jpeg = model.jpeg, let image = model.image {
                    ShareLink(item: JPEGPhoto(data: jpeg, date: model.capturedAt ?? .now),
                              preview: SharePreview("BOX-3 photo", image: Image(uiImage: image))) {
                        Label("Share", systemImage: "square.and.arrow.up")
                            .frame(maxWidth: .infinity)
                    }
                    .buttonStyle(.bordered)
                } else {
                    Button {} label: {
                        Label("Share", systemImage: "square.and.arrow.up")
                            .frame(maxWidth: .infinity)
                    }
                    .buttonStyle(.bordered)
                    .disabled(true)
                }
            }
        }
    }
}

private struct CaptureProgress: View {
    let started: Date
    let overImage: Bool

    var body: some View {
        TimelineView(.periodic(from: .now, by: 0.1)) { context in
            let elapsed = String(format: "%.1f s", context.date.timeIntervalSince(started))
            Group {
                if overImage {
                    // Small, so the previous frame stays visible during Live.
                    HStack(spacing: 6) {
                        ProgressView().controlSize(.small)
                        Text(elapsed).font(.caption.monospacedDigit())
                    }
                    .padding(.horizontal, 10)
                    .padding(.vertical, 6)
                    .background(.ultraThinMaterial, in: Capsule())
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottomTrailing)
                    .padding(10)
                } else {
                    VStack(spacing: 8) {
                        ProgressView().controlSize(.large)
                        Text("Capturing… \(elapsed)").font(.subheadline.monospacedDigit())
                    }
                }
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Taking photo")
    }
}

/// A photo with pinch to zoom, drag to pan while zoomed and double-tap to reset.
struct ZoomableImage: View {
    let image: UIImage
    @State private var scale: CGFloat = 1
    @State private var baseScale: CGFloat = 1
    @State private var offset: CGSize = .zero
    @State private var baseOffset: CGSize = .zero

    var body: some View {
        GeometryReader { geo in
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: geo.size.width, height: geo.size.height)
                .scaleEffect(scale)
                .offset(offset)
                .gesture(
                    MagnifyGesture()
                        .onChanged { value in scale = min(max(baseScale * value.magnification, 1), 6) }
                        .onEnded { _ in
                            baseScale = scale
                            if scale <= 1.01 { reset() }
                        }
                )
                // Panning only while zoomed in, so the page still scrolls otherwise.
                .simultaneousGesture(
                    DragGesture()
                        .onChanged { value in
                            offset = CGSize(width: baseOffset.width + value.translation.width,
                                            height: baseOffset.height + value.translation.height)
                        }
                        .onEnded { _ in baseOffset = offset },
                    including: scale > 1 ? .all : .subviews
                )
                .onTapGesture(count: 2) { withAnimation(.snappy) { reset() } }
        }
        .accessibilityAddTraits(.isImage)
    }

    private func reset() {
        scale = 1; baseScale = 1; offset = .zero; baseOffset = .zero
    }
}

/// The photo as a shareable JPEG file.
struct JPEGPhoto: Transferable {
    let data: Data
    let date: Date

    static var transferRepresentation: some TransferRepresentation {
        DataRepresentation(exportedContentType: .jpeg) { $0.data }
            .suggestedFileName { "BOX-3 \($0.date.formatted(.verbatim("\(year: .defaultDigits)-\(month: .twoDigits)-\(day: .twoDigits) \(hour: .twoDigits(clock: .twentyFourHour, hourCycle: .zeroBased)).\(minute: .twoDigits).\(second: .twoDigits)", timeZone: .current, calendar: .current))).jpg" }
    }
}
