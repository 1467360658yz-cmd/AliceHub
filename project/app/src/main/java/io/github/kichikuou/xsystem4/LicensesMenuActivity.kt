package io.github.kichikuou.xsystem4

import android.content.Intent
import android.os.Bundle
import android.view.LayoutInflater
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.widget.ArrayAdapter
import android.widget.ListView
import android.widget.TextView

class LicensesMenuActivity : ThemedActivity() {
    data class Entry(
        val displayName: String,
        val fileName: String,
        val url: String,
        val license: String = "",
    )

    companion object {
        @JvmField
        val KNOWN_ENTRIES: List<Entry> = listOf(
            // Core application & bundled engines
            Entry("AliceHub", "AliceHub", "https://github.com/TomorrowX6/AliceHub", "GPL-2.0"),
            Entry("xsystem4", "xsystem4", "https://github.com/nunuhara/xsystem4", "GPL-2.0"),
            Entry("libsys4", "libsys4", "https://github.com/nunuhara/libsys4", "GPL-2.0"),
            Entry("xsystem35", "xsystem35", "https://github.com/kichikuou/xsystem35-sdl2", "GPL-2.0"),
            Entry("system3-sdl2", "system3-sdl2", "https://github.com/kichikuou/system3-sdl2", "GPL-2.0"),

            // Core native & audio/video/archive libraries
            Entry("SDL2", "SDL", "https://www.libsdl.org/", "zlib"),
            Entry("SDL2_mixer", "SDL2_mixer", "https://github.com/libsdl-org/SDL_mixer", "zlib"),
            Entry("SDL2_ttf", "SDL2_ttf", "https://github.com/libsdl-org/SDL_ttf", "zlib"),
            Entry("ymfm", "ymfm", "https://github.com/aaronsgiles/ymfm", "BSD-3-Clause"),
            Entry("dr_mp3", "dr_mp3", "https://github.com/mackron/dr_libs", "MIT-0 / PD"),
            Entry("stb_vorbis", "stb_vorbis", "https://github.com/nothings/stb", "MIT / PD"),
            Entry("minimp3", "minimp3", "https://github.com/lieff/minimp3", "CC0-1.0"),
            Entry("cglm", "cglm", "https://github.com/recp/cglm", "MIT"),
            Entry("FreeType", "freetype", "https://freetype.org/", "FTL / GPL-2.0"),
            Entry("FFmpeg", "FFmpeg", "https://ffmpeg.org/", "LGPL-2.1+"),
            Entry("libarchive", "libarchive", "https://www.libarchive.org/", "BSD-2-Clause"),
            Entry("mbedTLS", "mbedtls", "https://www.trustedfirmware.org/projects/mbed-tls/", "Apache-2.0"),
            Entry("libsmb2", "libsmb2", "https://github.com/sahlberg/libsmb2", "LGPL-2.1"),
            Entry("libnfs", "libnfs", "https://github.com/sahlberg/libnfs", "LGPL-2.1"),
            Entry("libssh2", "libssh2", "https://libssh2.org/", "BSD-3-Clause"),
            Entry("XZ Utils (liblzma)", "xz", "https://tukaani.org/xz/", "0BSD"),
            Entry("zlib", "zlib", "https://zlib.net/", "zlib"),
            Entry("libdeflate", "libdeflate", "https://github.com/ebiggers/libdeflate", "MIT"),
            Entry("libffi", "libffi", "https://sourceware.org/libffi/", "MIT"),
            Entry("libjpeg-turbo", "libjpeg-turbo", "https://libjpeg-turbo.org/", "IJG / BSD-3 / zlib"),
            Entry("libogg", "libogg", "https://xiph.org/ogg/", "BSD-3-Clause"),
            Entry("libopus", "libopus", "https://opus-codec.org/", "BSD-3-Clause"),
            Entry("libpng", "libpng", "http://www.libpng.org/pub/png/libpng.html", "libpng"),
            Entry("libsndfile", "libsndfile", "https://libsndfile.github.io/libsndfile/", "LGPL-2.1"),
            Entry("libvorbis", "libvorbis", "https://xiph.org/vorbis/", "BSD-3-Clause"),
            Entry("libwebp", "libwebp", "https://chromium.googlesource.com/webm/libwebp/", "BSD-3-Clause"),

            // Vendored engine components
            Entry("cJSON", "cJSON", "https://github.com/DaveGamble/cJSON", "MIT"),
            Entry("PL_MPEG", "pl_mpeg", "https://github.com/phoboslab/pl_mpeg", "MIT"),
            Entry("sts_mixer", "sts_mixer", "https://github.com/kieselsteini/sts", "Unlicense"),
            Entry("kvec (klib)", "kvec", "https://github.com/attractivechaos/klib", "MIT"),
            Entry("GARbro (AFAv3)", "GARbro", "https://github.com/morkt/GARbro", "MIT"),
            Entry("MT19937", "MT19937", "http://www.math.sci.hiroshima-u.ac.jp/m-mat/MT/emt.html", "LGPL-2.0+"),
            Entry("wpa_supplicant Base64", "base64", "https://w1.fi/", "BSD-3-Clause"),
            Entry("BSD sys/queue.h", "bsd-queue", "https://www.freebsd.org/", "BSD-3-Clause"),
            Entry("NanoJPEG", "nanojpeg", "https://keyj.emphy.de/nanojpeg/", "MIT"),
            Entry("microui", "microui", "https://github.com/rxi/microui", "MIT"),

            // Android runtime libraries
            Entry("Kotlin Standard Library & Coroutines", "kotlin", "https://kotlinlang.org/", "Apache-2.0"),
            Entry("commonmark-java", "commonmark", "https://github.com/commonmark/commonmark-java", "BSD-2-Clause"),

            // Bundled fonts
            Entry("VL Gothic Regular", "VL-Gothic-Regular", "http://vlgothic.dicey.org/", "BSD / M+"),
            Entry("Hanazono Mincho A", "HanaMinA", "http://fonts.jp/hanazono/", "Hanazono / OFL"),
            Entry("MTLc3m", "MTLc3m", "https://source.android.com/", "Apache-2.0"),
            Entry("IPAex Mincho", "mincho", "https://moji.or.jp/ipafont/", "IPA Font v1.0"),
        )

        @JvmStatic
        fun resolveDisplayEntries(availableFiles: Collection<String>): List<Entry> {
            if (availableFiles.isEmpty()) {
                return KNOWN_ENTRIES
            }
            val available = availableFiles.toSet()
            val result = ArrayList<Entry>(available.size)
            val seen = HashSet<String>(available.size)
            for (entry in KNOWN_ENTRIES) {
                if (entry.fileName in available) {
                    result.add(entry)
                    seen.add(entry.fileName)
                }
            }
            available.filterNot { it in seen }
                .sortedWith(String.CASE_INSENSITIVE_ORDER)
                .forEach { extra ->
                    result.add(Entry(displayName = extra, fileName = extra, url = ""))
                }
            return result
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_licenses_menu)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        val assetFiles = try {
            assets.list("licenses")?.toList() ?: emptyList()
        } catch (_: Throwable) {
            emptyList()
        }
        val displayedEntries = resolveDisplayEntries(assetFiles)

        val listView = findViewById<ListView>(R.id.list)
        listView.adapter = object : ArrayAdapter<Entry>(this, R.layout.list_item_entry, displayedEntries) {
            override fun getView(position: Int, convertView: View?, parent: ViewGroup): View {
                val view = convertView ?: LayoutInflater.from(context)
                    .inflate(R.layout.list_item_entry, parent, false)
                val entry = getItem(position) ?: return view
                view.findViewById<TextView>(R.id.title).text = entry.displayName
                val chip = view.findViewById<TextView>(R.id.chip1)
                if (entry.license.isNotEmpty()) {
                    chip.text = entry.license
                    chip.visibility = View.VISIBLE
                } else {
                    chip.visibility = View.GONE
                }
                val meta = view.findViewById<TextView>(R.id.meta)
                if (entry.url.isNotEmpty()) {
                    meta.text = entry.url
                    meta.visibility = View.VISIBLE
                } else {
                    meta.visibility = View.GONE
                }
                return view
            }
        }
        listView.setOnItemClickListener { _, _, pos, _ ->
            val entry = displayedEntries.getOrNull(pos) ?: return@setOnItemClickListener
            val intent = Intent(this, LicensesActivity::class.java).apply {
                putExtra(LicensesActivity.EXTRA_DISPLAY_NAME, entry.displayName)
                putExtra(LicensesActivity.EXTRA_FILE_NAME, entry.fileName)
            }
            startActivity(intent)
        }
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }
}
