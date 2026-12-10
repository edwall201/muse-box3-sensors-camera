// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.ui

import android.Manifest
import android.os.Build
import android.view.HapticFeedbackConstants
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.muse.box3.AppModel
import com.muse.box3.MainActivity
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

@OptIn(ExperimentalMaterial3Api::class)
@Composable fun Box3App(model: AppModel, activity: MainActivity) = Box3Theme {
    var tab by rememberSaveable { mutableIntStateOf(0) }
    var settings by rememberSaveable { mutableStateOf(false) }
    val owner = LocalLifecycleOwner.current
    var active by remember { mutableStateOf(owner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) }
    val scope = rememberCoroutineScope()
    val snackbar = remember { SnackbarHostState() }
    val view = LocalView.current
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { }
    var askedPermission by rememberSaveable { mutableStateOf(false) }
    DisposableEffect(owner) {
        val observer = LifecycleEventObserver { _, _ -> active = owner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED) }
        owner.lifecycle.addObserver(observer)
        onDispose { owner.lifecycle.removeObserver(observer); model.background() }
    }
    val ready = active && model.config.usable && !settings
    LaunchedEffect(ready, tab, model.generation) {
        if (ready && tab == 0) while (true) { model.refreshHome(); delay(3000) }
    }
    LaunchedEffect(active, model.generation) {
        if (active) model.runAlerts()
    }
    LaunchedEffect(tab) {
        model.alertsVisible = tab == 2
        if (tab == 2) {
            model.readAlerts()
            if (!askedPermission && Build.VERSION.SDK_INT >= 33) { askedPermission = true; permission.launch(Manifest.permission.POST_NOTIFICATIONS) }
        }
    }
    DisposableEffect(ready && tab == 3, model.remote) {
        val remote = model.remote
        activity.remoteVisible = ready && tab == 3
        if (activity.remoteVisible) remote.start() else remote.stop()
        onDispose { activity.remoteVisible = false; activity.clearController(); remote.stop() }
    }
    LaunchedEffect(model) {
        model.arrivals.collect {
            activity.notifyArrival(it)
            view.performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK)
            scope.launch { snackbar.showSnackbar(it.title + ": " + it.message) }
        }
    }
    Scaffold(containerColor = MaterialTheme.colorScheme.background,
        topBar = { TopAppBar(title = { Text(listOf("BOX-3", "Camera", "Alerts", "Remote")[tab]) },
            actions = { IconButton(onClick = { settings = true }) { Icon(Icons.Outlined.Settings, "Settings") } }) },
        bottomBar = {
            NavigationBar {
                val labels = listOf("Home", "Camera", "Alerts", "Remote")
                val icons = listOf(Icons.Outlined.Home, Icons.Outlined.PhotoCamera, Icons.Outlined.Notifications, Icons.Outlined.SportsEsports)
                labels.forEachIndexed { i, label -> NavigationBarItem(selected = tab == i, onClick = { tab = i },
                    icon = { BadgedBox(badge = { if (i == 2 && model.unread > 0) Badge { Text(model.unread.toString()) } }) { Icon(icons[i], label) } },
                    label = { Text(label) }) }
            }
        }, snackbarHost = { SnackbarHost(snackbar) }) { padding ->
        Column(Modifier.fillMaxSize().padding(padding)) {
            if (model.config.demo) SuggestionChip(onClick = { settings = true }, label = { Text("Demo data · offline") }, modifier = Modifier.padding(horizontal = 16.dp))
            when (tab) {
                0 -> HomeScreen(model)
                1 -> CameraScreen(model, ready && tab == 1) { text -> scope.launch { snackbar.showSnackbar(text) } }
                2 -> AlertsScreen(model)
                3 -> RemoteScreen(model.remote, active = ready && tab == 3,
                    physical = model.config.physicalRemote && !model.config.demo)
            }
        }
    }
    if (settings || !model.config.usable) SettingsScreen(model, onClose = { settings = false }, required = !model.config.usable)
}
