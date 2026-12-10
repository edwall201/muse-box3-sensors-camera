// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.remote

import com.muse.box3.data.*
import kotlinx.coroutines.*
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.selects.onTimeout
import kotlinx.coroutines.selects.select

/** One request at a time. The old loop's stop must finish before a new loop starts.
 * Directions never survive leaving the screen, reconnecting, or changing modes. */
@OptIn(ExperimentalCoroutinesApi::class)
class RemoteController(private val scope: CoroutineScope, private val service: BridgeService,
    private val key: String, private val now: () -> Long = { System.nanoTime() / 1_000_000 }) {
    data class State(val reply: RemoteReply? = null, val receivedAt: Long = 0, val running: Boolean = false,
        val halted: Boolean = false, val error: String? = null, val touch: Set<String> = emptySet(),
        val gamepad: Set<String> = emptySet(), val speed: Int = 60, val notice: String? = null) {
        fun fresh(now: Long): Boolean = reply?.fresh == true &&
            (reply.age!! * 1000 + (now - receivedAt).coerceAtLeast(0)) <= 1500
        fun canDrive(now: Long) = running && !halted && fresh(now) && reply?.telemetry?.drive == "remote"
    }
    private val mutable = MutableStateFlow(State())
    val state = mutable.asStateFlow()
    private val wake = Channel<Unit>(Channel.CONFLATED)
    private var job: Job? = null
    private var generation = 0
    private var pendingDrive: String? = null
    private var pendingAction: String? = null
    private var autoRequested = false
    private var pendingCalibration: Double? = null

    fun start() {
        if (mutable.value.running) return
        val previous = job
        val token = ++generation
        pendingDrive = null; pendingAction = "stop"; pendingCalibration = null
        autoRequested = false
            mutable.value = mutable.value.copy(running = true, touch = emptySet(), gamepad = emptySet(), notice = null)
        job = scope.launch {
            previous?.join()
            try {
                while (isActive && token == generation) {
                    if (!mutable.value.canDrive(now()) && (mutable.value.touch.isNotEmpty() || mutable.value.gamepad.isNotEmpty())) {
                        mutable.value = mutable.value.copy(touch = emptySet(), gamepad = emptySet())
                    }
                    val before = mutable.value
                    val dirs = if (before.canDrive(now())) before.touch + before.gamepad else emptySet()
                    val action = pendingAction ?: if (autoRequested && pendingDrive == null && !before.halted && before.fresh(now()) &&
                        before.reply?.telemetry?.drive in listOf("auto", "preview")) "heartbeat" else null
                    val command = RemoteCommand(key, dirs, before.speed, pendingDrive, action, pendingCalibration)
                    pendingDrive = null; pendingAction = null; pendingCalibration = null
                    command.drive?.let { autoRequested = it == "auto" || it == "preview" }
                    try {
                        val result = service.send(command)
                        if (token != generation) break
                        val changedMode = result.telemetry?.drive != before.reply?.telemetry?.drive
                        if (result.telemetry?.drive !in listOf("auto", "preview")) autoRequested = false
                        mutable.value = mutable.value.copy(reply = result, receivedAt = now(), halted = false, error = null,
                            touch = if (!result.fresh || changedMode) emptySet() else mutable.value.touch,
                            gamepad = if (!result.fresh || changedMode) emptySet() else mutable.value.gamepad,
                            notice = result.notice ?: mutable.value.notice)
                    } catch (e: CancellationException) { throw e }
                    catch (e: Exception) {
                        pendingDrive = null; pendingAction = "stop"; pendingCalibration = null
                        autoRequested = false
                        mutable.value = mutable.value.copy(halted = true, error = e.message ?: "Bridge unavailable",
                            touch = emptySet(), gamepad = emptySet())
                        withTimeoutOrNull(2100) { attempt { service.send(RemoteCommand(key, speed = mutable.value.speed, action = "stop")) } }
                    }
                    // Normal replies arrive in milliseconds; never overlap requests.
                    select<Unit> { wake.onReceive { }; onTimeout(if (mutable.value.halted) 2000 else 100) { } }
                }
            } finally {
                withContext(NonCancellable) {
                    withTimeoutOrNull(2100) { attempt { service.send(RemoteCommand(key, speed = mutable.value.speed, action = "stop")) } }
                }
            }
        }
    }
    fun stop() {
        generation++
        autoRequested = false
        mutable.value = mutable.value.copy(running = false, touch = emptySet(), gamepad = emptySet())
        pendingDrive = null; pendingAction = null; pendingCalibration = null
        job?.cancel()
    }
    suspend fun awaitStopped() { job?.join() }
    fun press(direction: String) {
        if (!mutable.value.canDrive(now())) return
        mutable.value = mutable.value.copy(touch = mutable.value.touch + direction); wake.trySend(Unit)
    }
    fun release(direction: String) {
        mutable.value = mutable.value.copy(touch = mutable.value.touch - direction); wake.trySend(Unit)
    }
    fun gamepad(directions: Set<String>) {
        val allowed = if (mutable.value.canDrive(now())) directions else emptySet()
        if (allowed != mutable.value.gamepad) { mutable.value = mutable.value.copy(gamepad = allowed); wake.trySend(Unit) }
    }
    fun clear() {
        mutable.value = mutable.value.copy(touch = emptySet(), gamepad = emptySet(), notice = null)
        autoRequested = false
        pendingDrive = null; pendingAction = "stop"; pendingCalibration = null; wake.trySend(Unit)
    }
    fun drive(mode: String) {
        mutable.value = mutable.value.copy(touch = emptySet(), gamepad = emptySet(), notice = null)
        autoRequested = false
        pendingAction = null; pendingDrive = mode; pendingCalibration = null; wake.trySend(Unit)
    }
    fun calibrate(distance: Double) {
        require(distance.isFinite() && distance in .25..5.0)
        mutable.value = mutable.value.copy(touch = emptySet(), gamepad = emptySet(), notice = null)
        autoRequested = false; pendingDrive = null
        pendingAction = "calibrate"; pendingCalibration = distance; wake.trySend(Unit)
    }
    fun speed(value: Int) {
        mutable.value = mutable.value.copy(speed = ((value + 5) / 10 * 10).coerceIn(20, 100)); wake.trySend(Unit)
    }
    fun reset() { clear(); pendingAction = "reset"; wake.trySend(Unit) }
    fun retry() { wake.trySend(Unit) }
}
