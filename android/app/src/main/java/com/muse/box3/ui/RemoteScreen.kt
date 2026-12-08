// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.ui

import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.*
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.muse.box3.remote.RemoteController
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.util.Locale

@Composable fun RemoteScreen(controller: RemoteController, active: Boolean) {
    val state by controller.state.collectAsStateWithLifecycle()
    val now = System.nanoTime() / 1_000_000
    val fresh = state.fresh(now)
    val canDrive = active && state.canDrive(now)
    val telemetry = state.reply?.telemetry?.takeIf { fresh }
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
        Panel {
            Text("Simulation remote", style = MaterialTheme.typography.titleMedium)
            Text("Controls the browser simulation through bridge.py. Physical robot tracking is configured separately.", style = MaterialTheme.typography.bodySmall)
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                FilterChip(selected = telemetry?.drive == "auto", onClick = { controller.drive("auto") }, label = { Text("Auto: follow") }, enabled = active && fresh)
                FilterChip(selected = telemetry?.drive == "remote", onClick = { controller.drive("remote") }, label = { Text("Remote control") }, enabled = active && fresh)
            }
            Text(telemetry?.state ?: if (state.halted) "Connection lost" else "Waiting for simulation", style = MaterialTheme.typography.headlineSmall,
                color = if (state.halted) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.secondary)
            if (!fresh) Text("Open the simulation page on the bridge computer. Directions require telemetry newer than 1.5 s.")
            else if (!canDrive) Text("Select Remote control to drive.")
            state.error?.let { Notice(it) }
            if (state.halted) OutlinedButton(onClick = controller::retry) { Text("Retry") }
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
            Text("Speed ${state.speed}%", style = MaterialTheme.typography.titleSmall)
            Slider(value = state.speed.toFloat(), onValueChange = { controller.speed(it.toInt()) }, valueRange = 20f..100f, steps = 7)
            Text("Gamepad: D-pad or left stick · B stops · L1/R1 changes speed", style = MaterialTheme.typography.bodySmall)
        }
        Panel {
            Text("Telemetry", style = MaterialTheme.typography.titleMedium)
            val number: (Double?, String) -> String = { v, suffix -> v?.let { String.format(Locale.getDefault(), "%.2f%s", it, suffix) } ?: "—" }
            Text("Person  ${number(telemetry?.distance, " m")}")
            Text("Left wheel  ${number(telemetry?.pwmL, "%")}     Right wheel  ${number(telemetry?.pwmR, "%")}")
            Text("v  ${number(telemetry?.v, " m/s")}     ω  ${number(telemetry?.w, " rad/s")}")
            Text("Command  ${telemetry?.command ?: "—"}")
            OutlinedButton(onClick = controller::reset, enabled = active && fresh) { Text("Reset car") }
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
