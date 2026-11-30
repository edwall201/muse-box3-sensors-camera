import Foundation
import UserNotifications

/// Posts a banner for a new arrival while the app is open. Local notifications
/// need no entitlement, so they work with a free Personal Team.
protocol ArrivalNotifier: Sendable {
    func requestPermissionOnce() async
    func post(_ message: NtfyMessage) async
}

struct LocalNotifier: ArrivalNotifier {
    private static let askedKey = "askedNotificationPermission"

    func requestPermissionOnce() async {
        guard !UserDefaults.standard.bool(forKey: Self.askedKey) else { return }
        UserDefaults.standard.set(true, forKey: Self.askedKey)
        _ = try? await UNUserNotificationCenter.current().requestAuthorization(options: [.alert, .sound])
    }

    func post(_ message: NtfyMessage) async {
        let content = UNMutableNotificationContent()
        content.title = message.title ?? "BOX-3"
        content.body = message.message
        content.sound = .default
        let request = UNNotificationRequest(identifier: message.id, content: content, trigger: nil)
        try? await UNUserNotificationCenter.current().add(request)
    }
}

/// Shows banners even though the app is in the foreground.
final class ForegroundNotificationDelegate: NSObject, UNUserNotificationCenterDelegate {
    func userNotificationCenter(_ center: UNUserNotificationCenter,
                                willPresent notification: UNNotification) async -> UNNotificationPresentationOptions {
        [.banner, .list, .sound]
    }
}
