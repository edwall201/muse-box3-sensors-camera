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
        val gamepad: Set<String> = emptySet(), val speed: Int = 60) {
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

    fun start() {
        if (mutable.value.running) return
        val previous = job
        val token = ++generation
        mutable.value = mutable.value.copy(running = true, touch = emptySet(), gamepad = emptySet())
        job = scope.launch {
            previous?.join()
            try {
                while (isActive && token == generation) {
                    if (!mutable.value.canDrive(now()) && (mutable.value.touch.isNotEmpty() || mutable.value.gamepad.isNotEmpty())) {
                        mutable.value = mutable.value.copy(touch = emptySet(), gamepad = emptySet())
                    }
                    val before = mutable.value
                    val dirs = if (before.canDrive(now())) before.touch + before.gamepad else emptySet()
                    val command = RemoteCommand(key, dirs, before.speed, pendingDrive, pendingAction)
                    pendingDrive = null; pendingAction = null
                    try {
                        val result = service.send(command)
                        if (token != generation) break
                        val changedMode = result.telemetry?.drive != before.reply?.telemetry?.drive
                        mutable.value = mutable.value.copy(reply = result, receivedAt = now(), halted = false, error = null,
                            touch = if (!result.fresh || changedMode) emptySet() else mutable.value.touch,
                            gamepad = if (!result.fresh || changedMode) emptySet() else mutable.value.gamepad)
                    } catch (e: CancellationException) { throw e }
                    catch (e: Exception) {
                        mutable.value = mutable.value.copy(halted = true, error = e.message ?: "Bridge unavailable",
                            touch = emptySet(), gamepad = emptySet())
                        withTimeoutOrNull(2100) { attempt { service.send(RemoteCommand(key, speed = mutable.value.speed)) } }
                    }
                    // Normal replies arrive in milliseconds; never overlap requests.
                    select<Unit> { wake.onReceive { }; onTimeout(if (mutable.value.halted) 2000 else 100) { } }
                }
            } finally {
                withContext(NonCancellable) {
                    withTimeoutOrNull(2100) { attempt { service.send(RemoteCommand(key, speed = mutable.value.speed)) } }
                }
            }
        }
    }
    fun stop() {
        generation++
        mutable.value = mutable.value.copy(running = false, touch = emptySet(), gamepad = emptySet())
        pendingDrive = null; pendingAction = null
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
    fun clear() { mutable.value = mutable.value.copy(touch = emptySet(), gamepad = emptySet()); wake.trySend(Unit) }
    fun drive(mode: String) {
        clear(); pendingDrive = mode; wake.trySend(Unit)
    }
    fun speed(value: Int) {
        mutable.value = mutable.value.copy(speed = ((value + 5) / 10 * 10).coerceIn(20, 100)); wake.trySend(Unit)
    }
    fun reset() { clear(); pendingAction = "reset"; wake.trySend(Unit) }
    fun retry() { wake.trySend(Unit) }
}
