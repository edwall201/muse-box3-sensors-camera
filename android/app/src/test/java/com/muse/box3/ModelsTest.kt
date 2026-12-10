// SPDX-License-Identifier: Apache-2.0
package com.muse.box3

import com.muse.box3.data.*
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

class ModelsTest {
    @Test fun cameraCalibrationStatusAndMeasuredDistanceMatchTheFirmwareProtocol() {
        val reply = RemoteReply.parse(JSONObject("""{"ok":true,"age_s":0,"telemetry":{"drive":"preview","dist":1.5},"follow":{"calibration_ready":true,"box_label":"person","calibrated":true,"box_width":0.3},"notice":"Saved"}"""))
        assertTrue(reply.fresh); assertTrue(reply.camera!!.ready); assertTrue(reply.camera.calibrated)
        assertEquals("person", reply.camera.label); assertEquals("Saved", reply.notice)
        val command = RemoteCommand("", action = "calibrate", calibrationDistance = 1.5).json()
        assertEquals(1.5, command.getDouble("distance_m"), 0.0)
        assertEquals(0, command.getJSONArray("dirs").length())
    }
    @Test fun motorPortPersistsAndOlderSettingsUseTheNewDefault() {
        assertEquals(50000, Config.from(JSONObject("{}")).motorPort)
        val config = Config(physicalRemote = true, motorPort = 54321)
        assertEquals(config, Config.from(config.json()))
        for (value in listOf("0", "65536", "12.5", "null", "\"bad\"")) {
            assertEquals(50000, Config.from(JSONObject("{\"motorPort\":$value}")).motorPort)
        }
    }
    @Test fun validatesMotorPortBeforeSavingOrTesting() {
        for (value in listOf("1", "50000", "65535", " 50000 "))
            assertEquals(value.trim().toInt(), parseMotorPort(value))
        for (value in listOf("", "0", "-1", "65536", "1.5", "bad", "999999999999"))
            assertTrue(value, runCatching { parseMotorPort(value) }.isFailure)
    }
    @Test fun missingAndMalformedSensorValuesDoNotLosePresence() {
        val status = Status.parse(JSONObject("""{"presence":{"present":true,"camera":"ok","events":[
            {"event":"arrived","s":4},{"event":"future","s":8},null,{"event":"left"}]},
            "sensors":{"temperature":{"value":"bad"},"humidity":{"value":45,"age_s":2}},"light":{"on":true}}"""))
        assertEquals(true, status.present); assertNull(status.temperature)
        assertEquals(45.0, status.humidity!!.value, .001)
        assertEquals(1, status.events.size); assertEquals(true, status.light)
        assertNull(Status.parse(JSONObject("{}")).present)
        assertTrue(Status.parse(JSONObject("{}")).events.isEmpty())
    }
    @Test fun ntfySkipsOtherEventsAndHandlesMissingAttachments() {
        assertNull(Alert.parse("not json"))
        assertNull(Alert.parse("""{"event":"keepalive"}"""))
        assertNull(Alert.parse("""{"event":"message"}"""))
        val alert = Alert.parse("""{"event":"message","id":"abc","time":100,"attachment":{"type":"image/jpeg","url":"https://ntfy.sh/a.jpg","expires":200}}""")!!
        assertEquals("abc", alert.id); assertEquals("https://ntfy.sh/a.jpg", alert.imageUrl); assertEquals(200L, alert.expires)
    }
    @Test fun remoteBodyMatchesBridgeAndOmitsAbsentOneShots() {
        val json = RemoteCommand("1234", setOf("right", "up", "bogus"), 150).json()
        assertEquals("[\"up\",\"right\"]", json.getJSONArray("dirs").toString())
        assertEquals(100, json.getInt("speed")); assertFalse(json.has("drive")); assertFalse(json.has("action"))
        val reset = RemoteCommand("k", drive = "auto", action = "reset").json()
        assertEquals("auto", reset.getString("drive")); assertEquals("reset", reset.getString("action"))
    }
    @Test fun freshnessRequiresRealRecentTelemetry() {
        assertFalse(RemoteReply.parse(JSONObject("""{"ok":true,"telemetry":null,"age_s":null}""")).fresh)
        assertFalse(RemoteReply.parse(JSONObject("""{"telemetry":{},"age_s":2}""")).fresh)
        assertFalse(RemoteReply.parse(JSONObject("""{"telemetry":{},"age_s":-1}""")).fresh)
        assertTrue(RemoteReply.parse(JSONObject("""{"telemetry":{"dist":null},"age_s":1.5}""")).fresh)
    }
    @Test fun addressesAllowLocalHttpAndRequirePublicHttps() {
        assertEquals("http://192.168.1.50/", baseUrl("192.168.1.50/").toString())
        assertEquals("https://ntfy.sh/", baseUrl("ntfy.sh", true).toString())
        assertEquals("http://[::1]:8765/", baseUrl("http://[::1]:8765").toString())
        for (host in listOf("http://example.com", "http://10.evil.com", "http://user:password@192.168.1.1", "http://192.168.1.1/?x=y")) {
            assertTrue(host, runCatching { baseUrl(host) }.isFailure)
        }
    }
    @Test fun settingsRoundTripPreservesTopicAndPassword() {
        val config = Config("192.168.1.5", "a:b", topic = "private-topic", remoteKey = "0042", demo = true)
        assertEquals(config, Config.from(config.json()))
    }
}
