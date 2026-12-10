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
        var failuresRemaining = 0
        var latency = 0L
        var inFlight = 0
        var peak = 0
        override suspend fun send(command: RemoteCommand): RemoteReply {
            inFlight++; peak = maxOf(peak, inFlight)
            try {
                commands.add(command)
                delay(latency)
                if (failNext || failuresRemaining > 0) {
                    failNext = false; if (failuresRemaining > 0) failuresRemaining--
                    throw IOException("offline")
                }
                command.drive?.let { drive = it }
                if (command.action in listOf("stop", "calibrate")) drive = "remote"
                return RemoteReply(Telemetry(drive, "REMOTE", "stop", null, 0.0, 0.0, 0.0, 0.0, false), age,
                    notice = if (command.action == "calibrate") "Calibration saved" else null)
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
    @Test fun autoRequiresExplicitStartAndUsesHeartbeatsUntilStopped() = runTest {
        val fake = Fake(); val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent()
        assertEquals("stop", fake.commands.last().action)
        remote.drive("auto"); runCurrent()
        assertEquals("auto", fake.commands.last().drive)
        assertNull(fake.commands.last().action)
        advanceTimeBy(101); runCurrent()
        assertEquals("heartbeat", fake.commands.last().action)
        assertTrue(fake.commands.last().dirs.isEmpty())
        remote.drive("remote"); runCurrent()
        assertEquals("remote", fake.commands.last().drive)
        assertNull(fake.commands.last().action)
        remote.drive("auto"); runCurrent(); remote.clear(); runCurrent()
        assertEquals("stop", fake.commands.last().action)
        assertEquals("remote", remote.state.value.reply?.telemetry?.drive)
        remote.stop(); runCurrent()
        assertEquals("stop", fake.commands.last().action)
    }
    @Test fun failedAutoHeartbeatStopsAndReconnectsWithoutRestartingAuto() = runTest {
        val fake = Fake(); val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent(); remote.drive("auto"); runCurrent()
        fake.failuresRemaining = 2; advanceTimeBy(101); runCurrent()
        assertTrue(remote.state.value.halted)
        assertEquals("stop", fake.commands.last().action)
        val count = fake.commands.size
        advanceTimeBy(2100); runCurrent()
        assertFalse(remote.state.value.halted)
        assertTrue(fake.commands.drop(count).none { it.drive == "auto" })
        assertEquals("remote", remote.state.value.reply?.telemetry?.drive)
        remote.stop(); runCurrent()
    }
    @Test fun observingAnotherControllersAutoStateDoesNotKeepItsLeaseAlive() = runTest {
        val fake = Fake(); val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent(); fake.drive = "auto"
        advanceTimeBy(301); runCurrent()
        assertTrue(fake.commands.none { it.action == "heartbeat" })
        remote.drive("auto"); runCurrent(); advanceTimeBy(101); runCurrent()
        assertEquals("heartbeat", fake.commands.last().action)
        remote.stop(); runCurrent()
    }
    @Test fun selectingAutoDuringAnInFlightManualReplyStillStartsHeartbeats() = runTest {
        val fake = Fake(); fake.latency = 100
        val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent(); remote.drive("auto")
        advanceTimeBy(501); runCurrent()
        assertTrue(fake.commands.any { it.drive == "auto" })
        assertTrue(fake.commands.any { it.action == "heartbeat" })
        remote.stop(); advanceUntilIdle()
    }
    @Test fun previewRenewsItsLeaseWithoutManualDirectionsAndCalibrationStaysStopped() = runTest {
        val fake = Fake(); val remote = RemoteController(this, fake, "k") { testScheduler.currentTime }
        remote.start(); runCurrent(); remote.drive("preview"); runCurrent()
        advanceTimeBy(101); runCurrent()
        assertEquals("heartbeat", fake.commands.last().action)
        assertFalse(remote.state.value.canDrive(testScheduler.currentTime))
        remote.press("up"); runCurrent(); assertTrue(remote.state.value.touch.isEmpty())
        remote.calibrate(1.5); runCurrent()
        assertEquals("calibrate", fake.commands.last().action)
        assertEquals(1.5, fake.commands.last().calibrationDistance!!, 0.0)
        assertEquals("remote", remote.state.value.reply?.telemetry?.drive)
        advanceTimeBy(101); runCurrent()
        assertEquals("Calibration saved", remote.state.value.notice)
        assertNotEquals("heartbeat", fake.commands.last().action)
        remote.stop(); runCurrent()
    }
}
