// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.data

import okhttp3.HttpUrl
import okhttp3.HttpUrl.Companion.toHttpUrlOrNull
import org.json.JSONObject

// Unknown/missing/null fields deliberately remain optional, as in the iOS app.
data class Config(
    val boxHost: String = "", val password: String = "",
    val ntfyServer: String = "https://ntfy.sh", val topic: String = "",
    val bridgeHost: String = "", val remoteKey: String = "", val demo: Boolean = false,
    val physicalRemote: Boolean = false, val motorPort: Int = 50000
) {
    val usable get() = demo || boxHost.isNotBlank()
    fun json() = JSONObject().put("boxHost", boxHost).put("password", password)
        .put("ntfyServer", ntfyServer).put("topic", topic).put("bridgeHost", bridgeHost)
        .put("remoteKey", remoteKey).put("demo", demo).put("physicalRemote", physicalRemote).put("motorPort", motorPort)
    companion object {
        fun from(j: JSONObject) = Config(j.text("boxHost").orEmpty(), j.text("password").orEmpty(),
            j.text("ntfyServer") ?: "https://ntfy.sh", j.text("topic").orEmpty(),
            j.text("bridgeHost").orEmpty(), j.text("remoteKey").orEmpty(), j.flag("demo") ?: false,
            j.flag("physicalRemote") ?: false,
            j.number("motorPort")?.takeIf { it in 1.0..65535.0 && it % 1.0 == 0.0 }?.toInt() ?: 50000)
    }
}

fun parseMotorPort(input: String): Int = input.trim().toIntOrNull()?.takeIf { it in 1..65535 }
    ?: error("Enter a motor-control port from 1 to 65535.")

fun baseUrl(input: String, secureDefault: Boolean = false): HttpUrl {
    val text = input.trim().trimEnd('/')
    require(text.isNotEmpty()) { "Address is not set. Open Settings to add it." }
    val url = (if ("://" in text) text else (if (secureDefault) "https://" else "http://") + text)
        .toHttpUrlOrNull() ?: error("Enter a valid address, for example 192.168.1.50")
    require(url.username.isEmpty() && url.password.isEmpty() && url.query == null && url.fragment == null) {
        "Enter an address without credentials, a query, or a fragment."
    }
    require(url.isHttps || localHost(url.host)) { "Use HTTPS for addresses outside the local network." }
    return url
}

fun localHost(host: String): Boolean {
    if (host == "localhost" || host == "::1" || host.endsWith(".local", true)) return true
    if (host.contains(':')) return host.startsWith("fc", true) || host.startsWith("fd", true) || host.startsWith("fe80:", true)
    val octets = host.split('.').map { it.toIntOrNull() ?: return false }
    if (octets.size != 4 || octets.any { it !in 0..255 }) return false
    return octets[0] == 10 || octets[0] == 127 || (octets[0] == 192 && octets[1] == 168) ||
        (octets[0] == 172 && octets[1] in 16..31) || (octets[0] == 169 && octets[1] == 254)
}

internal fun JSONObject.text(key: String) = opt(key) as? String
internal fun JSONObject.number(key: String): Double? = (opt(key) as? Number)?.toDouble()?.takeIf { it.isFinite() }
internal fun JSONObject.flag(key: String) = opt(key) as? Boolean

data class Reading(val value: Double, val age: Double?)
data class PresenceEvent(val arrived: Boolean, val seconds: Double)
data class Status(val present: Boolean?, val camera: String?, val arrived: Double?, val left: Double?,
    val temperature: Reading?, val humidity: Reading?, val light: Boolean?, val events: List<PresenceEvent>) {
    companion object {
        fun parse(j: JSONObject): Status {
            val p = j.optJSONObject("presence")
            val sensors = j.optJSONObject("sensors")
            fun reading(name: String): Reading? {
                val r = sensors?.optJSONObject(name) ?: return null
                return Reading(r.number("value") ?: return null, r.number("age_s"))
            }
            val events = p?.optJSONArray("events")
            return Status(p?.flag("present"), p?.text("camera"), p?.number("arrived_s"), p?.number("last_left_s"),
                reading("temperature"), reading("humidity"), j.optJSONObject("light")?.flag("on"),
                (0 until (events?.length() ?: 0)).mapNotNull { i ->
                    val e = events?.optJSONObject(i) ?: return@mapNotNull null
                    val kind = e.text("event") ?: return@mapNotNull null
                    if (kind !in listOf("arrived", "left")) return@mapNotNull null
                    PresenceEvent(kind == "arrived", e.number("s") ?: return@mapNotNull null)
                })
        }
    }
}

data class Alert(val id: String, val time: Long, val title: String, val message: String,
    val imageUrl: String? = null, val expires: Long? = null) {
    companion object {
        fun parse(line: String): Alert? = runCatching {
            val j = JSONObject(line)
            if (j.text("event") != "message") return null
            val a = j.optJSONObject("attachment")
            val image = a?.text("type")?.startsWith("image/") == true || a?.text("name")?.endsWith(".jpg", true) == true
            Alert(j.text("id") ?: return null, j.number("time")?.toLong() ?: (System.currentTimeMillis() / 1000),
                j.text("title") ?: "BOX-3", j.text("message").orEmpty(), if (image) a?.text("url") else null,
                a?.number("expires")?.toLong())
        }.getOrNull()
    }
}

data class Telemetry(val drive: String?, val state: String?, val command: String?, val distance: Double?,
    val pwmL: Double?, val pwmR: Double?, val v: Double?, val w: Double?, val tracked: Boolean?)
data class CameraCalibration(val ready: Boolean, val label: String?, val calibrated: Boolean, val width: Double?)
data class RemoteReply(val telemetry: Telemetry?, val age: Double?, val camera: CameraCalibration? = null, val notice: String? = null) {
    val fresh get() = telemetry != null && age != null && age >= 0 && age <= 1.5
    companion object {
        fun parse(j: JSONObject): RemoteReply {
            require(j.flag("ok") != false) { "Bridge rejected the command" }
            val t = j.optJSONObject("telemetry")
            val camera = j.optJSONObject("follow")?.let {
                CameraCalibration(it.flag("calibration_ready") == true, it.text("box_label"), it.flag("calibrated") == true, it.number("box_width"))
            }
            return RemoteReply(t?.let { Telemetry(it.text("drive"), it.text("state"), it.text("cmd"), it.number("dist"),
                it.number("pwmL"), it.number("pwmR"), it.number("v"), it.number("w"), it.flag("tracked")) }, j.number("age_s"), camera, j.text("notice"))
        }
    }
}

data class RemoteCommand(val key: String, val dirs: Set<String> = emptySet(), val speed: Int = 60,
    val drive: String? = null, val action: String? = null, val calibrationDistance: Double? = null) {
    fun json(): JSONObject {
        val directions = org.json.JSONArray()
        listOf("up", "down", "left", "right").filter { it in dirs }.forEach(directions::put)
        return JSONObject().put("key", key).put("dirs", directions).put("speed", speed.coerceIn(20, 100)).also {
            if (drive != null) it.put("drive", drive)
            if (action != null) it.put("action", action)
            if (calibrationDistance != null) it.put("distance_m", calibrationDistance)
        }
    }
}

fun ageText(seconds: Double): String {
    val s = seconds.toInt().coerceAtLeast(0)
    return when { s < 60 -> "$s s"; s < 3600 -> "${s / 60} min"; else -> "${s / 3600} h ${(s % 3600) / 60} min" }
}
