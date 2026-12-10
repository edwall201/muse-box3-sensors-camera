// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.ui

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Visibility
import androidx.compose.material.icons.outlined.VisibilityOff
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.*
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.muse.box3.AppModel
import com.muse.box3.data.*
import kotlinx.coroutines.launch

@OptIn(ExperimentalMaterial3Api::class)
@Composable fun SettingsScreen(model: AppModel, onClose: () -> Unit, required: Boolean) {
    var draft by remember(model.generation) { mutableStateOf(model.config) }
    var motorPortText by remember(model.generation) { mutableStateOf(model.config.motorPort.toString()) }
    var saving by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf(model.settingsError) }
    val scope = rememberCoroutineScope()
    Dialog(onDismissRequest = { if (!required && !saving) onClose() }, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        Scaffold(topBar = { TopAppBar(title = { Text("Settings") }, navigationIcon = {
            if (!required) TextButton(onClick = onClose, enabled = !saving) { Text("Cancel") }
        }, actions = {
            TextButton(enabled = !saving && draft.usable, onClick = {
                saving = true; error = null
                scope.launch {
                    attempt {
                        if (!draft.demo || draft.boxHost.isNotBlank()) baseUrl(draft.boxHost)
                        if (draft.bridgeHost.isNotBlank()) baseUrl(draft.bridgeHost)
                        baseUrl(draft.ntfyServer.ifBlank { "https://ntfy.sh" }, true)
                        val next = if (draft.physicalRemote) draft.copy(motorPort = parseMotorPort(motorPortText)) else draft
                        model.apply(next)
                    }.fold({ onClose() }, { error = it.message ?: "Could not save settings" })
                    saving = false
                }
            }) { Text(if (saving) "Saving…" else "Save") }
        }) }) { padding ->
            Column(Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()).padding(16.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                error?.let { Notice(it) }
                Panel {
                    Text("Welcome to BOX-3", style = MaterialTheme.typography.headlineSmall)
                    Text("Use your BOX-3's web address, or explore every tab with offline demo data.")
                    Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
                        Text("Demo data"); Switch(draft.demo, onCheckedChange = { draft = draft.copy(demo = it) })
                    }
                    Text("Connection tests below always use the network, even in Demo mode.", style = MaterialTheme.typography.bodySmall)
                }
                Panel {
                    Text("BOX-3", style = MaterialTheme.typography.titleLarge)
                    SettingField("BOX-3 address", draft.boxHost, "192.168.1.50") { draft = draft.copy(boxHost = it) }
                    SecretField("Web password", draft.password) { draft = draft.copy(password = it) }
                    Text("Username is box3. Use the password set with >web_password= on the USB console.", style = MaterialTheme.typography.bodySmall)
                    TestButton("Test BOX-3 connection") { Services(draft).testBox() }
                }
                Panel {
                    Text("Arrival alerts", style = MaterialTheme.typography.titleLarge)
                    SettingField("ntfy server", draft.ntfyServer, "https://ntfy.sh") { draft = draft.copy(ntfyServer = it) }
                    SecretField("ntfy topic", draft.topic) { draft = draft.copy(topic = it) }
                    TestButton("Test ntfy connection") { Services(draft).testNtfy() }
                    Text("The topic must match the BOX-3 exactly. Alerts are received while this app is open; use the ntfy app for background delivery.", style = MaterialTheme.typography.bodySmall)
                }
                Panel {
                    Text("Remote control", style = MaterialTheme.typography.titleLarge)
                    Row(verticalAlignment = androidx.compose.ui.Alignment.CenterVertically) {
                        Switch(checked = draft.physicalRemote, onCheckedChange = { draft = draft.copy(physicalRemote = it) })
                        Text("Drive physical L298N robot")
                    }
                    if (draft.physicalRemote) {
                        OutlinedTextField(motorPortText, onValueChange = { motorPortText = it },
                            label = { Text("Motor-control port") }, placeholder = { Text("50000") },
                            singleLine = true, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            modifier = Modifier.fillMaxWidth())
                    } else {
                        SettingField("Bridge address", draft.bridgeHost, "192.168.1.20:8765") { draft = draft.copy(bridgeHost = it) }
                        SecretField("Remote key", draft.remoteKey) { draft = draft.copy(remoteKey = it) }
                    }
                    TestButton(if (draft.physicalRemote) "Test motor connection (stops motors)" else "Test bridge connection") {
                        val next = if (draft.physicalRemote) draft.copy(motorPort = parseMotorPort(motorPortText)) else draft
                        Services(next).testBridge()
                    }
                    Text(if (draft.physicalRemote) "Uses the BOX-3 address and web password above. No PC bridge is needed. Select Auto: follow or Remote control in the Remote tab; following starts only when requested."
                        else "Use the address and key printed by simulation/bridge.py. Open the simulation page on that computer.", style = MaterialTheme.typography.bodySmall)
                }
                Text("Settings are encrypted with Android Keystore. Local devices use HTTP on your trusted network; remote servers require HTTPS.", style = MaterialTheme.typography.bodySmall)
                Spacer(Modifier.height(16.dp))
            }
        }
    }
}

@Composable private fun SettingField(label: String, value: String, example: String, change: (String) -> Unit) {
    OutlinedTextField(value, onValueChange = change, label = { Text(label) }, placeholder = { Text(example) }, singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, autoCorrectEnabled = false), modifier = Modifier.fillMaxWidth())
}
@Composable private fun SecretField(label: String, value: String, change: (String) -> Unit) {
    var show by remember { mutableStateOf(false) }
    OutlinedTextField(value, onValueChange = change, label = { Text(label) }, singleLine = true,
        visualTransformation = if (show) VisualTransformation.None else PasswordVisualTransformation(),
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false), modifier = Modifier.fillMaxWidth(),
        trailingIcon = { IconButton(onClick = { show = !show }) { Icon(if (show) Icons.Outlined.VisibilityOff else Icons.Outlined.Visibility, if (show) "Hide $label" else "Show $label") } })
}
@Composable private fun TestButton(label: String, test: suspend () -> String) {
    var testing by remember { mutableStateOf(false) }
    var result by remember { mutableStateOf<String?>(null) }
    val scope = rememberCoroutineScope()
    OutlinedButton(enabled = !testing, onClick = {
        testing = true
        scope.launch { try { result = attempt { test() }.fold({ it }, { it.message ?: "Connection failed" }) } finally { testing = false } }
    }) { Text(if (testing) "Testing…" else label) }
    result?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
}
