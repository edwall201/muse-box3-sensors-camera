// SPDX-License-Identifier: Apache-2.0
package com.muse.box3.data

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit
import okhttp3.*
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.RequestBody.Companion.toRequestBody
import org.json.JSONObject
import java.io.IOException
import java.util.concurrent.TimeUnit
import kotlin.coroutines.resumeWithException

interface BridgeService { suspend fun send(command: RemoteCommand): RemoteReply }

fun httpError(code: Int, body: String): String = when (code) {
    401 -> "Wrong BOX-3 web password (HTTP 401). Check Settings."
    403 -> "Wrong remote key or access denied (HTTP 403)."
    404 -> "Not found (HTTP 404). The feature or photo may be unavailable."
    503 -> body.take(300).ifBlank { "BOX-3 is busy (HTTP 503). Try again shortly." }
    else -> "HTTP $code" + body.take(120).let { if (it.isBlank()) "" else ": $it" }
}

class Services(val config: Config, val client: OkHttpClient = defaultClient()) : BridgeService {
    private val boxSlots = Semaphore(2)
    private fun box(path: String, post: Boolean = false): Request = Request.Builder()
        .url(baseUrl(config.boxHost).newBuilder().addPathSegments(path).build())
        .header("Authorization", Credentials.basic("box3", config.password)).apply {
            if (post) { header("X-BOX3", "1"); post(ByteArray(0).toRequestBody()) }
        }.build()

    suspend fun status(): Status = boxSlots.withPermit { Status.parse(JSONObject(String(bytes(box("status"), 8_000)))) }
    suspend fun photo(): ByteArray = boxSlots.withPermit {
        bytes(box("photo.jpg"), 25_000).also { require(it.size >= 2 && it[0] == 0xff.toByte() && it[1] == 0xd8.toByte()) { "Expected a JPEG photo" } }
    }
    suspend fun light(on: Boolean): Boolean = boxSlots.withPermit {
        val j = JSONObject(String(bytes(box(if (on) "light/on" else "light/off", true), 8_000)))
        j.flag("on") ?: error("Light response has no on/off state")
    }
    override suspend fun send(command: RemoteCommand): RemoteReply {
        if (config.physicalRemote) {
            // A dedicated HTTP task on the BOX-3 keeps camera/I2C waits out
            // of the motor command path. It uses the same BOX-3 credentials.
            val url = baseUrl(config.boxHost).newBuilder().port(config.motorPort).addPathSegments("motor/remote").build()
            val request = box("motor/remote").newBuilder().header("X-BOX3", "1")
                .url(url)
                .post(command.json().toString().toRequestBody("application/json".toMediaType())).build()
            return RemoteReply.parse(JSONObject(String(bytes(request, 2_000))))
        }
        val url = baseUrl(config.bridgeHost).newBuilder().addPathSegments("remote/cmd").build()
        val request = Request.Builder().url(url).post(command.json().toString().toRequestBody("application/json".toMediaType())).build()
        return RemoteReply.parse(JSONObject(String(bytes(request, 2_000))))
    }
    private fun topic(): HttpUrl {
        val topic = config.topic.trim().trim('/')
        require(topic.isNotBlank() && '/' !in topic) { "Set a single ntfy topic in Settings." }
        return baseUrl(config.ntfyServer.ifBlank { "https://ntfy.sh" }, true).newBuilder()
            .addPathSegment(topic).addPathSegment("json").build()
    }
    suspend fun history(): List<Alert> {
        val url = topic().newBuilder().addQueryParameter("poll", "1").addQueryParameter("since", "12h").build()
        return String(bytes(Request.Builder().url(url).build(), 15_000)).lineSequence().mapNotNull(Alert::parse).toList()
    }
    fun stream(since: String?): Flow<Alert> = callbackFlow {
        val url = topic().newBuilder().apply { since?.let { addQueryParameter("since", it) } }.build()
        val call = client.newCall(Request.Builder().url(url).build())
        call.enqueue(object : Callback {
            override fun onFailure(call: Call, e: IOException) { close(e) }
            override fun onResponse(call: Call, response: Response) {
                try {
                    response.use {
                        if (!it.isSuccessful) error(httpError(it.code, it.peekBody(300).string()))
                        val source = it.body?.source() ?: error("Empty ntfy response")
                        while (!source.exhausted()) {
                            val line = source.readUtf8LineStrict(65_536)
                            Alert.parse(line)?.let { message ->
                                check(trySend(message).isSuccess) { "Alert stream consumer fell behind; reconnecting" }
                            }
                        }
                    }
                    close()
                } catch (e: Exception) { close(e) }
            }
        })
        awaitClose { call.cancel() }
    }
    suspend fun attachment(url: String): ByteArray = bytes(Request.Builder().url(baseUrl(url, true)).build(), 20_000)

    suspend fun testBox(): String { status(); return "Connected to BOX-3 (HTTP 200)" }
    suspend fun testBridge(): String {
        val r = send(RemoteCommand(config.remoteKey, action = if (config.physicalRemote) "stop" else null))
        if (config.physicalRemote) return "Connected to L298N motor control; motors stopped"
        return if (r.fresh) "Connected; simulation page open" else "Bridge connected; simulation page not open or telemetry stale"
    }
    suspend fun testNtfy(): String = "Connected; ${history().size} message(s) in the last 12 hours"

    private suspend fun bytes(request: Request, timeout: Long): ByteArray = suspendCancellableCoroutine { continuation ->
        val call = client.newCall(request)
        call.timeout().timeout(timeout, TimeUnit.MILLISECONDS)
        continuation.invokeOnCancellation { call.cancel() }
        call.enqueue(object : Callback {
            override fun onFailure(call: Call, e: IOException) {
                if (continuation.isActive) continuation.resumeWithException(e)
            }
            override fun onResponse(call: Call, response: Response) {
                try {
                    val result = response.use {
                        if (!it.isSuccessful) {
                            val text = it.peekBody(300).string()
                            error(httpError(it.code, text))
                        }
                        val body = it.body ?: error("Empty response")
                        val source = body.source()
                        val sink = okio.Buffer()
                        var total = 0L
                        while (true) {
                            val n = source.read(sink, 8192)
                            if (n == -1L) break
                            total += n
                            require(total <= 8L * 1024 * 1024) { "Response exceeds 8 MB" }
                        }
                        sink.readByteArray()
                    }
                    continuation.resume(result) { _, _, _ -> }
                } catch (e: Exception) {
                    if (continuation.isActive) continuation.resumeWithException(e)
                }
            }
        })
    }
    companion object {
        fun defaultClient() = OkHttpClient.Builder().connectTimeout(8, TimeUnit.SECONDS)
            .readTimeout(100, TimeUnit.SECONDS).writeTimeout(8, TimeUnit.SECONDS)
            .followRedirects(false).followSslRedirects(false).retryOnConnectionFailure(false)
            .addInterceptor { chain ->
                val url = chain.request().url
                require(url.isHttps || localHost(url.host)) { "Unencrypted HTTP is limited to local-network addresses." }
                chain.proceed(chain.request())
            }.build()
    }
}

suspend fun <T> attempt(block: suspend () -> T): Result<T> = try { Result.success(block()) }
catch (e: CancellationException) { throw e }
catch (e: Exception) { Result.failure(e) }
