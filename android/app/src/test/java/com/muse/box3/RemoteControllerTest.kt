// SPDX-License-Identifier: Apache-2.0
package com.muse.box3

import com.muse.box3.data.*
import com.muse.box3.remote.RemoteController
import kotlinx.coroutines.*
import kotlinx.coroutines.test.*
import org.junit.Assert.*
import org.junit.Test
import java.io.IOException

@OptIn(ExperimentalCoroutinesApi::class)
class RemoteControllerTest {
    class Fake : BridgeService {
        val commands = mutableListOf<RemoteCommand>()
        var age = .1
        var drive = "remote"
        var failNext = false
        var latency = 0L
        var inFlight = 0
        var peak = 0
        override suspend fun send(command: RemoteCommand): RemoteReply {
            inFlight++; peak = maxOf(peak, inFlight)
            try {
                commands.add(command)
                delay(latency)
                if (failNext) { failNext = false; throw IOException("offline") }
                command.drive?.let { drive = it }
                return RemoteReply(Telemetry(drive, "REMOTE", "stop", null, 0.0, 0.0, 0.0, 0.0, false), age)
            } finally { inFlight-- }
        }
    }
    @Test fun combinesDirectionsAndStopsWithoutResurrectingHeldInput() = runTest {
        val fake = Fake(); val remote = RemoteController(this, fake, "1234") { testScheduler.currentTime }
        remote.start(); runCurrent()
        remote.press("up"); remote.press("right"); runCurrent()
        assertEquals(setOf("up", "right"), fake.commands.last().dirs)
        remote.stop(); runCurrent()
        assertTrue(fake.commands.last().dirs.isEmpty())
        val stoppedCount = fake.commands.size
        advanceTimeBy(1000); runCurrent(); assertEquals(stoppedCount, fake.commands.size)
        remote.start(); runCurrent(); assertTrue(fake.commands.last().dirs.isEmpty())
        remote.stop(); runCurrent(); assertEquals(1, fake.peak)
    }
    @Test fun staleTelemetryAndAutoModeNeverSendHeldDirections() = runTest {
        val fake = Fake(); fake.age = 3.0
        val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent(); remote.press("up"); remote.gamepad(setOf("left")); runCurrent()
        assertTrue(fake.commands.all { it.dirs.isEmpty() })
        fake.age = .1; advanceTimeBy(101); runCurrent()
        remote.press("up"); runCurrent(); assertEquals(setOf("up"), fake.commands.last().dirs)
        remote.drive("auto"); runCurrent(); assertTrue(fake.commands.last().dirs.isEmpty())
        remote.press("up"); runCurrent(); assertTrue(remote.state.value.touch.isEmpty())
        remote.stop(); runCurrent()
    }
    @Test fun failureSendsStopClearsInputsAndUsesSlowRetry() = runTest {
        val fake = Fake(); val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent(); fake.failNext = true
        remote.press("up"); runCurrent()
        assertTrue(remote.state.value.halted); assertTrue(remote.state.value.touch.isEmpty())
        assertTrue(fake.commands.last().dirs.isEmpty())
        val failedCount = fake.commands.size
        advanceTimeBy(1900); runCurrent(); assertEquals(failedCount, fake.commands.size)
        advanceTimeBy(101); runCurrent(); assertFalse(remote.state.value.halted)
        assertTrue(fake.commands.last().dirs.isEmpty())
        remote.stop(); runCurrent()
    }
    @Test fun slowRequestsAndRapidLifecycleChangesNeverOverlap() = runTest {
        val fake = Fake(); fake.latency = 300
        val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent(); advanceTimeBy(301); runCurrent()
        remote.press("up"); runCurrent(); remote.stop(); remote.start(); runCurrent()
        advanceTimeBy(1000); runCurrent()
        remote.stop(); advanceUntilIdle()
        assertEquals(1, fake.peak); assertTrue(fake.commands.last().dirs.isEmpty())
    }
    @Test fun locallyExpiredTelemetryCannotEnableNewPresses() = runTest {
        val fake = Fake(); val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent()
        assertTrue(remote.state.value.canDrive(0))
        assertFalse(remote.state.value.canDrive(1600))
        remote.stop(); runCurrent()
    }
}
