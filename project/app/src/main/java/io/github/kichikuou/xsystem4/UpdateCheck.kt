package io.github.kichikuou.xsystem4

import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale

object UpdateCheck {
    private const val API = "https://api.github.com/repos/TomorrowX6/AliceHub"
    private const val PACKAGE_ID = "io.github.alicehub"
    const val STORE_FDROID_INDEX_URL = "https://store.000.moe/fdroid/repo/index-v1.json"
    private const val STORE_FDROID_REPO_BASE = "https://store.000.moe/fdroid/repo/"
    private val releaseTag = Regex("[0-9a-fA-F]{7,40}")
    // versionName of a published APK: "main-<sha>" (builds up to a44b391) or the plain "<sha>" (current CI).
    // Both name the same release, so the prefix is optional here.
    private val fdroidVersionTag = Regex("^(?:main-)?([0-9a-fA-F]{7,40})$", RegexOption.IGNORE_CASE)
    private val fdroidApkTag = Regex("""^AliceHub-([0-9a-fA-F]{7,40})(?:-.+)?\.apk$""", RegexOption.IGNORE_CASE)
    private val buildCommit = Regex("[0-9a-fA-F]{40}")
    private val sha256Pattern = Regex("[0-9a-fA-F]{64}")
    private val sha256SumsLine = Regex("""^([0-9a-fA-F]{64})\s+\*?(.+)$""")
    private const val MAX_SHA256SUMS_BYTES = 256 * 1024
    private const val MAX_SUMS_REDIRECTS = 6

    internal fun extractFdroidReleaseTag(versionName: String, apkName: String = ""): String? {
        fdroidVersionTag.matchEntire(versionName.trim())?.groupValues?.get(1)?.let { return it }
        if (isSafeApkFilename(apkName.trim())) {
            fdroidApkTag.matchEntire(apkName.trim())?.groupValues?.get(1)?.let { return it }
        }
        return null
    }

    data class ReleaseInfo(
        val tag: String,
        val title: String,
        val notes: String,
        val releaseUrl: String,
        val downloadUrls: List<String>,
        val apkName: String,
        val apkSize: Long,
        val sha256: String?
    )

    sealed class CheckResult {
        data class UpdateAvailable(val release: ReleaseInfo) : CheckResult()
        object UpToDate : CheckResult()
        data class Failed(val reason: String?) : CheckResult()
    }

    fun releaseUrl(tag: String) = "https://github.com/TomorrowX6/AliceHub/releases/tag/$tag"

    fun compareUrl(commit: String, tag: String): String? =
        if (buildCommit.matches(commit) && releaseTag.matches(tag)) {
            "$API/compare/$tag...$commit?per_page=1"
        } else null

    fun isBehind(comparison: JSONObject): Boolean = comparison.optString("status") == "behind"

    private fun isSafeApkFilename(name: String): Boolean =
        name.isNotEmpty() &&
            !name.contains('/') &&
            !name.contains('\\') &&
            !name.contains("..") &&
            name.endsWith(".apk", ignoreCase = true)

    fun parseGitHubRelease(json: JSONObject): ReleaseInfo? {
        val tag = json.optString("tag_name").trim()
        if (!releaseTag.matches(tag)) return null

        val title = json.optString("name").trim().ifEmpty { "AliceHub $tag" }
        val notes = (json.opt("body") as? String).orEmpty().trim()
        val htmlUrl = json.optString("html_url").trim()
            .takeIf { it.startsWith("https://") }
            ?: releaseUrl(tag)

        var chosenName = ""
        var chosenUrl = ""
        var chosenSize = 0L
        var chosenSha256: String? = null
        val assets = json.optJSONArray("assets")
        if (assets != null) {
            for (i in 0 until assets.length()) {
                val asset = assets.optJSONObject(i) ?: continue
                val name = asset.optString("name").trim()
                val url = asset.optString("browser_download_url").trim()
                if (!isSafeApkFilename(name) || !url.startsWith("https://")) continue
                val size = asset.optLong("size", 0L).coerceAtLeast(0L)
                val rawDigest = asset.optString("digest").trim()
                val assetSha = rawDigest.removePrefix("sha256:").takeIf {
                    rawDigest.startsWith("sha256:", ignoreCase = true) && sha256Pattern.matches(it)
                }?.lowercase(Locale.ROOT)
                val isPreferred = name.contains("arm64", ignoreCase = true)
                if (chosenUrl.isEmpty() || isPreferred) {
                    chosenName = name
                    chosenUrl = url
                    chosenSize = size
                    chosenSha256 = assetSha
                    if (isPreferred) break
                }
            }
        }

        val apkName = chosenName.ifEmpty { "AliceHub-$tag-arm64-v8a.apk" }
        val urls = if (chosenUrl.isNotEmpty()) listOf(chosenUrl) else emptyList()
        return ReleaseInfo(
            tag = tag,
            title = title,
            notes = notes,
            releaseUrl = htmlUrl,
            downloadUrls = urls,
            apkName = apkName,
            apkSize = chosenSize,
            sha256 = chosenSha256
        )
    }

    fun sha256SumsUrl(tag: String): String? {
        val clean = tag.trim()
        return if (releaseTag.matches(clean)) {
            "https://github.com/TomorrowX6/AliceHub/releases/download/$clean/SHA256SUMS.txt"
        } else null
    }

    fun extractSha256SumsUrl(json: JSONObject): String? {
        val assets = json.optJSONArray("assets") ?: return null
        for (i in 0 until assets.length()) {
            val asset = assets.optJSONObject(i) ?: continue
            val name = asset.optString("name").trim()
            val url = asset.optString("browser_download_url").trim()
            if (name.equals("SHA256SUMS.txt", ignoreCase = true) && url.startsWith("https://")) {
                return url
            }
        }
        return null
    }

    @JvmStatic
    fun parseSha256Sums(content: String, assetName: String): String? {
        val target = assetName.substringAfterLast('/').substringAfterLast('\\').trim()
        if (target.isEmpty()) return null
        for (rawLine in content.lineSequence()) {
            val line = rawLine.trim()
            if (line.isEmpty() || line.startsWith("#")) continue
            val m = sha256SumsLine.matchEntire(line) ?: continue
            val hash = m.groupValues[1].lowercase(Locale.ROOT)
            val fileToken = m.groupValues[2].trim().removePrefix("./")
            val base = fileToken.substringAfterLast('/').substringAfterLast('\\')
            if (fileToken.equals(target, ignoreCase = true) || base.equals(target, ignoreCase = true)) {
                return hash
            }
        }
        return null
    }

    fun fetchSha256ForAsset(
        tag: String,
        apkName: String,
        sumsUrl: String? = null,
        timeoutMs: Int = 5_000
    ): String? {
        val startUrlStr = sumsUrl?.takeIf { it.isNotBlank() } ?: sha256SumsUrl(tag) ?: return null
        return try {
            var currentUrl = URL(startUrlStr)
            if (!AppUpdater.isAllowedUpdateUrl(currentUrl)) return null
            val initialHost = currentUrl.host
            var hops = 0
            while (hops <= MAX_SUMS_REDIRECTS) {
                if (!AppUpdater.isAllowedUpdateUrl(currentUrl, initialHost)) return null
                val conn = currentUrl.openConnection() as HttpURLConnection
                conn.instanceFollowRedirects = false
                conn.connectTimeout = timeoutMs
                conn.readTimeout = timeoutMs
                conn.setRequestProperty("User-Agent", "AliceHub")
                try {
                    val code = conn.responseCode
                    if (code == HttpURLConnection.HTTP_MOVED_PERM ||
                        code == HttpURLConnection.HTTP_MOVED_TEMP ||
                        code == HttpURLConnection.HTTP_SEE_OTHER ||
                        code == 307 ||
                        code == 308
                    ) {
                        val location = conn.getHeaderField("Location") ?: return null
                        currentUrl = URL(currentUrl, location)
                        hops++
                        continue
                    }
                    if (code != HttpURLConnection.HTTP_OK) return null
                    val bytes = conn.inputStream.use { input ->
                        val out = java.io.ByteArrayOutputStream()
                        val buf = ByteArray(8 * 1024)
                        var total = 0
                        while (true) {
                            val n = input.read(buf)
                            if (n <= 0) break
                            total += n
                            if (total > MAX_SHA256SUMS_BYTES) return null
                            out.write(buf, 0, n)
                        }
                        out.toByteArray()
                    }
                    return parseSha256Sums(String(bytes, Charsets.UTF_8), apkName)
                } finally {
                    conn.disconnect()
                }
            }
            null
        } catch (_: Exception) {
            null
        }
    }

    fun parseFdroidIndex(
        json: JSONObject,
        currentVersionCode: Int,
        currentCommit: String,
        lang: String = "zh"
    ): ReleaseInfo? {
        val pkgs = json.optJSONObject("packages")?.optJSONArray(PACKAGE_ID) ?: return null
        var best: JSONObject? = null
        var bestTag: String? = null
        var bestCode = -1
        for (i in 0 until pkgs.length()) {
            val item = pkgs.optJSONObject(i) ?: continue
            val apkName = item.optString("apkName").trim()
            val verName = item.optString("versionName").trim()
            val verCode = item.optInt("versionCode", -1)
            if (!isSafeApkFilename(apkName)) continue
            val tag = extractFdroidReleaseTag(verName, apkName) ?: continue
            if (verCode > bestCode) {
                bestCode = verCode
                best = item
                bestTag = tag
            }
        }
        val pkg = best ?: return null
        val tag = bestTag ?: return null
        if (currentCommit.startsWith(tag, ignoreCase = true)) return null
        if (bestCode <= 0 || bestCode <= currentVersionCode) return null

        val apkName = pkg.optString("apkName").trim()
        val apkSize = pkg.optLong("size", 0L).coerceAtLeast(0L)
        val rawHash = pkg.optString("hash").trim()
        val hashType = pkg.optString("hashType").trim()
        val sha256 = rawHash.takeIf {
            hashType.equals("sha256", ignoreCase = true) && sha256Pattern.matches(it)
        }?.lowercase(Locale.ROOT)

        val notes = extractFdroidWhatsNew(json, lang)
        val mirrorUrl = "$STORE_FDROID_REPO_BASE$apkName"
        val githubUrl = "https://github.com/TomorrowX6/AliceHub/releases/download/$tag/$apkName"
        return ReleaseInfo(
            tag = tag,
            title = "AliceHub $tag",
            notes = notes,
            releaseUrl = releaseUrl(tag),
            downloadUrls = listOf(mirrorUrl, githubUrl),
            apkName = apkName,
            apkSize = apkSize,
            sha256 = sha256
        )
    }

    fun mergeFdroidMirror(release: ReleaseInfo, fdroidJson: JSONObject?): ReleaseInfo {
        val pkgs = fdroidJson?.optJSONObject("packages")?.optJSONArray(PACKAGE_ID) ?: return release
        for (i in 0 until pkgs.length()) {
            val pkg = pkgs.optJSONObject(i) ?: continue
            val verName = pkg.optString("versionName").trim()
            val apkName = pkg.optString("apkName").trim()
            if (!isSafeApkFilename(apkName)) continue
            val pkgTag = extractFdroidReleaseTag(verName, apkName) ?: continue
            if (!pkgTag.equals(release.tag, ignoreCase = true)) continue
            val mirrorUrl = "$STORE_FDROID_REPO_BASE$apkName"
            val mergedUrls = LinkedHashSet<String>().apply {
                add(mirrorUrl)
                addAll(release.downloadUrls)
            }.toList()
            val rawHash = pkg.optString("hash").trim()
            val hashType = pkg.optString("hashType").trim()
            val mirrorSha = rawHash.takeIf {
                hashType.equals("sha256", ignoreCase = true) && sha256Pattern.matches(it)
            }?.lowercase(Locale.ROOT)
            val mirrorSize = pkg.optLong("size", 0L).coerceAtLeast(0L)
            return release.copy(
                downloadUrls = mergedUrls,
                apkSize = if (release.apkSize > 0L) release.apkSize else mirrorSize,
                sha256 = release.sha256 ?: mirrorSha
            )
        }
        return release
    }

    private fun extractFdroidWhatsNew(json: JSONObject, lang: String): String {
        val apps = json.optJSONArray("apps") ?: return ""
        val app = apps.optJSONObject(0) ?: return ""
        val localized = app.optJSONObject("localized") ?: return ""
        val preferred = when {
            lang.startsWith("zh", ignoreCase = true) -> listOf("zh-CN", "en-US", "ja-JP")
            lang.startsWith("ja", ignoreCase = true) -> listOf("ja-JP", "en-US", "zh-CN")
            else -> listOf("en-US", "zh-CN", "ja-JP")
        }
        for (localeKey in preferred) {
            val text = (localized.optJSONObject(localeKey)?.opt("whatsNew") as? String).orEmpty().trim()
            if (text.isNotEmpty()) return text
        }
        return ""
    }

    private fun fetchJson(url: String, timeoutMs: Int = 5_000): JSONObject? {
        val connection = URL(url).openConnection() as HttpURLConnection
        try {
            connection.connectTimeout = timeoutMs
            connection.readTimeout = timeoutMs
            connection.setRequestProperty("User-Agent", "AliceHub")
            connection.setRequestProperty("Accept", "application/vnd.github+json, application/json")
            if (connection.responseCode != HttpURLConnection.HTTP_OK) return null
            return connection.inputStream.bufferedReader().use { JSONObject(it.readText()) }
        } finally {
            connection.disconnect()
        }
    }

    private fun tryFetchJson(url: String, timeoutMs: Int = 5_000): JSONObject? = try {
        fetchJson(url, timeoutMs)
    } catch (_: Exception) {
        null
    }

    fun checkForUpdate(
        currentCommit: String,
        currentVersionCode: Int,
        lang: String = "zh"
    ): CheckResult {
        if (!buildCommit.matches(currentCommit)) return CheckResult.UpToDate

        val ghReleaseJson = tryFetchJson("$API/releases/latest", timeoutMs = 5_000)
        if (ghReleaseJson != null) {
            val parsed = parseGitHubRelease(ghReleaseJson)
            val cmpUrl = parsed?.let { compareUrl(currentCommit, it.tag) }
            val comparison = cmpUrl?.let { tryFetchJson(it, timeoutMs = 5_000) }
            if (parsed != null && comparison != null) {
                if (!isBehind(comparison)) return CheckResult.UpToDate
                var enriched = mergeFdroidMirror(
                    parsed,
                    tryFetchJson(STORE_FDROID_INDEX_URL, timeoutMs = 3_500)
                )
                if (enriched.sha256.isNullOrBlank()) {
                    val ghSha = fetchSha256ForAsset(
                        tag = enriched.tag,
                        apkName = enriched.apkName,
                        sumsUrl = extractSha256SumsUrl(ghReleaseJson),
                        timeoutMs = 5_000
                    )
                    if (!ghSha.isNullOrBlank()) {
                        enriched = enriched.copy(sha256 = ghSha)
                    }
                }
                return CheckResult.UpdateAvailable(enriched)
            }
        }

        // Fallback to self-hosted F-Droid index on Cloudflare R2 when GitHub API is unreachable.
        val fdroidJson = tryFetchJson(STORE_FDROID_INDEX_URL, timeoutMs = 5_000)
        if (fdroidJson != null) {
            val fromStore = parseFdroidIndex(fdroidJson, currentVersionCode, currentCommit, lang)
            return if (fromStore != null) {
                CheckResult.UpdateAvailable(fromStore)
            } else {
                CheckResult.UpToDate
            }
        }

        return CheckResult.Failed("network")
    }

    fun fetchNewRelease(commit: String): String? = try {
        if (!buildCommit.matches(commit)) null else {
            val tag = fetchJson("$API/releases/latest")?.optString("tag_name").orEmpty()
            compareUrl(commit, tag)?.let { url ->
                val comparison = fetchJson(url)
                tag.takeIf { comparison != null && isBehind(comparison) }
            }
        }
    } catch (_: Exception) {
        null
    }
}
