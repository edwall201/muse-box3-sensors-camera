import SwiftUI

struct SettingsView: View {
    let initial: AppConfig
    let isFirstRun: Bool
    let onSave: (AppConfig) -> Void

    @Environment(\.dismiss) private var dismiss
    @State private var draft = AppConfig()
    @State private var loaded = false
    @State private var box3Test: TestState = .idle
    @State private var ntfyTest: TestState = .idle
    @State private var bridgeTest: TestState = .idle
    @State private var showTopic = false

    enum TestState: Equatable {
        case idle, running
        case done(ConnectionTestResult)
    }

    var body: some View {
        NavigationStack {
            Form {
                if isFirstRun {
                    Section {
                        Text("Enter your BOX-3's address to start, or turn on Demo data to try the app without any hardware.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                    }
                }

                Section {
                    Toggle(isOn: $draft.demoMode) {
                        Label("Demo data", systemImage: "theatermasks")
                    }
                } footer: {
                    Text("Every tab shows realistic simulated data and never touches the network, so a demo still works if the Wi-Fi fails.")
                }

                Section {
                    LabeledContent("Address") {
                        TextField("192.168.1.50", text: $draft.box3Host)
                            .keyboardType(.URL)
                            .textInputAutocapitalization(.never)
                            .autocorrectionDisabled()
                            .multilineTextAlignment(.trailing)
                    }
                    LabeledContent("User", value: AppConfig.box3User)
                    LabeledContent("Password") {
                        SecureField("web password", text: $draft.box3Password)
                            .multilineTextAlignment(.trailing)
                    }
                    testRow(state: box3Test) {
                        box3Test = .running
                        let client = LiveBOX3Client(host: draft.box3Host, password: draft.box3Password)
                        box3Test = .done(await client.testConnection())
                    }
                    .disabled(draft.box3Host.trimmed.isEmpty)
                } header: {
                    Text("BOX-3")
                } footer: {
                    Text("The BOX-3's IP address on this Wi-Fi (shown on its screen or your router). The password is stored in the Keychain.")
                }

                Section {
                    LabeledContent("Server") {
                        TextField(AppConfig.defaultNtfyServer, text: $draft.ntfyServer)
                            .keyboardType(.URL)
                            .textInputAutocapitalization(.never)
                            .autocorrectionDisabled()
                            .multilineTextAlignment(.trailing)
                    }
                    LabeledContent("Topic") {
                        HStack {
                            Group {
                                if showTopic {
                                    TextField("topic", text: $draft.ntfyTopic)
                                        .autocorrectionDisabled()
                                } else {
                                    SecureField("topic", text: $draft.ntfyTopic)
                                }
                            }
                            .textInputAutocapitalization(.never)
                            .multilineTextAlignment(.trailing)
                            Button {
                                showTopic.toggle()
                            } label: {
                                Image(systemName: showTopic ? "eye.slash" : "eye")
                            }
                            .buttonStyle(.borderless)
                            .accessibilityLabel(showTopic ? "Hide topic" : "Show topic")
                        }
                    }
                    testRow(state: ntfyTest) {
                        ntfyTest = .running
                        let client = LiveNtfyClient(server: draft.ntfyServer, topic: draft.ntfyTopic)
                        ntfyTest = .done(await client.testConnection())
                    }
                    .disabled(draft.ntfyTopic.trimmed.isEmpty)
                } header: {
                    Text("Alerts (ntfy)")
                } footer: {
                    Text("Use exactly the topic the ntfy app is subscribed to; it is case-sensitive. It works like a password, so it is stored in the Keychain. Phone push stays with the ntfy app; this app shows arrivals while it is open.")
                }

                Section {
                    LabeledContent("Address") {
                        TextField("192.168.1.20:8765", text: $draft.bridgeHost)
                            .keyboardType(.URL)
                            .textInputAutocapitalization(.never)
                            .autocorrectionDisabled()
                            .multilineTextAlignment(.trailing)
                    }
                    LabeledContent("Remote key") {
                        TextField("4 digits", text: $draft.remoteKey)
                            .keyboardType(.numberPad)
                            .multilineTextAlignment(.trailing)
                    }
                    testRow(state: bridgeTest) {
                        bridgeTest = .running
                        let client = LiveBridgeClient(host: draft.bridgeHost)
                        bridgeTest = .done(await client.testConnection(key: draft.remoteKey.trimmed))
                    }
                    .disabled(draft.bridgeHost.trimmed.isEmpty)
                } header: {
                    Text("Simulation bridge")
                } footer: {
                    Text("Start it on the computer with `python simulation/bridge.py --host 0.0.0.0`; it prints the address and key.")
                }

                Section {
                    Text("Test buttons always use the network, even with Demo data on.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }
            }
            .navigationTitle("Settings")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                if !isFirstRun {
                    ToolbarItem(placement: .cancellationAction) {
                        Button("Cancel") { dismiss() }
                    }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(isFirstRun ? "Start" : "Save") {
                        onSave(draft)
                        dismiss()
                    }
                    .disabled(!draft.isUsable)
                }
            }
            .onAppear {
                if !loaded { draft = initial; loaded = true }
            }
            .interactiveDismissDisabled(isFirstRun)
        }
    }

    private func testRow(state: TestState, run: @escaping @MainActor () async -> Void) -> some View {
        HStack(alignment: .firstTextBaseline) {
            Button("Test connection") { Task { await run() } }
                .disabled(state == .running)
            Spacer()
            switch state {
            case .idle:
                EmptyView()
            case .running:
                ProgressView()
            case .done(let result):
                Label(result.text, systemImage: result.ok ? "checkmark.circle.fill" : "xmark.octagon.fill")
                    .font(.footnote)
                    .foregroundStyle(result.ok ? Palette.ok : Palette.bad)
                    .multilineTextAlignment(.trailing)
                    .textSelection(.enabled)
            }
        }
    }
}
