// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import com.muse.box3.*
import com.muse.box3.data.*
import kotlinx.coroutines.*
import java.text.DateFormat
import java.util.Date
import java.util.Locale

@Composable fun Panel(modifier: Modifier = Modifier, content: @Composable ColumnScope.() -> Unit) {
    Card(modifier.fillMaxWidth(), colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface)) {
        Column(Modifier.padding(18.dp), verticalArrangement = Arrangement.spacedBy(10.dp), content = content)
    }
}
@Composable fun Notice(text: String) {
    Surface(color = MaterialTheme.colorScheme.errorContainer, shape = MaterialTheme.shapes.medium) {
        Text(text, Modifier.fillMaxWidth().padding(12.dp), color = MaterialTheme.colorScheme.onErrorContainer)
    }
}
@Composable private fun ticker(): Long {
    val owner = LocalLifecycleOwner.current
    val time by produceState(System.currentTimeMillis(), owner) {
        owner.lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) { value = System.currentTimeMillis(); delay(1000) }
        }
    }
    return time
}
private fun fmt(value: Double?, suffix: String = "", digits: Int = 1) = value?.let { String.format(Locale.getDefault(), "%.${digits}f%s", it, suffix) } ?: "—"

@Composable fun HomeScreen(model: AppModel) {
    val now = ticker()
    val extra = if (model.fetchedAt == 0L) 0.0 else (now - model.fetchedAt).coerceAtLeast(0) / 1000.0
    val scope = rememberCoroutineScope()
    val status = model.status
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
        model.homeError?.let { item { Notice(it) } }
        item {
            val present = status?.present
            val tint = when (present) { true -> Green; false -> MaterialTheme.colorScheme.secondary; null -> MaterialTheme.colorScheme.tertiary }
            Surface(shape = MaterialTheme.shapes.large, color = tint.copy(alpha = .12f)) {
                Column(Modifier.fillMaxWidth().padding(22.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                        Icon(if (present == true) Icons.Outlined.Person else Icons.Outlined.PersonOutline, null, tint = tint, modifier = Modifier.size(42.dp))
                        Text("Camera: ${status?.camera ?: "unknown"}", style = MaterialTheme.typography.labelMedium)
                    }
                    Text(when (present) { true -> "Someone is here"; false -> "Nobody here"; null -> "Unknown" }, style = MaterialTheme.typography.headlineLarge)
                    Text(when (present) {
                        true -> status.arrived?.let { "Arrived ${ageText(it + extra)} ago" } ?: "Arrived just now"
                        false -> status.left?.let { "Left ${ageText(it + extra)} ago" } ?: "No one seen since startup"
                        null -> "Waiting for a camera check"
                    }, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
        item {
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                SensorTile("Temperature", status?.temperature, extra, Modifier.weight(1f), " °C", status?.temperature?.value?.let { fmt(it * 9 / 5 + 32, " °F") })
                SensorTile("Humidity", status?.humidity, extra, Modifier.weight(1f), " %", "relative", 0)
            }
        }
        status?.light?.let { light -> item {
            Panel {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Icon(Icons.Outlined.Lightbulb, null, tint = if (light) Color(0xFFD59A00) else MaterialTheme.colorScheme.onSurfaceVariant)
                    Column(Modifier.weight(1f).padding(horizontal = 12.dp)) { Text("Light", style = MaterialTheme.typography.titleMedium); Text(if (light) "On" else "Off") }
                    Switch(light, onCheckedChange = { scope.launch { model.setLight(it) } }, enabled = !model.lightBusy)
                }
                model.lightError?.let { Notice(it) }
            }
        } }
        item {
            Panel {
                Text("Recent activity", style = MaterialTheme.typography.titleMedium)
                if (status?.events.isNullOrEmpty()) Text("No arrivals or departures yet.", color = MaterialTheme.colorScheme.onSurfaceVariant)
                status?.events?.forEach { event ->
                    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Text("●", color = if (event.arrived) Green else MaterialTheme.colorScheme.outline)
                        Column {
                            Text(if (event.arrived) "Someone arrived" else "Left")
                            Text("${ageText(event.seconds + extra)} ago", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                    }
                }
            }
        }
        item {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Text(if (model.fetchedAt == 0L) "Not updated yet" else "Updated ${ageText(extra)} ago · every 3 s", style = MaterialTheme.typography.bodySmall)
                TextButton(onClick = { scope.launch { model.refreshHome() } }, enabled = !model.homeLoading) { Text("Refresh") }
            }
        }
    }
}

@Composable private fun SensorTile(title: String, reading: Reading?, elapsed: Double, modifier: Modifier, unit: String, secondary: String?, digits: Int = 1) {
    Panel(modifier) {
        Text(title, style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(fmt(reading?.value, unit, digits), style = MaterialTheme.typography.headlineSmall)
        secondary?.let { Text(it, color = MaterialTheme.colorScheme.onSurfaceVariant) }
        val age = reading?.age?.plus(elapsed)
        Text(if (reading == null) "No reading" else if (age == null) "Age unknown" else "Read ${ageText(age)} ago" + if (age > 15) " · stale" else "",
            style = MaterialTheme.typography.bodySmall, color = if (age != null && age > 15) MaterialTheme.colorScheme.tertiary else MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable fun ZoomPhoto(bitmap: Bitmap, modifier: Modifier = Modifier) {
    var scale by remember(bitmap) { mutableFloatStateOf(1f) }
    var offset by remember(bitmap) { mutableStateOf(Offset.Zero) }
    Box(modifier.background(Color.Black).pointerInput(bitmap) {
        detectTransformGestures { _, pan, zoom, _ ->
            scale = (scale * zoom).coerceIn(1f, 5f)
            val maxX = size.width * (scale - 1) / 2
            val maxY = size.height * (scale - 1) / 2
            offset = if (scale == 1f) Offset.Zero else Offset((offset.x + pan.x).coerceIn(-maxX, maxX), (offset.y + pan.y).coerceIn(-maxY, maxY))
        }
    }, contentAlignment = Alignment.Center) {
        Image(bitmap.asImageBitmap(), "Camera photo; pinch to zoom", contentScale = ContentScale.Fit,
            modifier = Modifier.fillMaxSize().graphicsLayer { scaleX = scale; scaleY = scale; translationX = offset.x; translationY = offset.y })
    }
}

@Composable fun CameraScreen(model: AppModel, active: Boolean, message: (String) -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var live by remember { mutableStateOf(false) }
    var shot by remember { mutableStateOf<Job?>(null) }
    DisposableEffect(active) { if (!active) { shot?.cancel(); live = false }; onDispose { shot?.cancel() } }
    LaunchedEffect(live, active) {
        if (live && active) try {
            while (true) { model.capture(); if (model.photoError != null) break; delay(150) }
        } finally { live = false }
    }
    Column(Modifier.fillMaxSize().padding(16.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
        model.photoError?.let { Notice(it) }
        Box(Modifier.fillMaxWidth().weight(1f).background(Color.Black, MaterialTheme.shapes.large), contentAlignment = Alignment.Center) {
            model.photo?.let { ZoomPhoto(it, Modifier.fillMaxSize()) } ?: Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Icon(Icons.Outlined.PhotoCamera, null, tint = Color.White, modifier = Modifier.size(48.dp))
                Text("Take a photo to see the camera", color = Color.White, modifier = Modifier.padding(12.dp))
            }
            if (model.photoLoading) CircularProgressIndicator(Modifier.align(Alignment.TopEnd).padding(16.dp).size(28.dp))
        }
        Text(if (model.frames == 0) "One photo at a time · pinch to zoom" else "Frame ${model.frames} · ${fmt(model.frameSeconds, " s/frame")}",
            style = MaterialTheme.typography.bodySmall)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
            Button(onClick = { shot = scope.launch { model.capture() } }, enabled = active && !model.photoLoading && !live) { Text("Take photo") }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("Live"); Switch(live, onCheckedChange = { live = it }, enabled = active && (live || !model.photoLoading))
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            OutlinedButton(onClick = {
                model.photoBytes?.let { bytes -> scope.launch { attempt { savePhoto(context, bytes) }.fold({ message("Saved to Pictures/BOX-3") }, { message(it.message ?: "Could not save photo") }) } }
            }, enabled = model.photoBytes != null) { Icon(Icons.Outlined.SaveAlt, null); Spacer(Modifier.width(8.dp)); Text("Save") }
            OutlinedButton(onClick = {
                model.photoBytes?.let { bytes -> scope.launch { attempt { sharePhoto(context, bytes) }.onFailure { message(it.message ?: "Could not share photo") } } }
            }, enabled = model.photoBytes != null) { Icon(Icons.Outlined.Share, null); Spacer(Modifier.width(8.dp)); Text("Share") }
        }
    }
}

@Composable fun AlertsScreen(model: AppModel) {
    var selected by remember { mutableStateOf<Alert?>(null) }
    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        item { Panel {
            Text(model.alertConnection, style = MaterialTheme.typography.titleMedium)
            Text("Arrivals while the app is open. For alerts when closed, subscribe to the same topic in the ntfy app.", style = MaterialTheme.typography.bodySmall)
            model.alertError?.let { Notice(it) }
        } }
        item { Text("Last 12 hours", style = MaterialTheme.typography.titleMedium) }
        if (model.alerts.isEmpty()) item { Panel { Text("No arrivals in the last 12 hours."); Text("Check the exact ntfy topic in Settings if messages are missing.") } }
        items(model.alerts, key = { it.id }) { alert ->
            Card(onClick = { selected = alert }, colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surface)) {
                Row(Modifier.fillMaxWidth().padding(14.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    ArrivalImage(model, alert, Modifier.size(80.dp, 64.dp))
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        Text(alert.title, style = MaterialTheme.typography.titleMedium)
                        Text(alert.message, maxLines = 3)
                        Text(DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT).format(Date(alert.time * 1000)), style = MaterialTheme.typography.bodySmall)
                    }
                }
            }
        }
    }
    selected?.let { alert ->
        Dialog(onDismissRequest = { selected = null }, properties = DialogProperties(usePlatformDefaultWidth = false)) {
            Surface(Modifier.fillMaxSize(), color = Color.Black) {
                Column(Modifier.safeDrawingPadding()) {
                    TextButton(onClick = { selected = null }) { Text("Done", color = Color.White) }
                    ArrivalImage(model, alert, Modifier.fillMaxWidth().weight(1f), full = true)
                    Text(alert.message, Modifier.padding(20.dp), color = Color.White)
                }
            }
        }
    }
}

@Composable private fun ArrivalImage(model: AppModel, alert: Alert, modifier: Modifier, full: Boolean = false) {
    var image by remember(alert.id) { mutableStateOf<Bitmap?>(null) }
    var error by remember(alert.id) { mutableStateOf<String?>(null) }
    LaunchedEffect(alert.id) {
        if (alert.imageUrl != null) attempt { model.alertPhoto(alert) }.fold({ image = it }, { error = if (it.message?.contains("404") == true) "Photo expired" else it.message })
    }
    Box(modifier.background(MaterialTheme.colorScheme.surfaceVariant), contentAlignment = Alignment.Center) {
        val bmp = image
        if (bmp != null) { if (full) ZoomPhoto(bmp, Modifier.fillMaxSize()) else Image(bmp.asImageBitmap(), "Arrival photo", Modifier.fillMaxSize(), contentScale = ContentScale.Crop) }
        else if (full) Text(error ?: if (alert.imageUrl == null) "No photo attached" else "Loading photo…", Modifier.padding(16.dp))
        else Icon(if (error != null) Icons.Outlined.BrokenImage else Icons.Outlined.Notifications, error ?: "Arrival")
    }
}
