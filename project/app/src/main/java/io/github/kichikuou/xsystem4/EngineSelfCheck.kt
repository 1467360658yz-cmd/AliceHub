package io.github.kichikuou.xsystem4

import android.app.ActivityManager
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioManager
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.GLES20
import android.os.Build
import android.os.Process
import android.os.StatFs
import android.view.InputDevice
import android.view.WindowManager
import java.io.File
import java.io.InputStream
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.zip.ZipFile

/**
 * Comprehensive read-only (plus safe managed-dir I/O probe) engine self-check suite for
 * AliceHub Android. Verifies native engine binaries & ELF/16KB alignment, OpenGL ES 3.0 GPU
 * capabilities, bundled shaders/fonts/System 1-3 assets, storage/permissions/I/O, installed
 * games & boot targets, audio/input/memory health, and active developer overrides.
 */
object EngineSelfCheck {
    enum class Status {
        PASS,
        WARN,
        FAIL
    }

    data class CheckItem(
        val id: String,
        val title: String,
        val status: Status,
        val summary: String,
        val details: String
    )

    data class SelfCheckReport(
        val timestampMs: Long,
        val durationMs: Long,
        val items: List<CheckItem>
    ) {
        val passCount: Int get() = items.count { it.status == Status.PASS }
        val warnCount: Int get() = items.count { it.status == Status.WARN }
        val failCount: Int get() = items.count { it.status == Status.FAIL }
    }

    internal data class ElfInspectResult(
        val validElf: Boolean,
        val is64Bit: Boolean,
        val machine: Int,
        val minLoadAlign: Long,
        val loadSegmentCount: Int,
        val error: String? = null
    ) {
        val machineName: String
            get() = when (machine) {
                183 -> "AArch64"
                40 -> "ARM"
                62 -> "x86_64"
                3 -> "x86"
                else -> "0x${machine.toString(16)}"
            }

        val is16KbAligned: Boolean
            get() = !is64Bit || (loadSegmentCount > 0 && minLoadAlign >= 16384L)
    }

    private val EXPECTED_NATIVE_LIBS = listOf(
        "libSDL2.so",
        "libxsystem4.so",
        "libxsystem35.so",
        "libsystem3.so",
        "libarchive_jni.so"
    )

    private val CORE_SHADERS = listOf(
        "render.v.glsl",
        "render.f.glsl",
        "parts.v.glsl",
        "parts.f.glsl",
        "reign.v.glsl",
        "reign.f.glsl",
        "sprite.f.glsl",
        "copy.f.glsl",
        "fill.f.glsl"
    )

    private val BUNDLED_FONTS = listOf(
        "HanaMinA.ttf",
        "VL-Gothic-Regular.ttf",
        "MTLc3m.ttf",
        "mincho.ttf"
    )

    fun runAll(context: Context): SelfCheckReport {
        val appCtx = context.applicationContext ?: context
        val startMs = System.nanoTime() / 1_000_000L
        val items = listOf(
            checkNativeLibraries(appCtx),
            checkGraphicsAndGles(appCtx),
            checkBundledAssets(appCtx),
            checkStorageAndIo(appCtx),
            checkInstalledGames(appCtx),
            checkAudioInputAndMemory(appCtx),
            checkDeveloperOverrides(appCtx)
        )
        val elapsed = maxOf(1L, (System.nanoTime() / 1_000_000L) - startMs)
        return SelfCheckReport(
            timestampMs = System.currentTimeMillis(),
            durationMs = elapsed,
            items = items
        )
    }

    internal fun inspectElfHeader(bytes: ByteArray): ElfInspectResult {
        if (bytes.size < 64) {
            return ElfInspectResult(false, false, 0, 0L, 0, "file too small (${bytes.size} B)")
        }
        if (bytes[0] != 0x7f.toByte() || bytes[1] != 'E'.code.toByte() ||
            bytes[2] != 'L'.code.toByte() || bytes[3] != 'F'.code.toByte()
        ) {
            return ElfInspectResult(false, false, 0, 0L, 0, "invalid ELF magic")
        }
        val eiClass = bytes[4].toInt() and 0xFF
        val eiData = bytes[5].toInt() and 0xFF
        val order = if (eiData == 2) ByteOrder.BIG_ENDIAN else ByteOrder.LITTLE_ENDIAN
        val buf = ByteBuffer.wrap(bytes).order(order)
        val is64 = eiClass == 2
        if (eiClass != 1 && eiClass != 2) {
            return ElfInspectResult(false, false, 0, 0L, 0, "unsupported ELF class=$eiClass")
        }
        val machine = buf.getShort(18).toInt() and 0xFFFF
        val phoff: Long
        val phentsize: Int
        val phnum: Int
        if (is64) {
            phoff = buf.getLong(32)
            phentsize = buf.getShort(54).toInt() and 0xFFFF
            phnum = buf.getShort(56).toInt() and 0xFFFF
        } else {
            phoff = buf.getInt(28).toLong() and 0xFFFFFFFFL
            phentsize = buf.getShort(42).toInt() and 0xFFFF
            phnum = buf.getShort(44).toInt() and 0xFFFF
        }
        var minAlign = Long.MAX_VALUE
        var loadCount = 0
        if (phoff > 0 && phentsize >= (if (is64) 56 else 32) && phnum in 1..128) {
            for (i in 0 until phnum) {
                val off = phoff + i.toLong() * phentsize
                if (off < 0 || off + phentsize > bytes.size) break
                val pType = buf.getInt(off.toInt())
                if (pType == 1) { // PT_LOAD
                    loadCount++
                    val align = if (is64) {
                        buf.getLong((off + 48).toInt())
                    } else {
                        buf.getInt((off + 28).toInt()).toLong() and 0xFFFFFFFFL
                    }
                    if (align in 1 until minAlign) {
                        minAlign = align
                    }
                }
            }
        }
        if (loadCount == 0) minAlign = 0L
        return ElfInspectResult(
            validElf = true,
            is64Bit = is64,
            machine = machine,
            minLoadAlign = minAlign,
            loadSegmentCount = loadCount
        )
    }

    private fun checkNativeLibraries(context: Context): CheckItem {
        val nativeDirPath = context.applicationInfo?.nativeLibraryDir
        val nativeDir = nativeDirPath?.let { File(it) }
        val apkPath = context.applicationInfo?.sourceDir
        val details = StringBuilder()
        details.append("nativeLibraryDir: ").append(nativeDirPath ?: "(none)").append('\n')
        details.append("SUPPORTED_ABIS  : ").append(Build.SUPPORTED_ABIS.joinToString(", "))
            .append(" | process64Bit=").append(Process.is64Bit()).append('\n')

        var foundCount = 0
        var missingCount = 0
        var alignWarnCount = 0
        var corruptCount = 0

        val zipFile = try {
            apkPath?.let { File(it) }?.takeIf { it.isFile }?.let { ZipFile(it) }
        } catch (_: Throwable) {
            null
        }
        try {
            for (libName in EXPECTED_NATIVE_LIBS) {
                val diskFile = nativeDir?.let { File(it, libName) }?.takeIf { it.isFile }
                if (diskFile != null) {
                    foundCount++
                    val head = readHeadBytes(diskFile, 4096)
                    val elf = inspectElfHeader(head)
                    val sizeKb = diskFile.length() / 1024L
                    if (!elf.validElf) {
                        corruptCount++
                        details.append("[FAIL] ").append(libName).append(": ").append(elf.error).append('\n')
                    } else {
                        val alignOk = elf.is16KbAligned
                        if (!alignOk) alignWarnCount++
                        details.append(if (alignOk) "[PASS] " else "[WARN] ")
                            .append(libName).append(" (").append(sizeKb).append(" KB, ")
                            .append(elf.machineName)
                            .append(", PT_LOAD align=").append(elf.minLoadAlign).append(" B)\n")
                    }
                } else if (zipFile != null) {
                    val matchedEntry = Build.SUPPORTED_ABIS.firstNotNullOfOrNull { abi ->
                        zipFile.getEntry("lib/$abi/$libName")
                    }
                    if (matchedEntry != null) {
                        foundCount++
                        val head = zipFile.getInputStream(matchedEntry).use { readHeadStream(it, 4096) }
                        val elf = inspectElfHeader(head)
                        val sizeKb = matchedEntry.size / 1024L
                        if (!elf.validElf) {
                            corruptCount++
                            details.append("[FAIL] ").append(matchedEntry.name).append(": ").append(elf.error).append('\n')
                        } else {
                            val alignOk = elf.is16KbAligned
                            if (!alignOk) alignWarnCount++
                            details.append(if (alignOk) "[PASS] " else "[WARN] ")
                                .append(matchedEntry.name).append(" [APK] (").append(sizeKb).append(" KB, ")
                                .append(elf.machineName)
                                .append(", PT_LOAD align=").append(elf.minLoadAlign).append(" B)\n")
                        }
                    } else {
                        missingCount++
                        details.append("[MISS] ").append(libName).append(" not found in nativeLibraryDir or APK\n")
                    }
                } else {
                    missingCount++
                    details.append("[MISS] ").append(libName).append(" not found\n")
                }
            }
        } finally {
            try {
                zipFile?.close()
            } catch (_: Throwable) {
            }
        }

        // Safe main-process probe for libarchive_jni only (never load colliding game engines into UI process).
        val archiveLoadState = try {
            System.loadLibrary("archive_jni")
            "loaded OK"
        } catch (t: Throwable) {
            "unavailable (${t.javaClass.simpleName}: ${t.message?.take(80)})"
        }
        details.append("archive_jni runtime probe: ").append(archiveLoadState)

        val status = when {
            corruptCount > 0 -> Status.FAIL
            missingCount > 0 && foundCount == 0 -> Status.WARN
            missingCount > 0 || alignWarnCount > 0 -> Status.WARN
            else -> Status.PASS
        }
        val summary = when {
            corruptCount > 0 -> "$corruptCount ELF corrupted, $foundCount/${EXPECTED_NATIVE_LIBS.size} found"
            missingCount > 0 -> "$foundCount/${EXPECTED_NATIVE_LIBS.size} libs found ($missingCount missing)"
            alignWarnCount > 0 -> "$foundCount/${EXPECTED_NATIVE_LIBS.size} libs valid ($alignWarnCount <16KB align)"
            else -> "$foundCount/${EXPECTED_NATIVE_LIBS.size} libs valid · 16KB aligned"
        }
        return CheckItem(
            id = "native_libs",
            title = context.getString(R.string.dev_check_native_libs),
            status = status,
            summary = summary,
            details = details.toString().trimEnd()
        )
    }

    private fun checkGraphicsAndGles(context: Context): CheckItem {
        val details = StringBuilder()
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val glesReq = am?.deviceConfigurationInfo?.reqGlEsVersion ?: 0
        val glesMajor = (glesReq ushr 16) and 0xFFFF
        val glesMinor = glesReq and 0xFFFF
        details.append("Reported GLES   : ").append(glesMajor).append('.').append(glesMinor)
            .append(" (0x").append(glesReq.toString(16)).append(")\n")

        val dm = context.resources.displayMetrics
        val wm = context.getSystemService(Context.WINDOW_SERVICE) as? WindowManager
        @Suppress("DEPRECATION")
        val refreshHz = runCatching { wm?.defaultDisplay?.refreshRate }.getOrNull()
        details.append("Display         : ").append(dm.widthPixels).append('x').append(dm.heightPixels)
            .append(" @ ").append(String.format(Locale.US, "%.1f", dm.density)).append("x")
        if (refreshHz != null && refreshHz > 0f) {
            details.append(" · ").append(String.format(Locale.US, "%.1f Hz", refreshHz))
        }
        details.append('\n')

        var vendor = ""
        var renderer = ""
        var version = ""
        var glsl = ""
        var maxTex = 0
        var maxRb = 0
        var khrDebug = false
        var probeError: String? = null

        var display = EGL14.EGL_NO_DISPLAY
        var eglContext = EGL14.EGL_NO_CONTEXT
        var surface = EGL14.EGL_NO_SURFACE
        try {
            display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
            if (display == null || display == EGL14.EGL_NO_DISPLAY) {
                probeError = "eglGetDisplay failed"
            } else {
                val maj = IntArray(1)
                val min = IntArray(1)
                if (!EGL14.eglInitialize(display, maj, 0, min, 0)) {
                    probeError = "eglInitialize failed"
                } else {
                    val cfgAttrs = intArrayOf(
                        EGL14.EGL_RENDERABLE_TYPE, 0x00000040, // EGL_OPENGL_ES3_BIT_KHR
                        EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                        EGL14.EGL_RED_SIZE, 8,
                        EGL14.EGL_GREEN_SIZE, 8,
                        EGL14.EGL_BLUE_SIZE, 8,
                        EGL14.EGL_ALPHA_SIZE, 8,
                        EGL14.EGL_NONE
                    )
                    val configs = arrayOfNulls<EGLConfig>(1)
                    val numCfg = IntArray(1)
                    var ok = EGL14.eglChooseConfig(display, cfgAttrs, 0, configs, 0, 1, numCfg, 0) && numCfg[0] > 0
                    var clientVer = 3
                    if (!ok) {
                        cfgAttrs[1] = EGL14.EGL_OPENGL_ES2_BIT
                        ok = EGL14.eglChooseConfig(display, cfgAttrs, 0, configs, 0, 1, numCfg, 0) && numCfg[0] > 0
                        clientVer = 2
                    }
                    val chosen = configs[0]
                    if (!ok || chosen == null) {
                        probeError = "eglChooseConfig failed"
                    } else {
                        val ctxAttrs = intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, clientVer, EGL14.EGL_NONE)
                        eglContext = EGL14.eglCreateContext(display, chosen, EGL14.EGL_NO_CONTEXT, ctxAttrs, 0)
                        val surfAttrs = intArrayOf(EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE)
                        surface = EGL14.eglCreatePbufferSurface(display, chosen, surfAttrs, 0)
                        if (eglContext == null || eglContext == EGL14.EGL_NO_CONTEXT ||
                            surface == null || surface == EGL14.EGL_NO_SURFACE
                        ) {
                            probeError = "eglCreateContext/PbufferSurface failed"
                        } else if (!EGL14.eglMakeCurrent(display, surface, surface, eglContext)) {
                            probeError = "eglMakeCurrent failed"
                        } else {
                            vendor = GLES20.glGetString(GLES20.GL_VENDOR).orEmpty()
                            renderer = GLES20.glGetString(GLES20.GL_RENDERER).orEmpty()
                            version = GLES20.glGetString(GLES20.GL_VERSION).orEmpty()
                            glsl = GLES20.glGetString(GLES20.GL_SHADING_LANGUAGE_VERSION).orEmpty()
                            val exts = GLES20.glGetString(GLES20.GL_EXTENSIONS).orEmpty()
                            khrDebug = exts.contains("GL_KHR_debug")
                            val tmp = IntArray(1)
                            GLES20.glGetIntegerv(GLES20.GL_MAX_TEXTURE_SIZE, tmp, 0)
                            maxTex = tmp[0]
                            GLES20.glGetIntegerv(GLES20.GL_MAX_RENDERBUFFER_SIZE, tmp, 0)
                            maxRb = tmp[0]
                        }
                    }
                }
            }
        } catch (t: Throwable) {
            probeError = "${t.javaClass.simpleName}: ${t.message}"
        } finally {
            try {
                if (display != null && display != EGL14.EGL_NO_DISPLAY) {
                    EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
                    if (surface != null && surface != EGL14.EGL_NO_SURFACE) {
                        EGL14.eglDestroySurface(display, surface)
                    }
                    if (eglContext != null && eglContext != EGL14.EGL_NO_CONTEXT) {
                        EGL14.eglDestroyContext(display, eglContext)
                    }
                    EGL14.eglTerminate(display)
                }
            } catch (_: Throwable) {
            }
        }

        if (probeError == null && version.isNotBlank()) {
            details.append("GL_VENDOR       : ").append(vendor).append('\n')
            details.append("GL_RENDERER     : ").append(renderer).append('\n')
            details.append("GL_VERSION      : ").append(version).append('\n')
            details.append("GLSL_VERSION    : ").append(glsl).append('\n')
            details.append("MAX_TEX / RB    : ").append(maxTex).append(" / ").append(maxRb).append('\n')
            details.append("GL_KHR_debug    : ").append(if (khrDebug) "supported" else "unavailable")
        } else {
            details.append("EGL Probe       : ").append(probeError ?: "unavailable")
        }

        val hasEs3 = glesMajor >= 3 || version.contains("ES 3.")
        val status = when {
            probeError != null -> if (glesMajor >= 3) Status.WARN else Status.WARN
            !hasEs3 -> Status.FAIL
            maxTex in 1 until 2048 -> Status.WARN
            else -> Status.PASS
        }
        val summary = when {
            probeError != null -> "GLES $glesMajor.$glesMinor (EGL probe skipped: ${probeError.take(48)})"
            !hasEs3 -> "$renderer · $version (requires GLES 3.0+)"
            else -> "$renderer · $version (MaxTex ${maxTex}px)"
        }
        return CheckItem(
            id = "graphics_gles",
            title = context.getString(R.string.dev_check_graphics),
            status = status,
            summary = summary,
            details = details.toString().trimEnd()
        )
    }

    private fun checkBundledAssets(context: Context): CheckItem {
        val am = context.assets
        val details = StringBuilder()

        val shaderFiles = runCatching { am.list("shaders")?.toList().orEmpty() }.getOrDefault(emptyList())
        val missingShaders = CORE_SHADERS.filterNot { it in shaderFiles }
        details.append("Shaders (assets/shaders): ").append(shaderFiles.size).append(" files")
        if (missingShaders.isNotEmpty()) {
            details.append(" [MISSING: ").append(missingShaders.joinToString(", ")).append(']')
        }
        details.append('\n')

        val fontFiles = runCatching { am.list("fonts")?.toList().orEmpty() }.getOrDefault(emptyList())
        val missingFonts = ArrayList<String>()
        details.append("Fonts (assets/fonts)    : ").append(fontFiles.size).append(" files\n")
        for (font in BUNDLED_FONTS) {
            val readable = runCatching {
                am.open("fonts/$font").use { input -> input.read() >= 0 }
            }.getOrDefault(false)
            if (!readable) {
                missingFonts.add(font)
                details.append("  [MISS] fonts/").append(font).append('\n')
            } else {
                details.append("  [OK]   fonts/").append(font).append('\n')
            }
        }

        val mdaFiles = runCatching { am.list("mda")?.toList().orEmpty() }.getOrDefault(emptyList())
        details.append("System 1-3 MDA (assets/mda): ").append(mdaFiles.size).append(" entries")

        val status = when {
            shaderFiles.isEmpty() && fontFiles.isEmpty() -> Status.WARN
            missingShaders.isNotEmpty() || missingFonts.isNotEmpty() -> Status.FAIL
            mdaFiles.isEmpty() -> Status.WARN
            else -> Status.PASS
        }
        val summary = when {
            shaderFiles.isEmpty() && fontFiles.isEmpty() -> "Assets not bundled in this build"
            missingShaders.isNotEmpty() || missingFonts.isNotEmpty() ->
                "Missing ${missingShaders.size} shaders, ${missingFonts.size} fonts"
            mdaFiles.isEmpty() -> "${shaderFiles.size} shaders · ${fontFiles.size} fonts (mda empty)"
            else -> "${shaderFiles.size} shaders · ${fontFiles.size} fonts · ${mdaFiles.size} mda"
        }
        return CheckItem(
            id = "bundled_assets",
            title = context.getString(R.string.dev_check_assets),
            status = status,
            summary = summary,
            details = details.toString().trimEnd()
        )
    }

    private fun checkStorageAndIo(context: Context): CheckItem {
        val details = StringBuilder()
        val prefersPublic = AppSettings.prefersPublicStorage(context)
        val hasPerm = AppStorage.hasPermission(context)
        val publicRoot = AppStorage.publicRoot(context)
        val activePath = AppStorage.activeDisplayPath(context)
        details.append("Storage Mode    : ").append(if (prefersPublic) "Public (/AliceHub)" else "App Private").append('\n')
        details.append("Storage Perm    : ").append(if (hasPerm) "GRANTED" else "NOT GRANTED").append('\n')
        details.append("Active Root     : ").append(activePath).append('\n')

        val statTarget = publicRoot ?: context.filesDir
        val freeBytes = runCatching { StatFs(statTarget.path).availableBytes }.getOrNull()
        val totalBytes = runCatching { StatFs(statTarget.path).totalBytes }.getOrNull()
        if (freeBytes != null && totalBytes != null) {
            details.append("Disk Space      : free ").append(formatBytes(freeBytes))
                .append(" / total ").append(formatBytes(totalBytes)).append('\n')
        }

        // Real R/W probe strictly inside AliceHub-managed directories (never touch user-linked dirs!).
        val probeTargets = LinkedHashMap<String, File>()
        probeTargets["filesDir"] = context.filesDir
        probeTargets["cacheDir"] = context.cacheDir
        if (publicRoot != null && publicRoot.isDirectory) {
            probeTargets["publicRoot"] = publicRoot
        }
        var ioFailures = 0
        for ((label, dir) in probeTargets) {
            val err = probeDirectoryRw(dir)
            if (err == null) {
                details.append("I/O Probe [").append(label).append("]: OK\n")
            } else {
                ioFailures++
                details.append("I/O Probe [").append(label).append("]: FAIL (").append(err).append(")\n")
            }
        }

        // Check .nomedia marker in managed roots
        val nomediaTarget = publicRoot ?: File(context.filesDir, "games")
        val hasNoMedia = File(nomediaTarget, AppStorage.NOMEDIA).isFile
        details.append(".nomedia Marker : ").append(if (hasNoMedia) "present" else "absent")
            .append(" (").append(nomediaTarget.absolutePath).append(")\n")

        // Check linked external paths (strictly read-only!)
        val linked = LinkedGameStorage.getEntries(context)
        var brokenLinked = 0
        details.append("Linked Paths    : ").append(linked.size)
        if (linked.isNotEmpty()) {
            details.append('\n')
            for (entry in linked) {
                val f = File(entry.path)
                val ok = f.isDirectory && f.canRead()
                if (!ok) brokenLinked++
                details.append(if (ok) "  [OK]   " else "  [WARN] ")
                    .append(entry.type.wire).append(": ").append(entry.path).append('\n')
            }
        }

        val lowDisk = freeBytes != null && freeBytes < 1024L * 1024L * 1024L
        val status = when {
            ioFailures > 0 -> Status.FAIL
            (prefersPublic && !hasPerm) || lowDisk || brokenLinked > 0 -> Status.WARN
            else -> Status.PASS
        }
        val summary = when {
            ioFailures > 0 -> "I/O write probe failed ($ioFailures dir)"
            prefersPublic && !hasPerm -> "Public storage preferred but permission not granted"
            brokenLinked > 0 -> "I/O OK · $brokenLinked linked path(s) inaccessible"
            lowDisk -> "I/O OK · Low free space (${formatBytes(freeBytes ?: 0L)})"
            else -> "I/O OK · Free ${formatBytes(freeBytes ?: 0L)} · ${linked.size} linked"
        }
        return CheckItem(
            id = "storage_io",
            title = context.getString(R.string.dev_check_storage),
            status = status,
            summary = summary,
            details = details.toString().trimEnd()
        )
    }

    private fun probeDirectoryRw(dir: File): String? {
        return try {
            if (!dir.exists() && !dir.mkdirs()) return "mkdirs failed"
            val probe = File(dir, ".alicehub_selfcheck_${System.nanoTime()}.tmp")
            val token = "ALICEHUB_IO_OK_${Process.myPid()}"
            try {
                probe.writeText(token, Charsets.UTF_8)
                val readBack = probe.readText(Charsets.UTF_8)
                if (readBack != token) "readback mismatch" else null
            } finally {
                probe.delete()
            }
        } catch (t: Throwable) {
            "${t.javaClass.simpleName}: ${t.message?.take(80)}"
        }
    }

    private fun checkInstalledGames(context: Context): CheckItem {
        val details = StringBuilder()
        val roots = AppStorage.gameScanRoots(context)
        val seenCanonical = LinkedHashSet<String>()
        val gameDirs = ArrayList<File>()

        for (root in roots) {
            if (!root.isDirectory) continue
            root.listFiles()?.forEach { child ->
                if (child.isDirectory && !child.name.startsWith(".")) {
                    val canon = runCatching { child.canonicalPath }.getOrDefault(child.absolutePath)
                    if (seenCanonical.add(canon)) {
                        gameDirs.add(child)
                    }
                }
            }
        }
        for (entry in LinkedGameStorage.getEntries(context)) {
            val f = File(entry.path)
            if (!f.isDirectory) continue
            if (entry.type == LinkedEntryType.GAME) {
                val canon = runCatching { f.canonicalPath }.getOrDefault(f.absolutePath)
                if (seenCanonical.add(canon)) gameDirs.add(f)
            } else {
                f.listFiles()?.forEach { child ->
                    if (child.isDirectory && !child.name.startsWith(".")) {
                        val canon = runCatching { child.canonicalPath }.getOrDefault(child.absolutePath)
                        if (seenCanonical.add(canon)) gameDirs.add(child)
                    }
                }
            }
        }

        var sys4Count = 0
        var sys3xCount = 0
        var sys13Count = 0
        var unknownCount = 0
        var brokenFonts = 0

        for (dir in gameDirs.sortedBy { it.name.lowercase(Locale.ROOT) }) {
            val fileNames = dir.listFiles()?.mapNotNull { if (it.isFile) it.name else null }.orEmpty()
            val hasDirectSys4Ain = fileNames.any {
                it.endsWith(".ain", ignoreCase = true) && !it.equals("System39.ain", ignoreCase = true)
            }
            val hasSys4BootConfig = !hasDirectSys4Ain && System4BootEntry.bootConfigurations(dir).isNotEmpty()
            val hasChsScript = !hasDirectSys4Ain && !hasSys4BootConfig &&
                fileNames.any { it.equals("chs.tbl", ignoreCase = true) } &&
                fileNames.any {
                    it.endsWith(".chs", ignoreCase = true) && !it.equals("AliceStart.CHS", ignoreCase = true)
                }
            val hasSys4IniOnly = !hasDirectSys4Ain && !hasSys4BootConfig && !hasChsScript && fileNames.any {
                it.endsWith(".ini", ignoreCase = true) || it.equals("AliceStart.CHS", ignoreCase = true)
            }
            val engine = when {
                GameCatalog.isLegacySystem3GameFiles(fileNames) -> {
                    sys13Count++
                    "System 1-3"
                }
                GameCatalog.isSystem3xGameFiles(fileNames) -> {
                    sys3xCount++
                    "System 3.x"
                }
                hasDirectSys4Ain || hasSys4BootConfig || hasChsScript -> {
                    sys4Count++
                    "System 4.x"
                }
                else -> {
                    unknownCount++
                    if (hasSys4IniOnly) "System 4.x (missing script)" else "Unknown/Incomplete"
                }
            }
            val selectedFont = GameFontSettings.getSelectedFontName(context, GameFontSettings.gameKey(context, dir))
            val fontMissing = selectedFont != null && GameFontSettings.resolveFontPath(context, dir) == null
            if (fontMissing) brokenFonts++
            details.append("[").append(engine).append("] ").append(dir.name)
            if (fontMissing) {
                details.append(" [WARN: font missing: ").append(selectedFont).append(']')
            }
            details.append('\n')
        }

        if (gameDirs.isEmpty()) {
            details.append("No installed or linked game directories detected.")
        }

        val status = when {
            unknownCount > 0 || brokenFonts > 0 -> Status.WARN
            else -> Status.PASS
        }
        val summary = if (gameDirs.isEmpty()) {
            "0 games installed"
        } else {
            val extra = buildList {
                if (unknownCount > 0) add("$unknownCount incomplete")
                if (brokenFonts > 0) add("$brokenFonts missing font")
            }.joinToString(", ")
            val counts = "${gameDirs.size} games (Sys4:$sys4Count Sys3.x:$sys3xCount Sys1-3:$sys13Count)"
            if (extra.isNotEmpty()) "$counts · $extra" else counts
        }
        return CheckItem(
            id = "installed_games",
            title = context.getString(R.string.dev_check_games),
            status = status,
            summary = summary,
            details = details.toString().trimEnd()
        )
    }

    private fun checkAudioInputAndMemory(context: Context): CheckItem {
        val details = StringBuilder()

        // Audio
        val audio = context.getSystemService(Context.AUDIO_SERVICE) as? AudioManager
        val sampleRate = audio?.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE) ?: "unknown"
        val framesPerBuf = audio?.getProperty(AudioManager.PROPERTY_OUTPUT_FRAMES_PER_BUFFER) ?: "unknown"
        val pm = context.packageManager
        val lowLatency = pm.hasSystemFeature(PackageManager.FEATURE_AUDIO_LOW_LATENCY)
        val proAudio = pm.hasSystemFeature(PackageManager.FEATURE_AUDIO_PRO)
        details.append("Audio           : ").append(sampleRate).append(" Hz / ")
            .append(framesPerBuf).append(" frames | lowLatency=").append(lowLatency)
            .append(" proAudio=").append(proAudio).append('\n')

        // Input devices
        val pads = ArrayList<String>()
        var keyboards = 0
        var mice = 0
        runCatching {
            for (id in InputDevice.getDeviceIds()) {
                val dev = InputDevice.getDevice(id) ?: continue
                if (dev.isVirtual) continue
                val src = dev.sources
                if ((src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
                    (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                ) {
                    pads.add(dev.name ?: "Gamepad#$id")
                }
                if ((src and InputDevice.SOURCE_KEYBOARD) == InputDevice.SOURCE_KEYBOARD &&
                    dev.keyboardType == InputDevice.KEYBOARD_TYPE_ALPHABETIC
                ) {
                    keyboards++
                }
                if ((src and InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE) {
                    mice++
                }
            }
        }
        details.append("Input Devices   : gamepads=").append(pads.size)
        if (pads.isNotEmpty()) {
            details.append(" (").append(pads.joinToString(", ")).append(')')
        }
        details.append(", keyboards=").append(keyboards).append(", mice=").append(mice).append('\n')

        // Memory & processes
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        var memValid = false
        if (am != null) {
            am.getMemoryInfo(memInfo)
            memValid = memInfo.totalMem > 0L
        }
        val rt = Runtime.getRuntime()
        val heapUsed = rt.totalMemory() - rt.freeMemory()
        val heapMax = rt.maxMemory()
        if (memValid) {
            details.append("System RAM      : avail ").append(formatBytes(memInfo.availMem))
                .append(" / total ").append(formatBytes(memInfo.totalMem))
                .append(" | lowMem=").append(memInfo.lowMemory).append('\n')
        }
        details.append("UI Process Heap : ").append(formatBytes(heapUsed))
            .append(" / max ").append(formatBytes(heapMax)).append('\n')

        val gamePids = DeveloperLogger.findGameProcessPids(context)
        details.append(":game Process   : ")
            .append(if (gamePids.isEmpty()) "stopped" else "running (pids=${gamePids.joinToString(",")})").append('\n')

        val latestErr = ErrorReportKit.findLatestErrorLogFile(context)
        val fullLogStats = DeveloperLogger.stats(context)
        details.append("Error Log       : ").append(latestErr?.name ?: "none").append('\n')
        details.append("Full Debug Log  : ").append(formatBytes(fullLogStats.totalBytes))
            .append(" (").append(fullLogStats.activeLines).append(" lines)")

        val status = if (memValid && memInfo.lowMemory) Status.WARN else Status.PASS
        val ramPart = if (memValid) "RAM ${formatBytes(memInfo.availMem)}/${formatBytes(memInfo.totalMem)}" else "Heap ${formatBytes(heapMax)}"
        val summary = "${sampleRate}Hz · $ramPart · ${pads.size} gamepad(s)"
        return CheckItem(
            id = "audio_input_memory",
            title = context.getString(R.string.dev_check_runtime_env),
            status = status,
            summary = summary,
            details = details.toString().trimEnd()
        )
    }

    private fun checkDeveloperOverrides(context: Context): CheckItem {
        val cfg = DeveloperConfig.load(context)
        val tags = cfg.activeOverrideTags()
        val details = buildString {
            append("Full Log        : ").append(cfg.fullLogEnabled).append('\n')
            append("SDL Verbose     : ").append(cfg.sdlVerboseLog).append('\n')
            append("GLES KHR_debug  : ").append(cfg.glesDebugEnabled).append('\n')
            append("Resume Trace    : ").append(cfg.resumeTraceEnabled).append('\n')
            append("Sys4 Echo Msg   : ").append(cfg.xsystem4EchoMessages).append('\n')
            append("Sys3.5 Debug Lv : ").append(cfg.xsystem35DebugLevel)
                .append(" (effective=").append(cfg.effectiveXsystem35DebugLevel()).append(")\n")
            append("Perf HUD / Touch: ").append(cfg.showPerfHud).append(" / ").append(cfg.showTouchDebug).append('\n')
            append("Force RGBA FBO  : ").append(cfg.forceRgbaFbo).append('\n')
            append("VSync Override  : ").append(cfg.vsyncOverride).append('\n')
            append("Audio Override  : ").append(cfg.audioDriverOverride).append('\n')
            append("Sys3.5 Renderer : ").append(cfg.sys35RendererOverride).append('\n')
            append("Sys4 Save Fmt   : ").append(cfg.sys4SaveFormatOverride).append('\n')
            append("Extra CLI Args  : ").append(cfg.extraEngineArgs.ifBlank { "(none)" })
        }
        val riskyOverride = cfg.forceRgbaFbo ||
            cfg.vsyncOverride != DeveloperConfig.VSYNC_AUTO ||
            cfg.audioDriverOverride != DeveloperConfig.AUDIO_AUTO ||
            cfg.sys35RendererOverride != DeveloperConfig.RENDERER_AUTO ||
            cfg.sys4SaveFormatOverride != DeveloperConfig.SAVE_FORMAT_RSM ||
            cfg.extraEngineArgs.isNotBlank()
        return CheckItem(
            id = "dev_overrides",
            title = context.getString(R.string.dev_check_overrides),
            status = if (riskyOverride) Status.WARN else Status.PASS,
            summary = if (tags.isEmpty()) "All defaults (clean)" else "Active: ${tags.joinToString(", ")}",
            details = details
        )
    }

    fun formatReportText(report: SelfCheckReport): String {
        val ts = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(Date(report.timestampMs))
        return buildString {
            append("============================================================\n")
            append("AliceHub Engine Self-Check Report\n")
            append("============================================================\n")
            append("Timestamp : ").append(ts).append('\n')
            append("Duration  : ").append(report.durationMs).append(" ms\n")
            append("Summary   : PASS=").append(report.passCount)
                .append(" WARN=").append(report.warnCount)
                .append(" FAIL=").append(report.failCount).append('\n')
            append("============================================================\n\n")
            for ((index, item) in report.items.withIndex()) {
                append('[').append(item.status.name).append("] ")
                    .append(index + 1).append(". ").append(item.title).append('\n')
                append("Summary: ").append(item.summary).append('\n')
                for (line in item.details.lineSequence()) {
                    append("  ").append(line).append('\n')
                }
                append('\n')
            }
        }.trimEnd()
    }

    internal fun formatBytes(bytes: Long): String {
        if (bytes < 1024L) return "$bytes B"
        val kb = bytes / 1024.0
        if (kb < 1024.0) return String.format(Locale.US, "%.1f KB", kb)
        val mb = kb / 1024.0
        if (mb < 1024.0) return String.format(Locale.US, "%.1f MB", mb)
        return String.format(Locale.US, "%.2f GB", mb / 1024.0)
    }

    private fun readHeadBytes(file: File, maxBytes: Int): ByteArray {
        return try {
            RandomAccessFile(file, "r").use { raf ->
                val n = minOf(file.length(), maxBytes.toLong()).toInt().coerceAtLeast(0)
                val out = ByteArray(n)
                raf.readFully(out)
                out
            }
        } catch (_: Throwable) {
            ByteArray(0)
        }
    }

    private fun readHeadStream(input: InputStream, maxBytes: Int): ByteArray {
        val buf = ByteArray(maxBytes)
        var off = 0
        while (off < maxBytes) {
            val n = input.read(buf, off, maxBytes - off)
            if (n <= 0) break
            off += n
        }
        return if (off == maxBytes) buf else buf.copyOf(off)
    }
}
