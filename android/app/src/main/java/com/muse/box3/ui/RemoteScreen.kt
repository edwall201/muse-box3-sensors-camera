// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.ui

import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.*
import androidx.compose.ui.unit.dp
import androidx.compose.ui.text.input.KeyboardType
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.muse.box3.remote.RemoteController
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.util.Locale

@Composable fun RemoteScreen(controller: RemoteController, active: Boolean, physical: Boolean = false) {
    val state by controller.state.collectAsStateWithLifecycle()
    val now = System.nanoTime() / 1_000_000
    val fresh = state.fresh(now)
    val canDrive = active && state.canDrive(now)
    val telemetry = state.reply?.telemetry?.takeIf { fresh }
    var knownDistance by remember(controller) { mutableStateOf("1.5") }
    val measured = knownDistance.toDoubleOrNull()?.takeIf { it.isFinite() && it in .25..5.0 }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
        Panel {
            Text(if (physical) "L298N robot remote" else "Simulation remote", style = MaterialTheme.typography.titleMedium)
            Text(if (physical) "Auto estimates distance from the camera's detected box size, stopping around 0.5 m and resuming beyond 0.6 m. Calibrate below for your camera and subject. Keep this screen open; STOP, leaving Remote, or losing the connection ends following."
                else "Controls the browser simulation through bridge.py. Physical robot tracking is configured separately.", style = MaterialTheme.typography.bodySmall)
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                FilterChip(selected = telemetry?.drive == "auto", onClick = { controller.drive("auto") }, label = { Text("Auto: follow") }, enabled = active && fresh && !state.halted && telemetry?.state != "stopping" && (!physical || telemetry?.drive != "preview"))
                FilterChip(selected = telemetry?.drive == "remote", onClick = { controller.drive("remote") }, label = { Text("Remote control") }, enabled = active && fresh && !state.halted)
            }
            val status = if (physical) when (telemetry?.state) {
                "DRIVING" -> "Manual driving"
                "STOP" -> "Stopped"
                "checking", "acquiring" -> "Confirming person"
                "no_person" -> "Looking for a person"
                "camera_error" -> "Camera unavailable · stopped"
                "range_error" -> "Camera estimate outside range · stopped"
                "box_clipped" -> "Center the person in the camera · stopped"
                "preview" -> "Camera preview · motors off"
                "stale" -> "Waiting for fresh sensor readings"
                "hold" -> "Holding distance"
                "stopping" -> "Stopping following"
                "link_timeout" -> "Connection lost · following stopped"
                else -> telemetry?.state
            } else telemetry?.state
            Text(status ?: if (state.halted) "Connection lost" else if (physical) "Waiting for BOX-3" else "Waiting for simulation", style = MaterialTheme.typography.headlineSmall,
                color = if (state.halted) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.secondary)
            if (!fresh) Text(if (physical) "Check the BOX-3 address and web password in Settings."
                else "Open the simulation page on the bridge computer. Directions require telemetry newer than 1.5 s.")
            else if (!canDrive) Text(if (physical && telemetry?.drive == "preview") "Preview keeps the motors off. Calibrate or press STOP, then select Auto: follow."
                else if (physical && telemetry?.drive == "auto") "Auto-follow is active. STOP ends following; select Remote control to drive manually." else "Select Remote control to drive.")
            state.error?.let { Notice(it) }
            state.notice?.let { Text(it, color = MaterialTheme.colorScheme.primary) }
            if (state.halted) OutlinedButton(onClick = controller::retry) { Text("Retry") }
        }
        if (physical) Panel {
            val camera = state.reply?.camera?.takeIf { fresh }
            Text("Camera calibration", style = MaterialTheme.typography.titleMedium)
            Text("Distance is approximate and depends on body size and pose. Start Preview with the motors off, stand at a measured distance, and keep the whole detection box inside the image.", style = MaterialTheme.typography.bodySmall)
            Text(camera?.label?.let { "$it · ${if (camera.calibrated) "calibrated" else "default size estimate"}" } ?: "Waiting for a person, face or human box")
            if (telemetry?.drive == "preview") Text(if (camera?.ready == true)
                "Box fully visible · ready to calibrate" else "Center yourself and step back until the detected box is fully visible.",
                style = MaterialTheme.typography.bodySmall)
            OutlinedTextField(knownDistance, onValueChange = { knownDistance = it }, label = { Text("Known distance (m)") },
                singleLine = true, isError = knownDistance.isNotEmpty() && measured == null,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal), modifier = Modifier.fillMaxWidth())
            OutlinedButton(onClick = { controller.drive("preview") },
                enabled = active && fresh && !state.halted && telemetry?.drive == "remote" && telemetry.state != "stopping") {
                Text("Preview (motors off)")
            }
            Button(onClick = { measured?.let(controller::calibrate) },
                enabled = active && fresh && !state.halted && telemetry?.drive == "preview" && camera?.ready == true && measured != null) {
                Text("Calibrate detected box")
            }
            Text("Use 0.25–5 m; stand farther back if the full body does not fit. Calibration is saved per label on the BOX-3. It stops Preview and never starts following.", style = MaterialTheme.typography.bodySmall)
        }
        Panel {
            Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Pad("↑", "Forward", "up", canDrive, controller)
                Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
                    Pad("←", "Left", "left", canDrive, controller)
                    Button(onClick = controller::clear, modifier = Modifier.size(84.dp), contentPadding = PaddingValues(4.dp)) { Text("STOP") }
                    Pad("→", "Right", "right", canDrive, controller)
                }
                Pad("↓", "Reverse", "down", canDrive, controller)
            }
            Text("Hold an arrow to drive. You can hold forward and a turn together.", style = MaterialTheme.typography.bodySmall)
            Text(if (physical) "Manual speed level ${state.speed}%" else "Speed ${state.speed}%", style = MaterialTheme.typography.titleSmall)
            Slider(value = state.speed.toFloat(), onValueChange = { controller.speed(it.toInt()) }, valueRange = 20f..100f, steps = 7,
                enabled = !physical || telemetry?.drive == "remote")
            Text("Gamepad: D-pad or left stick · B stops · L1/R1 changes speed", style = MaterialTheme.typography.bodySmall)
        }
        Panel {
            Text("Telemetry", style = MaterialTheme.typography.titleMedium)
            val number: (Double?, String) -> String = { v, suffix -> v?.let { String.format(Locale.getDefault(), "%.2f%s", it, suffix) } ?: "—" }
            Text("${if (physical) "Camera estimate" else "Person"}  ${number(telemetry?.distance, " m")}")
            Text("Left wheel  ${number(telemetry?.pwmL, "%")}     Right wheel  ${number(telemetry?.pwmR, "%")}")
            Text("v  ${number(telemetry?.v, " m/s")}     ω  ${number(telemetry?.w, " rad/s")}")
            Text("Command  ${telemetry?.command ?: "—"}")
            if (!physical) OutlinedButton(onClick = controller::reset, enabled = active && fresh) { Text("Reset car") }
        }
    }
}

@Composable private fun Pad(symbol: String, label: String, direction: String, enabled: Boolean, controller: RemoteController) {
    val state by controller.state.collectAsStateWithLifecycle()
    val pressed = direction in (state.touch + state.gamepad)
    val scope = rememberCoroutineScope()
    Surface(shape = MaterialTheme.shapes.large, color = if (pressed) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.secondaryContainer,
        contentColor = if (pressed) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSecondaryContainer,
        modifier = Modifier.size(76.dp).semantics {
            contentDescription = label; role = Role.Button
            if (!enabled) disabled()
            onClick {
                if (enabled) scope.launch { controller.press(direction); try { delay(150) } finally { controller.release(direction) } }
                enabled
            }
        }.pointerInput(enabled, controller) {
            detectTapGestures(onPress = {
                if (enabled) {
                    controller.press(direction)
                    try { tryAwaitRelease() } finally { controller.release(direction) }
                }
            })
        }) {
        Box(contentAlignment = Alignment.Center) { Text(symbol, style = MaterialTheme.typography.headlineLarge, color = LocalContentColor.current.copy(alpha = if (enabled) 1f else .35f)) }
    }
}
