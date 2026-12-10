import SwiftUI

struct SettingsView: View {
    let initial: AppConfig
    let isFirstRun: Bool
    let onSave: @MainActor (AppConfig) async -> Void

    @Environment(\.dismiss) private var dismiss
    @State private var draft = AppConfig()
    @State private var loaded = false
    @State private var box3Test: TestState = .idle
    @State private var ntfyTest: TestState = .idle
    @State private var bridgeTest: TestState = .idle
    @State private var showTopic = false
    @State private var showPassword = false
    @State private var showRemoteKey = false
    @State private var motorPort = "50000"
    @State private var saving = false
    @State private var validationError: String?

    enum TestState: Equatable {
        case idle, running
        case done(ConnectionTestResult)
    }

    var body: some View {
        NavigationStack {
            Form {
                if let validationError { NoticeView(text: validationError) }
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
                        secretEntry("web password", text: $draft.box3Password, visible: $showPassword)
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
                    Toggle("Drive physical L298N robot", isOn: $draft.physicalRemote)
                    if draft.physicalRemote {
                        LabeledContent("Motor-control port") {
                            TextField("50000", text: $motorPort)
                                .keyboardType(.numberPad)
                                .multilineTextAlignment(.trailing)
                        }
                    } else {
                        LabeledContent("Address") {
                            TextField("192.168.1.20:8765", text: $draft.bridgeHost)
                                .keyboardType(.URL)
                                .textInputAutocapitalization(.never)
                                .autocorrectionDisabled()
                                .multilineTextAlignment(.trailing)
                        }
                        LabeledContent("Remote key") {
                            secretEntry("remote key", text: $draft.remoteKey, visible: $showRemoteKey)
                        }
                    }
                    testRow(label: draft.physicalRemote ? "Test motor connection (stops motors)" : "Test bridge connection", state: bridgeTest) {
                        bridgeTest = .running
                        guard !draft.physicalRemote || AppConfig.motorPort(from: motorPort) != nil else {
                            bridgeTest = .done(ConnectionTestResult(ok: false, text: "Enter a motor-control port from 1 to 65535."))
                            return
                        }
                        let client = draft.physicalRemote
                            ? LiveBridgeClient(box3Host: draft.box3Host, password: draft.box3Password,
                                               port: AppConfig.motorPort(from: motorPort) ?? 50000)
                            : LiveBridgeClient(host: draft.bridgeHost)
                        bridgeTest = .done(await client.testConnection(key: draft.remoteKey.trimmed))
                    }
                    .disabled(draft.physicalRemote ? draft.box3Host.trimmed.isEmpty : draft.bridgeHost.trimmed.isEmpty)
                } header: {
                    Text("Remote control")
                } footer: {
                    Text(draft.physicalRemote
                         ? "Uses the BOX-3 address and web password above. No PC bridge is needed. Following starts only when you select Auto: follow."
                         : "Start simulation/bridge.py on the computer; it prints the bridge address and remote key.")
                }

                Section {
                    Text("Test buttons always use the network, even with Demo data on.")
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                }
            }
            .disabled(saving)
            .navigationTitle("Settings")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                if !isFirstRun {
                    ToolbarItem(placement: .cancellationAction) {
                        Button("Cancel") { dismiss() }.disabled(saving)
                    }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(saving ? "Saving…" : isFirstRun ? "Start" : "Save") {
                        validationError = nil
                        if !draft.demoMode && AppConfig.lanBaseURL(draft.box3Host) == nil {
                            validationError = "Enter a valid BOX-3 address. Use HTTP only for local-network devices."
                        } else if draft.physicalRemote && AppConfig.motorPort(from: motorPort) == nil {
                            validationError = "Enter a motor-control port from 1 to 65535."
                        } else if !draft.bridgeHost.trimmed.isEmpty && AppConfig.lanBaseURL(draft.bridgeHost) == nil {
                            validationError = "Enter a valid simulation bridge address."
                        } else {
                            draft.motorPort = AppConfig.motorPort(from: motorPort) ?? draft.motorPort
                            saving = true
                            let config = draft
                            Task { await onSave(config); saving = false; dismiss() }
                        }
                    }
                    .disabled(!draft.isUsable || saving)
                }
            }
            .onAppear {
                if !loaded { draft = initial; motorPort = String(initial.motorPort); loaded = true }
            }
            .interactiveDismissDisabled(isFirstRun || saving)
        }
    }

    private func secretEntry(_ placeholder: String, text: Binding<String>, visible: Binding<Bool>) -> some View {
        HStack {
            Group {
                if visible.wrappedValue { TextField(placeholder, text: text) }
                else { SecureField(placeholder, text: text) }
            }
            .textInputAutocapitalization(.never).autocorrectionDisabled()
            .multilineTextAlignment(.trailing)
            Button { visible.wrappedValue.toggle() } label: {
                Image(systemName: visible.wrappedValue ? "eye.slash" : "eye")
            }
            .buttonStyle(.borderless)
            .accessibilityLabel("\(visible.wrappedValue ? "Hide" : "Show") \(placeholder)")
        }
    }

    private func testRow(label: String = "Test connection", state: TestState, run: @escaping @MainActor () async -> Void) -> some View {
        HStack(alignment: .firstTextBaseline) {
            Button(label) { Task { await run() } }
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
