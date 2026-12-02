import Foundation
import Observation
import Photos
import UIKit

@MainActor
@Observable
final class CameraViewModel {
    private(set) var image: UIImage?
    private(set) var jpeg: Data?
    private(set) var capturedAt: Date?
    private(set) var isCapturing = false
    private(set) var captureStartedAt: Date?
    private(set) var error: ServiceError?
    private(set) var isLive = false
    private(set) var liveFrames = 0
    /// Smoothed time per Live frame.
    private(set) var secondsPerFrame: Double?
    private(set) var saveResult: String?

    private let service: any BOX3Service
    private var liveTask: Task<Void, Never>?

    init(service: any BOX3Service) {
        self.service = service
    }

    func takePhoto() {
        guard !isCapturing, !isLive else { return }
        Task { await capture() }
    }

    func toggleLive() {
        isLive ? stopLive() : startLive()
    }

    func startLive() {
        guard !isLive else { return }
        isLive = true
        liveFrames = 0
        secondsPerFrame = nil
        liveTask = Task { [weak self] in
            var failures = 0
            while let self, self.isLive, !Task.isCancelled {
                let started = Date.now
                if await self.capture() {
                    failures = 0
                    self.liveFrames += 1
                    let dt = Date.now.timeIntervalSince(started)
                    self.secondsPerFrame = self.secondsPerFrame.map { $0 * 0.7 + dt * 0.3 } ?? dt
                } else {
                    failures += 1
                    if failures >= 3 { self.stopLive(); break }
                    try? await Task.sleep(for: .seconds(1))
                }
            }
        }
    }

    /// Called when the tab is left or the app goes to the background.
    func stopLive() {
        isLive = false
        liveTask?.cancel()
        liveTask = nil
    }

    /// One `/photo.jpg`. Only one runs at a time, matching the device.
    @discardableResult
    private func capture() async -> Bool {
        guard !isCapturing else { return false }
        isCapturing = true
        captureStartedAt = .now
        defer { isCapturing = false; captureStartedAt = nil }
        do {
            let data = try await service.photo()
            guard let img = UIImage(data: data) else {
                error = .decoding("the photo could not be decoded")
                return false
            }
            image = img
            jpeg = data
            capturedAt = .now
            error = nil
            return true
        } catch {
            if !Task.isCancelled { self.error = error }
            return false
        }
    }

    func saveToPhotos() async {
        guard let jpeg else { return }
        let status = await PHPhotoLibrary.requestAuthorization(for: .addOnly)
        guard status == .authorized || status == .limited else {
            saveResult = "Allow “Add Photos Only” for BOX-3 in Settings → Privacy → Photos."
            return
        }
        do {
            try await PHPhotoLibrary.shared().performChanges {
                PHAssetCreationRequest.forAsset().addResource(with: .photo, data: jpeg, options: nil)
            }
            saveResult = "Saved to Photos"
        } catch {
            saveResult = "Could not save: \(error.localizedDescription)"
        }
    }

    func clearSaveResult() { saveResult = nil }
}
