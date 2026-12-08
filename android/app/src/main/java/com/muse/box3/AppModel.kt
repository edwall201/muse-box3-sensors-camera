// SPDX-License-Identifier: Apache-2.0
package com.muse.box3

import android.app.Application
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.runtime.*
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.muse.box3.data.*
import com.muse.box3.remote.RemoteController
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

class AppModel(application: Application) : AndroidViewModel(application) {
    private val store = SettingsStore(application)
    var settingsError by mutableStateOf<String?>(null); private set
    var config by mutableStateOf(runCatching { store.load() }.getOrElse {
        settingsError = "Saved settings could not be opened. Please enter and save them again."; Config()
    }); private set
    var generation by mutableIntStateOf(0); private set
    private var services = Services(config)
    private var demo = Demo()
    var remote by mutableStateOf(RemoteController(viewModelScope, if (config.demo) demo else services, config.remoteKey)); private set

    var status by mutableStateOf<Status?>(null); private set
    var fetchedAt by mutableLongStateOf(0); private set
    var homeError by mutableStateOf<String?>(null); private set
    var homeLoading by mutableStateOf(false); private set
    var lightBusy by mutableStateOf(false); private set
    var lightError by mutableStateOf<String?>(null); private set
    private val homeLock = Mutex()

    var photo by mutableStateOf<Bitmap?>(null); private set
    var photoBytes by mutableStateOf<ByteArray?>(null); private set
    var photoError by mutableStateOf<String?>(null); private set
    var photoLoading by mutableStateOf(false); private set
    var frames by mutableIntStateOf(0); private set
    var frameSeconds by mutableDoubleStateOf(0.0); private set
    private val photoLock = Mutex()

    var alerts by mutableStateOf<List<Alert>>(emptyList()); private set
    var alertConnection by mutableStateOf("Paused"); private set
    var alertError by mutableStateOf<String?>(null); private set
    var unread by mutableIntStateOf(0); private set
    var alertsVisible = false
    val arrivals = MutableSharedFlow<Alert>(extraBufferCapacity = 16)
    private val images = object : LinkedHashMap<String, Bitmap>(16, .75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, Bitmap>?) = size > 24
    }
    private val seenAlerts = linkedSetOf<String>()

    suspend fun apply(next: Config) {
        withContext(Dispatchers.IO) { store.save(next) }
        remote.stop()
        remote.awaitStopped()
        config = next; services = Services(next); demo = Demo()
        remote = RemoteController(viewModelScope, if (next.demo) demo else services, next.remoteKey)
        generation++
        status = null; fetchedAt = 0; homeError = null; lightError = null
        photo = null; photoBytes = null; photoError = null; frames = 0
        alerts = emptyList(); seenAlerts.clear(); images.clear(); unread = 0; settingsError = null
    }
    suspend fun refreshHome() = homeLock.withLock {
        val g = generation; val live = services; val mock = demo; val simulated = config.demo
        homeLoading = true
        try {
            attempt { if (simulated) mock.status() else live.status() }.fold({
                if (generation == g) { status = it; fetchedAt = System.currentTimeMillis(); homeError = null }
            }, { if (generation == g) homeError = it.message ?: "Could not read BOX-3 status" })
        } finally { homeLoading = false }
    }
    suspend fun setLight(on: Boolean) {
        if (lightBusy) return
        val g = generation; val live = services; val mock = demo; val simulated = config.demo
        lightBusy = true; lightError = null
        try {
            attempt { if (simulated) mock.light(on) else live.light(on) }.fold({
                if (g == generation) status = status?.copy(light = it)
            }, { if (g == generation) lightError = it.message ?: "Could not switch the light" })
        } finally { lightBusy = false }
    }
    suspend fun capture() = photoLock.withLock {
        val g = generation; val live = services; val mock = demo; val simulated = config.demo
        photoLoading = true; photoError = null
        val start = System.nanoTime()
        try {
            attempt {
                val bytes = if (simulated) mock.photo() else live.photo()
                val image = withContext(Dispatchers.Default) {
                    BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: error("Could not decode the photo")
                }
                bytes to image
            }.fold({ (bytes, image) ->
                if (g == generation) { photoBytes = bytes; photo = image; frames++; frameSeconds = (System.nanoTime() - start) / 1e9 }
            }, { if (g == generation) photoError = it.message ?: "Could not take a photo" })
        } finally { photoLoading = false }
    }
    suspend fun runAlerts() {
        if (!config.usable || (!config.demo && config.topic.isBlank())) {
            alertConnection = "Set an ntfy topic in Settings"; return
        }
        val g = generation; val live = services; val mock = demo; val simulated = config.demo
        var since: String? = null
        var backoff = 2000L
        try {
            alertConnection = "Connecting…"
            attempt { if (simulated) mock.history() else live.history() }.fold({ history ->
                if (g == generation) {
                    history.forEach { seenAlerts.add(it.id) }
                    alerts = (alerts + history).distinctBy { it.id }.sortedByDescending { it.time }.take(200)
                    since = history.maxByOrNull { it.time }?.id; alertError = null
                }
            }, { if (g == generation) alertError = it.message })
            while (currentCoroutineContext().isActive && g == generation) {
                try {
                    alertConnection = if (simulated) "Demo arrivals" else "Listening for arrivals"
                    if (simulated) {
                        delay(30_000)
                        addAlert(Alert("demo-${System.currentTimeMillis()}", System.currentTimeMillis() / 1000,
                            "Someone arrived", "A person was detected near your BOX-3.", "demo://arrival"))
                    } else {
                        live.stream(since).collect { msg ->
                            since = msg.id; backoff = 2000; alertError = null
                            if (g == generation) addAlert(msg)
                        }
                        delay(1000)
                    }
                } catch (e: CancellationException) { throw e }
                catch (e: Exception) {
                    alertConnection = "Reconnecting in ${backoff / 1000} s"
                    alertError = e.message
                    delay(backoff); backoff = (backoff * 2).coerceAtMost(30_000)
                }
            }
        } finally { if (g == generation) alertConnection = "Paused" }
    }
    private fun addAlert(message: Alert) {
        if (!seenAlerts.add(message.id)) return
        if (seenAlerts.size > 1000) seenAlerts.remove(seenAlerts.first())
        alerts = (listOf(message) + alerts).sortedByDescending { it.time }.take(200)
        if (!alertsVisible) unread++
        arrivals.tryEmit(message)
    }
    fun readAlerts() { unread = 0 }
    suspend fun alertPhoto(alert: Alert): Bitmap {
        val url = alert.imageUrl ?: error("This arrival has no photo")
        images[url]?.let { return it }
        if (alert.expires != null && alert.expires < System.currentTimeMillis() / 1000) error("Photo expired")
        val live = services; val mock = demo; val simulated = config.demo
        val bytes = if (simulated) withContext(Dispatchers.Default) { mock.image() } else live.attachment(url)
        val image = withContext(Dispatchers.Default) { BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: error("Could not decode arrival photo") }
        images[url] = image
        return image
    }
    fun background() { remote.stop() }
    override fun onCleared() { remote.stop(); super.onCleared() }
}
