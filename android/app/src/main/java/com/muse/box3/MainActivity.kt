// SPDX-License-Identifier: Apache-2.0
package com.muse.box3

import android.Manifest
import android.app.*
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.viewModels
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat
import com.muse.box3.data.Alert
import com.muse.box3.ui.Box3App

class MainActivity : ComponentActivity() {
    private val model: AppModel by viewModels()
    var remoteVisible = false
    private var keys = emptySet<String>()
    private var axes = emptySet<String>()
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        getSystemService(NotificationManager::class.java).createNotificationChannel(
            NotificationChannel("arrivals", "BOX-3 arrivals", NotificationManager.IMPORTANCE_HIGH))
        setContent { Box3App(model, this) }
    }
    override fun onPause() { clearController(); model.background(); super.onPause() }
    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus) { clearController(); model.remote.clear() }
    }
    fun clearController() { keys = emptySet(); axes = emptySet(); model.remote.gamepad(emptySet()) }
    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean =
        if (handleControllerKey(event)) true else super.onKeyDown(keyCode, event)
    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean =
        if (handleControllerKey(event)) true else super.onKeyUp(keyCode, event)
    private fun handleControllerKey(event: KeyEvent): Boolean {
        val controller = (event.source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD) ||
            (event.source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK) ||
            (event.source and InputDevice.SOURCE_DPAD == InputDevice.SOURCE_DPAD)
        if (!remoteVisible || !controller) return false
        val direction = when (event.keyCode) {
            KeyEvent.KEYCODE_DPAD_UP -> "up"; KeyEvent.KEYCODE_DPAD_DOWN -> "down"
            KeyEvent.KEYCODE_DPAD_LEFT -> "left"; KeyEvent.KEYCODE_DPAD_RIGHT -> "right"; else -> null
        }
        if (direction != null) {
            keys = if (event.action == KeyEvent.ACTION_DOWN) keys + direction else keys - direction
            model.remote.gamepad(keys + axes); return true
        }
        if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) {
            when (event.keyCode) {
                KeyEvent.KEYCODE_BUTTON_B -> { clearController(); model.remote.clear(); return true }
                KeyEvent.KEYCODE_BUTTON_L1 -> { model.remote.speed(model.remote.state.value.speed - 10); return true }
                KeyEvent.KEYCODE_BUTTON_R1 -> { model.remote.speed(model.remote.state.value.speed + 10); return true }
            }
        }
        return false
    }
    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (!remoteVisible || event.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK) return super.onGenericMotionEvent(event)
        val x = event.getAxisValue(MotionEvent.AXIS_X) + event.getAxisValue(MotionEvent.AXIS_HAT_X)
        val y = event.getAxisValue(MotionEvent.AXIS_Y) + event.getAxisValue(MotionEvent.AXIS_HAT_Y)
        axes = buildSet {
            if (x < -.25) add("left"); if (x > .25) add("right")
            if (y < -.25) add("up"); if (y > .25) add("down")
        }
        model.remote.gamepad(keys + axes); return true
    }
    fun notifyArrival(message: Alert) {
        if (Build.VERSION.SDK_INT >= 33 && ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) return
        val pending = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        val notification = NotificationCompat.Builder(this, "arrivals").setSmallIcon(R.drawable.ic_box3)
            .setContentTitle(message.title).setContentText(message.message).setContentIntent(pending)
            .setVisibility(NotificationCompat.VISIBILITY_PRIVATE).setAutoCancel(true).build()
        runCatching { NotificationManagerCompat.from(this).notify(message.id.hashCode(), notification) }
    }
}
