package io.github.kichikuou.xsystem4

/**
 * JNI bridge for live dialogue text capture across all three engines on Android:
 * - libxsystem4.so (System 4.x VM `_MSG` hook)
 * - libxsystem35.so (System 3.x `texthook` hook)
 * - libsystem3.so (System 1-3 `texthook` hook)
 *
 * Payloads are transferred as raw UTF-8 byte arrays rather than JNI Modified UTF-8
 * strings so astral codepoints never trigger CheckJNI failures.
 */
internal object AiTranslateBridge {
    const val KIND_LINE = 'L'
    const val KIND_FLUSH = 'F'

    data class CapturedChunk(
        val kind: Char,
        val text: String
    )

    data class CapturedBatch(
        val latestSeq: Long,
        val chunks: List<CapturedChunk>
    )

    @JvmStatic
    external fun nativeSetTextCaptureEnabled(enabled: Boolean)

    @JvmStatic
    external fun nativePollCapturedText(afterSeq: Long): ByteArray?

    fun setCaptureEnabled(enabled: Boolean): Boolean = try {
        nativeSetTextCaptureEnabled(enabled)
        true
    } catch (_: Throwable) {
        false
    }

    fun pollCapturedText(afterSeq: Long): CapturedBatch? {
        val raw = try {
            nativePollCapturedText(afterSeq)
        } catch (_: Throwable) {
            null
        } ?: return null
        return parseCapturedPayload(raw)
    }

    fun parseCapturedPayload(bytes: ByteArray): CapturedBatch? {
        if (bytes.isEmpty()) return null
        val text = bytes.toString(Charsets.UTF_8)
        val nl = text.indexOf('\n')
        if (nl <= 0) return null
        val seq = text.substring(0, nl).trim().toLongOrNull() ?: return null
        if (nl + 1 >= text.length) {
            return CapturedBatch(seq, emptyList())
        }
        val body = text.substring(nl + 1)
        val chunks = ArrayList<CapturedChunk>()
        for (record in body.split('\u001E')) {
            if (record.length < 3 || record[1] != '\t') continue
            val kind = record[0]
            val content = record.substring(2).trim()
            if (content.isNotEmpty()) {
                chunks.add(CapturedChunk(kind, content))
            }
        }
        return CapturedBatch(seq, chunks)
    }
}
