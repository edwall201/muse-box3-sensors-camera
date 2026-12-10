import SwiftUI

enum AppTab: Hashable {
    case home, camera, alerts, remote
}

struct RootView: View {
    @Environment(AppModel.self) private var model
    @Environment(\.scenePhase) private var scenePhase
    @State private var tab: AppTab = .home
    @State private var showSettings = false

    private var isActive: Bool { scenePhase == .active }

    /// Identity for a loop that should run only while `tab` is on screen and the app is active.
    private func runKey(_ t: AppTab) -> RunKey {
        RunKey(active: isActive && !showSettings && tab == t && model.config.isUsable, generation: model.generation)
    }

    var body: some View {
        TabView(selection: $tab) {
            NavigationStack {
                HomeView(model: model.home, runKey: runKey(.home))
                    .toolbar { settingsButton }
            }
            .tabItem { Label("Home", systemImage: "house") }
            .tag(AppTab.home)

            NavigationStack {
                CameraView(model: model.camera, isActive: runKey(.camera).active)
                    .toolbar { settingsButton }
            }
            .tabItem { Label("Camera", systemImage: "camera") }
            .tag(AppTab.camera)

            NavigationStack {
                AlertsView(model: model.alerts)
                    .toolbar { settingsButton }
            }
            .tabItem { Label("Alerts", systemImage: "bell") }
            .badge(model.alerts.unread)
            .tag(AppTab.alerts)

            NavigationStack {
                RemoteView(model: model.remote, runKey: runKey(.remote))
                    .toolbar { settingsButton }
            }
            .tabItem { Label("Remote", systemImage: "dpad") }
            .tag(AppTab.remote)
        }
        // Alerts follow the ntfy stream whenever the app is in the foreground, on any tab.
        .task(id: RunKey(active: isActive && model.config.isUsable, generation: model.generation)) {
            guard isActive, model.config.isUsable else { return }
            await model.alerts.run()
        }
        .onChange(of: tab, initial: true) { _, t in model.alerts.isTabVisible = t == .alerts }
        .onChange(of: model.generation) { model.alerts.isTabVisible = tab == .alerts }
        .sheet(isPresented: $showSettings) {
            SettingsView(initial: model.config, isFirstRun: false) { await model.apply($0) }
        }
        .fullScreenCover(isPresented: .constant(!model.config.isUsable)) {
            SettingsView(initial: model.config, isFirstRun: true) { await model.apply($0) }
        }
    }

    private var settingsButton: some ToolbarContent {
        ToolbarItem(placement: .topBarTrailing) {
            Button { showSettings = true } label: {
                Image(systemName: "gearshape")
            }
            .accessibilityLabel("Settings")
        }
    }
}

struct RunKey: Hashable {
    var active: Bool
    var generation: Int
}

/// A banner shown at the top of every tab while Demo data is on.
struct DemoBadge: View {
    @Environment(AppModel.self) private var model

    var body: some View {
        if model.services.isDemo {
            Label("Demo data", systemImage: "theatermasks")
                .font(.caption.weight(.semibold))
                .padding(.horizontal, 10)
                .padding(.vertical, 4)
                .background(.orange.opacity(0.18), in: Capsule())
                .foregroundStyle(.orange)
                .accessibilityLabel("Demo data is on")
        }
    }
}
