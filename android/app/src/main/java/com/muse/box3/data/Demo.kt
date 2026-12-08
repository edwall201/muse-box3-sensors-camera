// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.data

import android.graphics.*
import kotlinx.coroutines.delay
import java.io.ByteArrayOutputStream
import kotlin.math.*

/** All four demo tabs operate locally, without contacting BOX-3, ntfy or bridge. */
class Demo : BridgeService {
    private val epoch = System.nanoTime()
    private var light = false
    private var drive = "auto"
    private val seconds get() = (System.nanoTime() - epoch) / 1e9 + 640
    suspend fun status(): Status {
        delay(120)
        val t = seconds; val phase = t % 120; val present = phase < 70
        val events = (0..5).flatMap { cycle ->
            val start = floor(t / 120) * 120 - cycle * 120
            listOfNotNull(if (start + 70 <= t) PresenceEvent(false, t - start - 70) else null,
                if (start >= 0) PresenceEvent(true, t - start) else null)
        }.take(10)
        return Status(present, "ok", if (present) phase else null, events.firstOrNull { !it.arrived }?.seconds,
            Reading(22.4 + .3 * sin(t / 60), t % 5), Reading(41 + 1.5 * sin(t / 90), t % 5), light, events)
    }
    suspend fun light(on: Boolean): Boolean { delay(150); light = on; return on }
    suspend fun photo(): ByteArray { delay(1200); return image() }
    fun image(): ByteArray {
        val bmp = Bitmap.createBitmap(640, 480, Bitmap.Config.ARGB_8888)
        val c = Canvas(bmp); val p = Paint(Paint.ANTI_ALIAS_FLAG)
        c.drawColor(Color.rgb(226, 235, 243)); p.color = Color.rgb(197, 214, 224)
        c.drawRect(0f, 310f, 640f, 480f, p)
        p.color = Color.rgb(75, 110, 125); c.drawRoundRect(65f, 270f, 575f, 305f, 8f, 8f, p)
        val x = (320 + 130 * sin(seconds / 9)).toFloat()
        p.color = Color.rgb(15, 118, 110); c.drawOval(x - 65, 180f, x + 65, 350f, p)
        p.color = Color.rgb(219, 173, 139); c.drawCircle(x, 153f, 43f, p)
        p.style = Paint.Style.STROKE; p.strokeWidth = 3f; p.color = Color.rgb(37, 99, 235)
        c.drawRect(x - 52, 100f, x + 52, 203f, p)
        p.style = Paint.Style.FILL; p.textSize = 20f; c.drawText("Face 92%", x - 50, 90f, p)
        p.color = Color.rgb(27, 45, 62); p.textSize = 24f; c.drawText("BOX-3 · Demo camera", 22f, 445f, p)
        return ByteArrayOutputStream().use { bmp.compress(Bitmap.CompressFormat.JPEG, 90, it); bmp.recycle(); it.toByteArray() }
    }
    fun history() = (0..4).map { Alert("demo-$it", System.currentTimeMillis() / 1000 - it * 600,
        "Someone arrived", "A person was detected near your BOX-3.", "demo://arrival") }
    override suspend fun send(command: RemoteCommand): RemoteReply {
        delay(20)
        command.drive?.let { drive = it }
        val t = seconds
        val dirs = if (drive == "remote") command.dirs else emptySet()
        val v = if (drive == "auto") .15 + .1 * sin(t) else
            ((if ("up" in dirs) 1 else 0) - (if ("down" in dirs) 1 else 0)) * command.speed / 100.0 * .6
        val w = if (drive == "auto") .3 * sin(t / 2) else
            ((if ("left" in dirs) 1 else 0) - (if ("right" in dirs) 1 else 0)) * command.speed / 100.0 * 2.5
        return RemoteReply(Telemetry(drive, if (drive == "auto") "FOLLOW" else "REMOTE",
            dirs.joinToString(" + ").ifBlank { "stop" }, 1.1 + .2 * sin(t / 4),
            ((v - w * .09) / .8 * 100).coerceIn(-100.0, 100.0),
            ((v + w * .09) / .8 * 100).coerceIn(-100.0, 100.0), v, w, true), .05)
    }
}
