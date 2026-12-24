package io.github.kichikuou.xsystem4

import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URI
import java.net.URL
import java.nio.charset.StandardCharsets
import java.util.concurrent.ConcurrentHashMap

/**
 * JNI bridge for xsystem4's HTTPDownloader HLL on Android.
 *
 * Preserves exact raw response bytes (e.g. GBK/SJIS payloads from Rance 10 MOD
 * endpoints such as rance10sns.cn) without UTF-8 transcoding, enforces bounded
 * connect/read timeouts and body size limits, and supports immediate request
 * cancellation from HTTPDownloader.Stop().
 */
internal object HttpDownloaderBridge {
    private const val CONNECT_TIMEOUT_MS = 5_000
    private const val READ_TIMEOUT_MS = 12_000
    private const val MAX_RESPONSE_BYTES = 16 * 1024 * 1024
    private const val MAX_REDIRECTS = 5

    private val activeConnections = ConcurrentHashMap<Int, HttpURLConnection>()
    private val cancelledIds = ConcurrentHashMap.newKeySet<Int>()

    @JvmStatic
    fun request(reqId: Int, urlBytes: ByteArray?, postBody: ByteArray?): ByteArray? {
        if (urlBytes == null || urlBytes.isEmpty()) return null
        if (cancelledIds.remove(reqId)) return null

        var currentUrl = String(urlBytes, StandardCharsets.UTF_8)
        var method = if (postBody != null) "POST" else "GET"
        var body = postBody

        try {
            for (hop in 0..MAX_REDIRECTS) {
                if (cancelledIds.contains(reqId)) return null
                val uri = try {
                    URI(currentUrl)
                } catch (_: Exception) {
                    return null
                }
                val scheme = uri.scheme?.lowercase() ?: return null
                if (scheme != "http" && scheme != "https") return null

                val conn = (URL(currentUrl).openConnection() as? HttpURLConnection) ?: return null
                activeConnections[reqId] = conn
                if (cancelledIds.contains(reqId)) {
                    activeConnections.remove(reqId, conn)
                    try {
                        conn.disconnect()
                    } catch (_: Throwable) {
                    }
                    return null
                }

                try {
                    conn.connectTimeout = CONNECT_TIMEOUT_MS
                    conn.readTimeout = READ_TIMEOUT_MS
                    conn.useCaches = false
                    conn.instanceFollowRedirects = false
                    conn.requestMethod = method
                    conn.setRequestProperty("User-Agent", "AliceHub")
                    if (method == "POST") {
                        val payload = body ?: ByteArray(0)
                        conn.doOutput = true
                        conn.setRequestProperty("Content-Type", "application/x-www-form-urlencoded")
                        conn.setFixedLengthStreamingMode(payload.size)
                        conn.outputStream.use { out ->
                            if (payload.isNotEmpty()) {
                                out.write(payload)
                            }
                            out.flush()
                        }
                    }

                    val code = conn.responseCode
                    if (code in 301..303 || code == 307 || code == 308) {
                        val location = conn.getHeaderField("Location") ?: return null
                        if (hop == MAX_REDIRECTS) return null
                        currentUrl = uri.resolve(location).toString()
                        if (code == 301 || code == 302 || code == 303) {
                            method = "GET"
                            body = null
                        }
                        continue
                    }

                    if (code !in 200..299) {
                        return null
                    }

                    val out = ByteArrayOutputStream()
                    val buf = ByteArray(8192)
                    var total = 0
                    conn.inputStream.use { input ->
                        while (true) {
                            if (cancelledIds.contains(reqId)) return null
                            val n = input.read(buf)
                            if (n < 0) break
                            if (n > 0) {
                                total += n
                                if (total > MAX_RESPONSE_BYTES) return null
                                out.write(buf, 0, n)
                            }
                        }
                    }
                    return if (cancelledIds.contains(reqId)) null else out.toByteArray()
                } finally {
                    activeConnections.remove(reqId, conn)
                    try {
                        conn.disconnect()
                    } catch (_: Throwable) {
                    }
                }
            }
            return null
        } catch (_: Throwable) {
            return null
        } finally {
            cancelledIds.remove(reqId)
        }
    }

    @JvmStatic
    fun cancel(reqId: Int) {
        cancelledIds.add(reqId)
        val conn = activeConnections.remove(reqId)
        if (conn != null) {
            try {
                conn.disconnect()
            } catch (_: Throwable) {
            }
        }
    }
}
