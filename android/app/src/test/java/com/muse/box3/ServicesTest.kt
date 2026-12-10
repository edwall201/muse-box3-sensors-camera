// SPDX-License-Identifier: Apache-2.0
package com.muse.box3

import com.muse.box3.data.*
import kotlinx.coroutines.async
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.test.runTest
import okhttp3.Credentials
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import org.junit.After
import org.junit.Assert.*
import org.junit.Before
import org.junit.Test

class ServicesTest {
    private lateinit var server: MockWebServer
    @Before fun setup() { server = MockWebServer(); server.start() }
    @After fun close() { server.shutdown() }
    private fun api() = Services(Config(server.url("/").toString(), "secret", server.url("/").toString(), "arrival topic", server.url("/").toString(), "0042"))

    @Test fun boxAuthenticationAndLightHeaderMatchFirmware() = runTest {
        server.enqueue(MockResponse().setBody("{}")); api().status()
        val status = server.takeRequest()
        assertEquals("/status", status.path); assertEquals(Credentials.basic("box3", "secret"), status.getHeader("Authorization"))
        server.enqueue(MockResponse().setBody("""{"on":true}""")); assertTrue(api().light(true))
        val light = server.takeRequest()
        assertEquals("POST", light.method); assertEquals("/light/on", light.path); assertEquals("1", light.getHeader("X-BOX3"))
    }
    @Test fun bridgeBodyContainsOnlyBridgeCredentials() = runTest {
        server.enqueue(MockResponse().setBody("""{"ok":true,"telemetry":{"drive":"remote"},"age_s":0.1}"""))
        assertTrue(api().send(RemoteCommand("0042", setOf("up", "right"))).fresh)
        val request = server.takeRequest()
        assertEquals("/remote/cmd", request.path); assertNull(request.getHeader("Authorization"))
        assertEquals("0042", org.json.JSONObject(request.body.readUtf8()).getString("key"))
    }
    @Test fun physicalRemoteUsesBoxAuthenticationAndNeverTheSimulationBridge() = runTest {
        val config = Config(boxHost = server.url("/").toString(), password = "secret",
            bridgeHost = "192.0.2.1:8765", remoteKey = "unused", physicalRemote = true, motorPort = 54321)
        server.enqueue(MockResponse().setBody("""{"ok":true,"telemetry":{"drive":"remote","state":"PULSE"},"age_s":0}"""))
        val client = Services.defaultClient().newBuilder().addInterceptor { chain ->
            assertEquals(54321, chain.request().url.port)
            chain.proceed(chain.request().newBuilder().url(server.url("/motor/remote")).build())
        }.build()
        assertTrue(Services(config, client).send(RemoteCommand("unused", setOf("up", "left"), 40)).fresh)
        val request = server.takeRequest()
        assertEquals("/motor/remote", request.path)
        assertEquals(Credentials.basic("box3", "secret"), request.getHeader("Authorization"))
        assertEquals("1", request.getHeader("X-BOX3"))
        val body = org.json.JSONObject(request.body.readUtf8())
        assertEquals(40, body.getInt("speed"))
        assertEquals(2, body.getJSONArray("dirs").length())
        assertTrue(Config.from(config.json()).physicalRemote)
        assertFalse(Config.from(org.json.JSONObject("{} ")).physicalRemote)
    }
    @Test fun preservesBusyReasonAndDoesNotFollowRedirectWithPassword() = runTest {
        server.enqueue(MockResponse().setResponseCode(503).setBody("Camera is busy"))
        assertTrue(runCatching { api().status() }.exceptionOrNull()!!.message!!.contains("Camera is busy"))
        server.enqueue(MockResponse().setResponseCode(302).setHeader("Location", "https://example.com/stolen"))
        assertTrue(runCatching { api().status() }.exceptionOrNull()!!.message!!.contains("302"))
        assertEquals(2, server.requestCount)
    }
    @Test fun testingMotorConnectionExplicitlyStopsAnAutoFollower() = runTest {
        val config = Config(boxHost = server.url("/").toString(), password = "secret",
            physicalRemote = true, motorPort = server.port)
        server.enqueue(MockResponse().setBody("""{"ok":true,"telemetry":{"drive":"remote","state":"STOP"},"age_s":0}"""))
        assertTrue(Services(config).testBridge().contains("motors stopped"))
        val body = org.json.JSONObject(server.takeRequest().body.readUtf8())
        assertEquals("stop", body.getString("action"))
        assertEquals(0, body.getJSONArray("dirs").length())
    }
    @Test fun historyAndStreamUseEncodedTopicAndCursor() = runTest {
        server.enqueue(MockResponse().setBody("""{"event":"open"}
{"event":"message","id":"one","message":"Hello","time":100}
"""))
        assertEquals(1, api().history().size)
        val history = server.takeRequest()
        assertTrue(history.path!!.startsWith("/arrival%20topic/json?"))
        assertEquals("12h", history.requestUrl!!.queryParameter("since"))
        server.enqueue(MockResponse().setBody("""{"event":"keepalive"}
{"event":"message","id":"two","time":101}
"""))
        assertEquals("two", api().stream("one").first().id)
        assertEquals("one", server.takeRequest().requestUrl!!.queryParameter("since"))
    }
    @Test fun cancellingPhotoCancelsItsNetworkCall() = runTest {
        server.enqueue(MockResponse().setSocketPolicy(okhttp3.mockwebserver.SocketPolicy.NO_RESPONSE))
        val pending = async { api().photo() }
        testScheduler.runCurrent()
        // Wait only until the server has the request, not for the photo timeout.
        assertNotNull(server.takeRequest(5, java.util.concurrent.TimeUnit.SECONDS))
        pending.cancel(); pending.join()
        assertTrue(pending.isCancelled)
    }
}
