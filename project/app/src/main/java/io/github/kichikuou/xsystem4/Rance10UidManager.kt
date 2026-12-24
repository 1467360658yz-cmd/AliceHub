package io.github.kichikuou.xsystem4

import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.security.SecureRandom
import java.util.Calendar
import java.util.Locale

data class Rance10UidState(
    val uid: String? = null,
    val boundUid: String? = null,
    val hasUidFile: Boolean = false,
    val hasBoundFile: Boolean = false,
    val isLaunchConfigConflict: Boolean = false,
    val isMalformedUidFile: Boolean = false
) {
    val isBoundLocally: Boolean
        get() = uid != null && boundUid != null && uid == boundUid
}

sealed class Rance10UidWriteResult {
    data class Success(val state: Rance10UidState) : Rance10UidWriteResult()
    object InvalidUid : Rance10UidWriteResult()
    object LaunchConfigConflict : Rance10UidWriteResult()
    data class IoFailure(val error: Throwable) : Rance10UidWriteResult()
}

object Rance10UidManager {
    const val UID_FILE_NAME = "AsraTest.ini"
    const val BOUND_FILE_NAME = "AsraBound.ini"
    private const val UID_PREFIX = "DKuid:"
    private const val BOUND_PREFIX = "bound:"
    private const val MAX_UID_LEN = 32
    private const val MAX_READ_BYTES = 64 * 1024

    private val LAUNCH_CONFIG_REGEX = Regex("(?im)^\\s*CodeName\\s*=")
    private val secureRandom = SecureRandom()

    @JvmStatic
    fun normalizeUidInput(raw: String?): String? {
        if (raw == null) return null
        var trimmed = raw.trim()
        if (trimmed.regionMatches(0, UID_PREFIX, 0, UID_PREFIX.length, ignoreCase = true)) {
            trimmed = trimmed.substring(UID_PREFIX.length).trim()
        }
        if (trimmed.isEmpty() || trimmed.length > MAX_UID_LEN) return null
        for (ch in trimmed) {
            if (ch !in '0'..'9') return null
        }
        return trimmed
    }

    @JvmStatic
    fun isLaunchConfigContent(content: String): Boolean {
        val cleaned = stripBom(content)
        val trimmed = cleaned.trimStart()
        if (trimmed.startsWith(UID_PREFIX)) return false
        return LAUNCH_CONFIG_REGEX.containsMatchIn(cleaned)
    }

    @JvmStatic
    fun generateRandomUid(calendar: Calendar = Calendar.getInstance(), randomDigits: IntArray? = null): String {
        val d0 = (randomDigits?.getOrNull(0) ?: secureRandom.nextInt(10)).coerceIn(0, 9)
        val d2 = (randomDigits?.getOrNull(1) ?: secureRandom.nextInt(10)).coerceIn(0, 9)
        val d11 = (randomDigits?.getOrNull(2) ?: secureRandom.nextInt(10)).coerceIn(0, 9)
        val month = calendar.get(Calendar.MONTH) + 1
        val day = calendar.get(Calendar.DAY_OF_MONTH)
        val hour = calendar.get(Calendar.HOUR_OF_DAY)
        return String.format(
            Locale.US,
            "%d0%d49%02d%02d%02d%d",
            d0,
            d2,
            month + 10,
            day + 10,
            hour + 10,
            d11
        )
    }

    @JvmStatic
    fun readState(gameDir: File?): Rance10UidState {
        if (gameDir == null || !gameDir.isDirectory) return Rance10UidState()
        val uidFile = resolveFile(gameDir, UID_FILE_NAME)
        val boundFile = resolveFile(gameDir, BOUND_FILE_NAME)
        val hasUidFile = uidFile.isFile
        val hasBoundFile = boundFile.isFile

        var uid: String? = null
        var isLaunchConfigConflict = false
        var isMalformedUidFile = false

        if (hasUidFile) {
            val content = readSmallText(uidFile)
            if (content == null) {
                isMalformedUidFile = true
            } else {
                val cleaned = stripBom(content)
                val firstLine = firstLineTrimmed(cleaned)
                if (firstLine.startsWith(UID_PREFIX)) {
                    val candidate = firstLine.substring(UID_PREFIX.length).trim()
                    if (isValidDigits(candidate)) {
                        uid = candidate
                    } else {
                        isMalformedUidFile = true
                    }
                } else if (LAUNCH_CONFIG_REGEX.containsMatchIn(cleaned)) {
                    isLaunchConfigConflict = true
                } else {
                    isMalformedUidFile = true
                }
            }
        }

        var boundUid: String? = null
        if (hasBoundFile) {
            val content = readSmallText(boundFile)
            if (content != null) {
                val firstLine = firstLineTrimmed(stripBom(content))
                if (firstLine.startsWith(BOUND_PREFIX)) {
                    val candidate = firstLine.substring(BOUND_PREFIX.length).trim()
                    if (isValidDigits(candidate)) {
                        boundUid = candidate
                    }
                }
            }
        }

        return Rance10UidState(
            uid = uid,
            boundUid = boundUid,
            hasUidFile = hasUidFile,
            hasBoundFile = hasBoundFile,
            isLaunchConfigConflict = isLaunchConfigConflict,
            isMalformedUidFile = isMalformedUidFile
        )
    }

    @JvmStatic
    fun writeUid(gameDir: File, rawInput: String): Rance10UidWriteResult {
        val uid = normalizeUidInput(rawInput) ?: return Rance10UidWriteResult.InvalidUid
        val current = readState(gameDir)
        if (current.isLaunchConfigConflict) {
            return Rance10UidWriteResult.LaunchConfigConflict
        }
        return try {
            val uidFile = resolveFile(gameDir, UID_FILE_NAME)
            writeTextAtomically(uidFile, "$UID_PREFIX$uid")
            val boundFile = resolveFile(gameDir, BOUND_FILE_NAME)
            if (boundFile.isFile && current.boundUid != uid) {
                boundFile.delete()
            }
            Rance10UidWriteResult.Success(readState(gameDir))
        } catch (e: Throwable) {
            Rance10UidWriteResult.IoFailure(e)
        }
    }

    @JvmStatic
    fun generateAndWriteUid(
        gameDir: File,
        calendar: Calendar = Calendar.getInstance(),
        randomDigits: IntArray? = null
    ): Rance10UidWriteResult {
        val uid = generateRandomUid(calendar, randomDigits)
        return writeUid(gameDir, uid)
    }

    @JvmStatic
    fun clearBoundCache(gameDir: File): Rance10UidWriteResult {
        return try {
            val boundFile = resolveFile(gameDir, BOUND_FILE_NAME)
            if (boundFile.isFile && !boundFile.delete()) {
                return Rance10UidWriteResult.IoFailure(IOException("Failed to delete ${boundFile.name}"))
            }
            Rance10UidWriteResult.Success(readState(gameDir))
        } catch (e: Throwable) {
            Rance10UidWriteResult.IoFailure(e)
        }
    }

    @JvmStatic
    fun clearUid(gameDir: File): Rance10UidWriteResult {
        val current = readState(gameDir)
        if (current.isLaunchConfigConflict) {
            return Rance10UidWriteResult.LaunchConfigConflict
        }
        return try {
            val uidFile = resolveFile(gameDir, UID_FILE_NAME)
            if (uidFile.isFile && !uidFile.delete()) {
                return Rance10UidWriteResult.IoFailure(IOException("Failed to delete ${uidFile.name}"))
            }
            val boundFile = resolveFile(gameDir, BOUND_FILE_NAME)
            if (boundFile.isFile && !boundFile.delete()) {
                return Rance10UidWriteResult.IoFailure(IOException("Failed to delete ${boundFile.name}"))
            }
            Rance10UidWriteResult.Success(readState(gameDir))
        } catch (e: Throwable) {
            Rance10UidWriteResult.IoFailure(e)
        }
    }

    private fun resolveFile(gameDir: File, canonicalName: String): File {
        val exact = File(gameDir, canonicalName)
        if (exact.exists()) return exact
        val match = gameDir.listFiles()?.firstOrNull {
            it.isFile && it.name.equals(canonicalName, ignoreCase = true)
        }
        return match ?: exact
    }

    private fun stripBom(text: String): String =
        if (text.startsWith("\uFEFF")) text.substring(1) else text

    private fun firstLineTrimmed(text: String): String {
        val trimmedStart = text.trimStart()
        val newlineIdx = trimmedStart.indexOfAny(charArrayOf('\r', '\n'))
        val line = if (newlineIdx >= 0) trimmedStart.substring(0, newlineIdx) else trimmedStart
        return line.trim()
    }

    private fun isValidDigits(s: String): Boolean {
        if (s.isEmpty() || s.length > MAX_UID_LEN) return false
        for (ch in s) {
            if (ch !in '0'..'9') return false
        }
        return true
    }

    private fun readSmallText(file: File): String? {
        return try {
            val len = file.length()
            if (len < 0L || len > MAX_READ_BYTES.toLong()) return null
            val bytes = file.readBytes()
            String(bytes, Charsets.UTF_8)
        } catch (_: Throwable) {
            null
        }
    }

    private fun writeTextAtomically(dest: File, content: String) {
        val parent = dest.parentFile ?: throw IOException("Missing parent directory")
        val tmp = File(parent, ".${dest.name}.tmp")
        tmp.delete()
        val bytes = content.toByteArray(Charsets.UTF_8)
        FileOutputStream(tmp).use { out ->
            out.write(bytes)
            out.flush()
            try {
                out.fd.sync()
            } catch (_: Throwable) {
            }
        }
        if (!tmp.renameTo(dest)) {
            FileOutputStream(dest).use { out ->
                out.write(bytes)
                out.flush()
                try {
                    out.fd.sync()
                } catch (_: Throwable) {
                }
            }
            tmp.delete()
        }
    }
}
