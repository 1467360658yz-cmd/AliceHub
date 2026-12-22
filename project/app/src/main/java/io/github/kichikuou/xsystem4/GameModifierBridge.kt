package io.github.kichikuou.xsystem4

import android.content.Context
import android.os.Process
import android.util.Log
import org.json.JSONObject
import java.io.File
import java.util.Locale
import java.util.concurrent.atomic.AtomicLong

object GameModifierBridge {
    private const val TAG = "GameModifierBridge"
    private const val PREFS_NAME = "game_modifier_prefs"
    private const val CONFIG_FILE_NAME = "modifier_config.json"
    private val configLock = Any()
    private val configTmpSeq = AtomicLong(0L)
    private var cachedConfigPath: String? = null
    private var cachedConfigMtime: Long = -1L
    private var cachedConfigLength: Long = -1L
    private var cachedConfigRaw: String? = null
    private var cachedConfigJson: JSONObject? = null
    @Volatile
    internal var configDiskReadCountForTest: Int = 0
    @Volatile
    private var lastWrittenConfigSeq: Int = -1

    private fun invalidateConfigCacheLocked() {
        cachedConfigPath = null
        cachedConfigMtime = -1L
        cachedConfigLength = -1L
        cachedConfigRaw = null
        cachedConfigJson = null
    }

    fun getLastWrittenConfigSeq(): Int = lastWrittenConfigSeq

    @JvmName("shouldSkipStaleConfigWrite")
    internal fun shouldSkipStaleConfigWrite(diskSeq: Int, expectedConfigSeq: Int): Boolean =
        expectedConfigSeq >= 0 && diskSeq > expectedConfigSeq
    private const val KEY_FLOATING_ENABLED = "floating_enabled"
    private const val KEY_FLOATING_DEFAULT_ON_V1 = "floating_default_on_v1"
    private const val KEY_FLOATING_MENU_ORDER = "floating_menu_order"
    private const val KEY_CTRL_OVERLAY_ENABLED = "ctrl_overlay_enabled"
    private const val KEY_CTRL_DEFAULT_ON_V1 = "ctrl_default_on_v1"
    private const val KEY_CTRL_DEFAULT_OFF_V2 = "ctrl_default_off_v2"
    private const val KEY_CTRL_OVERLAY_VISIBLE = "ctrl_overlay_visible"
    private const val KEY_CTRL_EDGE_TOGGLE_ENABLED = "ctrl_edge_toggle_enabled"
    private const val KEY_SCREENSHOT_OVERLAY_ENABLED = "screenshot_overlay_enabled"
    private const val KEY_SCREENSHOT_OVERLAY_X = "screenshot_overlay_x"
    private const val KEY_SCREENSHOT_OVERLAY_Y = "screenshot_overlay_y"
    private const val KEY_DISABLE_STREAMER_MODE = "disable_streamer_mode"
    private const val KEY_LOCK_MASK = "lock_mask"
    private const val KEY_DOHNA_LOCK_MASK = "dohna_lock_mask"
    private const val KEY_EVENICLE_LOCK_MASK = "evenicle_lock_mask"
    private const val KEY_SR_LOCK_MASK = "sengokurance_lock_mask"
    private const val KEY_R01_LOCK_MASK = "rance01_lock_mask"
    private const val KEY_R02_LOCK_MASK = "rance02_lock_mask"
    private const val KEY_R03_LOCK_MASK = "rance03_lock_mask"
    private const val KEY_R08_LOCK_MASK = "rance08_lock_mask"
    private const val KEY_R09_LOCK_MASK = "rance09_lock_mask"
    private const val KEY_ESC_LOCK_MASK = "escalayer_lock_mask"
    private const val KEY_EXTRA_LOCKS = "extra_locks"
    private const val KEY_FONT_SCALE_PCT = "font_scale_pct"
    private const val KEY_SCROLLBAR_SCALE_PCT = "scrollbar_scale_pct"
    private const val KEY_GAME_FONT_SCALE_PCT = "game_font_scale_pct"
    private const val KEY_GAME_SCROLLBAR_SCALE_PCT = "game_scrollbar_scale_pct"
    private const val KEY_GAME_LETTER_SPACING_PCT = "game_letter_spacing_pct"
    private const val KEY_GAME_SPEED_PCT = "game_speed_pct"
    private const val KEY_GAME_AUDIO_MIXER = "game_audio_mixer"
    private const val KEY_CONFIG_SEQ = "config_seq"
    private const val UNLOCK_BAK_SUFFIX = ".unlock.bak"
    private const val MOD_BAK_SUFFIX = ".mod.bak"

    const val DEFAULT_FONT_SCALE_PCT = 100
    const val MIN_FONT_SCALE_PCT = 75
    const val MAX_FONT_SCALE_PCT = 160
    const val DEFAULT_LETTER_SPACING_PCT = 100
    const val MIN_LETTER_SPACING_PCT = 50
    const val MAX_LETTER_SPACING_PCT = 200
    const val DEFAULT_SCROLLBAR_SCALE_PCT = 100
    const val MIN_SCROLLBAR_SCALE_PCT = 100
    const val MAX_SCROLLBAR_SCALE_PCT = 300
    const val DEFAULT_GAME_SPEED_PCT = 100
    const val MIN_GAME_SPEED_PCT = 50
    const val AUDIO_MIXER_MUTE_MASTER = 1 shl 0
    const val AUDIO_MIXER_MUTE_BGM = 1 shl 1
    const val AUDIO_MIXER_MUTE_SE = 1 shl 2
    const val AUDIO_MIXER_MUTE_VOICE = 1 shl 3
    const val AUDIO_MIXER_MASTER_MIN = 0
    const val AUDIO_MIXER_MASTER_MAX = 150
    const val AUDIO_MIXER_CH_MIN = 0
    const val AUDIO_MIXER_CH_MAX = 200
    const val AUDIO_MIXER_DEFAULT_PCT = 100
    const val SCREENSHOT_OVERLAY_POS_UNSET = -1f
    const val DEFAULT_QUICK_SAVE_MAX_SLOTS = 10

    data class AudioMixerConfig @JvmOverloads constructor(
        val masterPct: Int = AUDIO_MIXER_DEFAULT_PCT,
        val bgmPct: Int = AUDIO_MIXER_DEFAULT_PCT,
        val sePct: Int = AUDIO_MIXER_DEFAULT_PCT,
        val voicePct: Int = AUDIO_MIXER_DEFAULT_PCT,
        val muteMask: Int = 0
    ) {
        val isDefault: Boolean
            get() = masterPct == AUDIO_MIXER_DEFAULT_PCT &&
                bgmPct == AUDIO_MIXER_DEFAULT_PCT &&
                sePct == AUDIO_MIXER_DEFAULT_PCT &&
                voicePct == AUDIO_MIXER_DEFAULT_PCT &&
                (muteMask and 0x0f) == 0

        fun isMuted(flag: Int): Boolean = (muteMask and flag) != 0

        fun clamped(): AudioMixerConfig = copy(
            masterPct = masterPct.coerceIn(AUDIO_MIXER_MASTER_MIN, AUDIO_MIXER_MASTER_MAX),
            bgmPct = bgmPct.coerceIn(AUDIO_MIXER_CH_MIN, AUDIO_MIXER_CH_MAX),
            sePct = sePct.coerceIn(AUDIO_MIXER_CH_MIN, AUDIO_MIXER_CH_MAX),
            voicePct = voicePct.coerceIn(AUDIO_MIXER_CH_MIN, AUDIO_MIXER_CH_MAX),
            muteMask = muteMask and 0x0f
        )
    }

    data class NativeAudioMixerState(
        val supported: Boolean,
        val initialized: Boolean,
        val hasVoice: Boolean,
        val config: AudioMixerConfig
    )

    data class QuickSaveSlotInfo(
        val slot: Int,
        val exists: Boolean,
        val compatible: Boolean,
        val timestampMs: Long,
        val thumbnailPath: String?,
        val sizeBytes: Long
    )

    data class QuickSaveListResult(
        val supported: Boolean,
        val maxSlots: Int,
        val slots: List<QuickSaveSlotInfo>
    )

    data class QuickSaveOpResult(
        val ok: Boolean,
        val slot: Int,
        val timestampMs: Long,
        val thumbnailPath: String?,
        val error: String?
    )
    const val MAX_GAME_SPEED_PCT = 500

    const val LOCK_PARTY_MAX_HP = 1 shl 0
    const val LOCK_INFINITE_AP = 1 shl 1
    const val LOCK_BATTLE_COMBO = 1 shl 2
    const val LOCK_BATTLE_ROUND_1 = 1 shl 3
    const val LOCK_ONE_HIT_KILL = 1 shl 4
    const val LOCK_ENEMY_ZERO_ATK = 1 shl 5
    const val LOCK_LEADER_BOOST_CRIT = 1 shl 6
    const val LOCK_INFINITE_SKILL_USE = 1 shl 7
    const val LOCK_INFINITE_ZIPPO = 1 shl 8
    const val LOCK_MAX_RESOURCES = 1 shl 9
    const val LOCK_TREASURE_100 = 1 shl 10
    const val LOCK_DISABLE_STREAMER_MODE = 1 shl 11

    const val LOCK_DD_ALLY_MAX_HP = 1 shl 0
    const val LOCK_DD_ALLY_MAX_MP = 1 shl 1
    const val LOCK_DD_ALLY_MAX_VP = 1 shl 2
    const val LOCK_DD_ONE_HIT_KILL = 1 shl 3
    const val LOCK_DD_INFINITE_MONEY = 1 shl 4
    const val LOCK_DD_INFINITE_TP = 1 shl 5
    const val LOCK_DD_WORKER_BEST_COND = 1 shl 6
    const val LOCK_DD_WORK_FREEZE_TIMER = 1 shl 7
    const val LOCK_DD_ALL_MASK = 0xFF

    const val LOCK_EV_NO_ENCOUNT = 1 shl 0
    const val LOCK_EV_ALLY_FULL_HP = 1 shl 1
    const val LOCK_EV_INF_SKILL_P = 1 shl 2
    const val LOCK_EV_INF_BP = 1 shl 3
    const val LOCK_EV_ONE_HIT_KILL = 1 shl 4
    const val LOCK_EV_INFINITE_MONEY = 1 shl 5
    const val LOCK_EV_ALL_MASK = 0x3F

    const val LOCK_SR_INF_GOLD = 1 shl 0
    const val LOCK_SR_INF_AP = 1 shl 1
    const val LOCK_SR_MAX_SAT = 1 shl 2
    const val LOCK_SR_ALLY_FULL_HP = 1 shl 3
    const val LOCK_SR_ONE_HIT_KILL = 1 shl 4
    const val LOCK_SR_UNLIM_ACTION = 1 shl 5
    const val LOCK_SR_ALL_MASK = 0x3F

    const val LOCK_R01_FULL_HP = 1 shl 0
    const val LOCK_R01_ONE_HIT_KILL = 1 shl 1
    const val LOCK_R01_INF_GOLD = 1 shl 2
    const val LOCK_R01_DROP_100 = 1 shl 3
    const val LOCK_R01_NO_DEBUFF = 1 shl 4
    const val LOCK_R01_ALL_MASK = 0x1F

    const val LOCK_R02_ALLY_FULL_HP_SP = 1 shl 0
    const val LOCK_R02_ONE_HIT_KILL = 1 shl 1
    const val LOCK_R02_INF_GOLD = 1 shl 2
    const val LOCK_R02_INF_ITEMS = 1 shl 3
    const val LOCK_R02_NO_ENCOUNT = 1 shl 4
    const val LOCK_R02_ALL_MASK = 0x1F

    const val LOCK_R03_HP = 1 shl 0
    const val LOCK_R03_NO_CD = 1 shl 1
    const val LOCK_R03_INF_ITEMS = 1 shl 2
    const val LOCK_R03_DROP_100 = 1 shl 3
    const val LOCK_R03_ONE_HIT_KILL = 1 shl 4
    const val LOCK_R03_ALL_MASK = 0x1F

    const val LOCK_R08_ALLY_FULL_HP = 1 shl 0
    const val LOCK_R08_ONE_HIT_KILL = 1 shl 1
    const val LOCK_R08_INF_SKILLS = 1 shl 2
    const val LOCK_R08_MAGNUM_MAX = 1 shl 3
    const val LOCK_R08_INF_GOLD = 1 shl 4
    const val LOCK_R08_NO_ENCOUNT = 1 shl 5
    const val LOCK_R08_ALL_MASK = 0x3F

    const val LOCK_R09_ALLY_GOD = 1 shl 0
    const val LOCK_R09_ONE_HIT_KILL = 1 shl 1
    const val LOCK_R09_INF_ACTION = 1 shl 2
    const val LOCK_R09_DROP_100 = 1 shl 3
    const val LOCK_R09_INF_RESOURCES = 1 shl 4
    const val LOCK_R09_ALL_MASK = 0x1F
    const val LOCK_ESC_HP_FULL = 1 shl 0
    const val LOCK_ESC_LIBIDO_MAX = 1 shl 1
    const val LOCK_ESC_ONEHIT = 1 shl 2
    const val LOCK_ESC_LOVE_MAX = 1 shl 3
    const val LOCK_ESC_ALL_MASK = 0x0F

    @Volatile
    private var loaded = false

    @Volatile
    private var loadedEngineIsSystem35 = false

    @Volatile
    private var loadedEngineIsSystem3 = false

    private val loadedEngineIsSystem4: Boolean
        get() = loaded && !loadedEngineIsSystem35 && !loadedEngineIsSystem3

    @Volatile
    private var activeUiScaleGameKey: String? = null

    @Volatile
    private var activeUiScaleFontPath: String? = null

    @Volatile
    private var activeGameSpeedKey: String? = null

    @Volatile
    private var activeAudioMixerKey: String? = null

    fun isLoaded(): Boolean = loaded

    @JvmOverloads
    fun markAlreadyLoaded(isSystem35: Boolean = false, isSystem3: Boolean = false) {
        loadedEngineIsSystem35 = isSystem35
        loadedEngineIsSystem3 = isSystem3
        loaded = true
    }

    @Synchronized
    fun ensureLoaded(): Boolean {
        if (loaded) return true
        return try {
            System.loadLibrary("SDL2")
            System.loadLibrary("xsystem4")
            loadedEngineIsSystem35 = false
            loadedEngineIsSystem3 = false
            loaded = true
            true
        } catch (t: Throwable) {
            Log.e(TAG, "Failed to load native libraries for GameModifierBridge", t)
            false
        }
    }

    fun getConfigFilePath(context: Context): String {
        return File(context.filesDir, CONFIG_FILE_NAME).absolutePath
    }

    private fun hasRance10SaveMarkers(dir: File): Boolean {
        if (!dir.isDirectory) return false
        val subSaveData = File(dir, "SaveData")
        if (File(dir, "GlobalSave.asd").isFile ||
            File(dir, "Collection.asd").isFile ||
            File(subSaveData, "GlobalSave.asd").isFile ||
            File(subSaveData, "Collection.asd").isFile
        ) {
            return true
        }
        if (File(dir, "GlobalSaveData.asd").isFile) {
            return false
        }
        return dir.listFiles()?.any {
            it.isFile &&
                it.name.startsWith("LocalSave", ignoreCase = true) &&
                it.name.endsWith(".asd", ignoreCase = true)
        } == true
    }

    private fun matchesRance10Name(rawName: String?): Boolean {
        if (rawName.isNullOrBlank()) return false
        val lower = ArchiveExtractor.repairSjisAsGbkMojibake(rawName).trim().lowercase(Locale.ROOT)
        return lower == "rance10" ||
            lower.startsWith("rance10-") ||
            lower.startsWith("rance10_") ||
            lower.contains("rance10") ||
            lower.contains("rance 10") ||
            lower == "rancex" ||
            lower.startsWith("rancex-") ||
            lower.startsWith("rancex_") ||
            lower.contains("rance x") ||
            lower.contains("ランス10") ||
            lower.contains("ランス１０") ||
            lower.contains("兰斯10") ||
            lower.contains("兰斯１０") ||
            lower.contains("儔儞僗10")
    }

    @JvmOverloads
    fun isRance10GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (GameCatalog.isSystem3xGameDir(gameDir) ||
            isEscalayerGameDir(gameDir, dirNameFallback, saveDir) ||
            isEvenicle2GameDir(gameDir, dirNameFallback, saveDir) ||
            isEscalayerRebootGameDir(gameDir, dirNameFallback, saveDir) ||
            isRance06GameDir(gameDir, dirNameFallback, saveDir) ||
            isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir)
        ) {
            return false
        }
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) }) {
                return files.any {
                    if (!it.isFile) return@any false
                    val repaired = ArchiveExtractor.repairSjisAsGbkMojibake(it.name)
                    it.name.equals("Rance10.ain", ignoreCase = true) ||
                        it.name.equals("Rance10_EN.ain", ignoreCase = true) ||
                        it.name.equals("RanceX.ain", ignoreCase = true) ||
                        repaired.equals("Rance10.ain", ignoreCase = true) ||
                        it.name.contains("ランス10") ||
                        repaired.contains("ランス10") ||
                        it.name.contains("兰斯10")
                }
            }
            if (hasRance10SaveMarkers(gameDir)) {
                return true
            }
        }
        if (saveDir != null && hasRance10SaveMarkers(saveDir)) {
            return true
        }
        if (matchesRance10Name(dirNameFallback) || matchesRance10Name(gameDir?.name)) {
            return true
        }
        return false
    }

    fun isDohnaDohnaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (isEvenicle2GameDir(gameDir, dirNameFallback, saveDir) ||
            isEscalayerRebootGameDir(gameDir, dirNameFallback, saveDir) ||
            isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir)
        ) {
            return false
        }
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) }) {
                return files.any {
                    it.isFile && (it.name.equals("dohnadohna.ain", ignoreCase = true) ||
                        it.name.equals("dohnadohna_en.ain", ignoreCase = true))
                }
            }
        }
        if (saveDir != null && saveDir.isDirectory) {
            if ((File(saveDir, "GlobalSaveData.asd").isFile ||
                    File(saveDir, "AFInfo.asd").isFile ||
                    File(saveDir, "SaveData5000.asd").isFile) &&
                !File(saveDir, "GlobalSave.asd").isFile
            ) {
                return true
            }
        }
        if (!dirNameFallback.isNullOrBlank()) {
            val lower = dirNameFallback.lowercase()
            if (lower == "dohnadohna" || lower.startsWith("dohnadohna-") || lower.contains("多娜多娜")) {
                return true
            }
        }
        return false
    }

    fun isRance03GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (isEvenicle2GameDir(gameDir, dirNameFallback, saveDir) ||
            isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir)
        ) {
            return false
        }
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) }) {
                return files.any {
                    it.isFile && (
                        it.name.equals("Rance03.ain", ignoreCase = true) ||
                            it.name.equals("Rance03_EN.ain", ignoreCase = true)
                        )
                }
            }
        }
        if (saveDir != null && saveDir.isDirectory) {
            if ((File(saveDir, "AFBGMMode.asd").isFile ||
                    File(saveDir, "AFCommon.asd").isFile ||
                    saveDir.listFiles()?.any {
                        it.isFile && it.name.startsWith("AFSaveData", ignoreCase = true) && it.name.endsWith(".asd", ignoreCase = true)
                    } == true) &&
                !File(saveDir, "CommonSystemData.sav").isFile &&
                !File(saveDir, "GlobalSave.asd").isFile &&
                !File(saveDir, "GlobalSaveData.asd").isFile &&
                !File(saveDir, "AFInfo.asd").isFile &&
                !File(saveDir, "AFConfig.asd").isFile
            ) {
                return true
            }
        }
        if (!dirNameFallback.isNullOrBlank()) {
            val lower = dirNameFallback.lowercase()
            if (lower == "rance03" || lower.startsWith("rance03-") || lower.contains("rance 03") ||
                lower.contains("兰斯03") || lower.contains("兰斯3") || lower.contains("ランス03")
            ) {
                return true
            }
        }
        return false
    }

    fun isRance01GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_RANCE01

    fun isRance02GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_RANCE02

    @JvmOverloads
    fun isRance06GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_RANCE06

    @JvmOverloads
    fun isGalzooGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_GALZOO

    fun isSengokuRanceGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir)) {
            return false
        }
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) }) {
                return files.any {
                    if (!it.isFile) return@any false
                    val repaired = ArchiveExtractor.repairSjisAsGbkMojibake(it.name)
                    it.name.equals("SengokuRance.ain", ignoreCase = true) ||
                        it.name.equals("AliceCN.ain", ignoreCase = true) ||
                        it.name.equals("DaiSengoku.ain", ignoreCase = true) ||
                        it.name.equals("Rance7.ain", ignoreCase = true) ||
                        it.name.contains("愴崙儔儞僗") ||
                        it.name.contains("戦国ランス") ||
                        repaired.contains("戦国ランス") ||
                        it.name.contains("战国兰斯")
                } || files.any {
                    it.isFile && (
                        it.name.equals("DaiSengokuGA.ald", ignoreCase = true) ||
                            it.name.equals("DaiSengokuGM.ald", ignoreCase = true) ||
                            (it.name.endsWith("GA.ald", ignoreCase = true) && it.name.contains("愴崙"))
                        )
                }
            }
        }
        if (saveDir != null && saveDir.isDirectory) {
            if ((File(saveDir, "key0104.dat").isFile ||
                    saveDir.listFiles()?.any { it.isFile && it.name.endsWith("_Sys.ASD", ignoreCase = true) } == true) &&
                !File(saveDir, "GlobalSave.asd").isFile &&
                !File(saveDir, "GlobalSaveData.asd").isFile
            ) {
                return true
            }
        }
        if (!dirNameFallback.isNullOrBlank()) {
            val lower = dirNameFallback.lowercase()
            if (lower == "sengokurance" || lower.startsWith("sengokurance-") || lower.contains("sengoku") ||
                lower.contains("战国兰斯") || lower.contains("戦国ランス") || lower.contains("愴崙儔儞僗") ||
                lower.contains("大战国") || lower.contains("大戦国")
            ) {
                return true
            }
        }
        return false
    }

    fun isRance08GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir)) {
            return false
        }
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) }) {
                return files.any {
                    if (!it.isFile) return@any false
                    val repaired = ArchiveExtractor.repairSjisAsGbkMojibake(it.name)
                    it.name.equals("Rance08.ain", ignoreCase = true) ||
                        it.name.equals("Rance08_EN.ain", ignoreCase = true) ||
                        it.name.equals("Rance8.ain", ignoreCase = true) ||
                        it.name.equals("Rance8_EN.ain", ignoreCase = true) ||
                        it.name.equals("RanceVIII.ain", ignoreCase = true) ||
                        it.name.equals("RanceQuest.ain", ignoreCase = true) ||
                        it.name.equals("RanceQuestMagnum.ain", ignoreCase = true) ||
                        it.name.contains("ランス・クエスト") ||
                        it.name.contains("儔儞僗丒僋僄僗僩") ||
                        repaired.contains("ランス・クエスト")
                }
            }
        }
        if (saveDir != null && saveDir.isDirectory) {
            if ((File(saveDir, "共有.asd").isFile ||
                    File(saveDir, "嫟桳.asd").isFile ||
                    File(saveDir, "ＣＧモード.asd").isFile ||
                    File(saveDir, "俠俧儌乕僪.asd").isFile ||
                    File(saveDir, "音楽モード.asd").isFile ||
                    File(saveDir, "壒妝儌乕僪.asd").isFile ||
                    File(saveDir, "3DSetting.asd").isFile ||
                    File(saveDir, "顔ＣＧ").isDirectory ||
                    File(saveDir, "婄俠俧").isDirectory) &&
                !File(saveDir, "GlobalSave.asd").isFile &&
                !File(saveDir, "GlobalSaveData.asd").isFile
            ) {
                return true
            }
        }
        if (!dirNameFallback.isNullOrBlank()) {
            val lower = ArchiveExtractor.repairSjisAsGbkMojibake(dirNameFallback).lowercase()
            if (lower == "rance08" || lower.startsWith("rance08-") ||
                lower == "rance8" || lower.startsWith("rance8-") ||
                lower.contains("rance 08") || lower.contains("rancequest") || lower.contains("rance quest") ||
                lower.contains("兰斯08") || lower.contains("兰斯8") || lower.contains("ランス08") ||
                lower.contains("ランス8") || lower.contains("ランス・クエスト")
            ) {
                return true
            }
        }
        return false
    }

    fun isRance09GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (isEvenicle2GameDir(gameDir, dirNameFallback, saveDir) ||
            isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir)
        ) {
            return false
        }
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) }) {
                return files.any {
                    it.isFile && (
                        it.name.equals("Rance09.ain", ignoreCase = true) ||
                            it.name.equals("Rance09_EN.ain", ignoreCase = true) ||
                            it.name.equals("Rance9.ain", ignoreCase = true) ||
                            it.name.equals("Rance9_EN.ain", ignoreCase = true) ||
                            it.name.equals("RanceIX.ain", ignoreCase = true)
                        )
                }
            }
        }
        if (saveDir != null && saveDir.isDirectory) {
            if (File(saveDir, "AFConfig.asd").isFile &&
                (File(saveDir, "AFCGMode.asd").isFile ||
                    File(saveDir, "Thumb0000.qnt").isFile ||
                    saveDir.listFiles()?.any { it.isFile && it.name.endsWith(".vsf", ignoreCase = true) } == true) &&
                !File(saveDir, "AFInfo.asd").isFile &&
                !File(saveDir, "GlobalSaveData.asd").isFile &&
                !File(saveDir, "GlobalSave.asd").isFile
            ) {
                return true
            }
        }
        if (!dirNameFallback.isNullOrBlank()) {
            val lower = ArchiveExtractor.repairSjisAsGbkMojibake(dirNameFallback).lowercase()
            if (lower == "rance09" || lower.startsWith("rance09-") ||
                lower == "rance9" || lower.startsWith("rance9-") ||
                lower.contains("rance 09") || lower.contains("rance 9") || lower.contains("rance ix") ||
                lower.contains("兰斯09") || lower.contains("兰斯9") || lower.contains("ランス09") ||
                lower.contains("ランス9") || lower.contains("ヘルマン") || lower.contains("赫尔曼")
            ) {
                return true
            }
        }
        return false
    }

    private const val MOD_ABSENT_SUFFIX = ".mod.absent"

    fun isIxsealGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_IXSEAL

    @JvmOverloads
    fun isHarukaGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_HARUKA

    @JvmOverloads
    fun isTsumashiboriGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TSUMASHIBORI

    @JvmOverloads
    fun isTsumamigui3GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TSUMAMIGUI3

    @JvmOverloads
    fun isDaibanchouGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_DAIBANCHOU

    @JvmOverloads
    fun isDaiteikokuGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_DAITEIKOKU

    @JvmOverloads
    fun isTsumamiguiGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TSUMAMIGUI

    @JvmOverloads
    fun isKaerunyoGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_KAERUNYO

    @JvmOverloads
    fun isAtlachnachaGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_ATLACHNACHA

    @JvmOverloads
    fun isReishikiGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_REISHIKI

    @JvmOverloads
    fun isHaruurareGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_HARUURARE

    @JvmOverloads
    fun isOkusamaJunGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_OKUSAMAJUN

    @JvmOverloads
    fun isOkusamaNtrGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_OKUSAMANTR

    @JvmOverloads
    fun isEvenicle2RanceGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_EVENICLE2RANCE

    @JvmOverloads
    fun isEvenicleGaidenGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_EVENICLEGAIDEN

    @JvmOverloads
    fun isWaidonyoGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_WAIDONYO

    @JvmOverloads
    fun isRance6AfterGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_RANCE6AFTER

    @JvmOverloads
    fun isYakata2GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_YAKATA2

    @JvmOverloads
    fun isSdpsMariaGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_SDPSMARIA

    @JvmOverloads
    fun isToushin3GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TOUSHIN3

    @JvmOverloads
    fun isOyakorankanGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_OYAKORANKAN

    @JvmOverloads
    fun isYorugakuruGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_YORUGAKURU

    @JvmOverloads
    fun isRance1DigestGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_RANCE1DIGEST

    @JvmOverloads
    fun isMamanGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_MAMAN

    @JvmOverloads
    fun isEvenicleRanceGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_EVENICLERANCE

    @JvmOverloads
    fun isHaharanmanGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_HAHARANMAN

    @JvmOverloads
    fun isTsumamigui2GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TSUMAMIGUI2

    @JvmOverloads
    fun isTsumamigui3JunGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TSUMAMIGUI3JUN

    @JvmOverloads
    fun isTsumamigui3NtrGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TSUMAMIGUI3NTR

    @JvmOverloads
    fun isDiaboliqueGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_DIABOLIQUE

    @JvmOverloads
    fun isGakuenKingGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_GAKUENKING

    @JvmOverloads
    fun isGakuenKingExGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_GAKUENKINGEX

    @JvmOverloads
    fun isOudouYuushaGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_OUDOUYUUSHA

    @JvmOverloads
    fun isToushin1GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TOUSHIN1

    @JvmOverloads
    fun isToushin2GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_TOUSHIN2

    @JvmOverloads
    fun isDarcrowsGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_DARCROWS

    @JvmOverloads
    fun isIkusaMikoGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_IKUSAMIKO

    @JvmOverloads
    fun isOnlyYouGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_ONLYYOU

    @JvmOverloads
    fun isSanbikiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SANBIKI

    @JvmOverloads
    fun isPersiomGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PERSIOM

    @JvmOverloads
    fun isSeeInAoGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SEEINAO

    @JvmOverloads
    fun isHushabyGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_HUSHABY

    @JvmOverloads
    fun isAyumiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_AYUMI

    @JvmOverloads
    fun isCielClaireGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_CIELCLAIRE

    @JvmOverloads
    fun isNightDemonGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_NIGHTDEMON

    @JvmOverloads
    fun isKatsumiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_KATSUMI

    @JvmOverloads
    fun isDrStopGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DRSTOP

    @JvmOverloads
    fun isDpsAllGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DPSALL

    @JvmOverloads
    fun isKoreDpsGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_KOREDPS

    @JvmOverloads
    fun isKaeruAliceGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_KAERUALICE

    @JvmOverloads
    fun isProstudentGGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PROSTUDENTG

    @JvmOverloads
    fun isProstudentGoodGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PROSTUDENTGOOD

    @JvmOverloads
    fun isPastelChimeGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PASTELCHIME

    @JvmOverloads
    fun isPastelChime2GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PASTELCHIME2

    @JvmOverloads
    fun isYakata3GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_YAKATA3

    @JvmOverloads
    fun isDalkGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DALK

    @JvmOverloads
    fun isNingenGariGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_NINGENGARI

    @JvmOverloads
    fun isPaschaCppGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PASCHACPP

    @JvmOverloads
    fun isPascha3GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PASCHA3

    @JvmOverloads
    fun isMamatotoGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MAMATOTO

    @JvmOverloads
    fun isOnlyYouReCrossGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_ONLYYOURECROSS

    @JvmOverloads
    fun isMamorigamiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MAMORIGAMI

    @JvmOverloads
    fun isAmbivalenzGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_AMBIVALENZ

    @JvmOverloads
    fun isFunnyBeeGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_FUNNYBEE

    @JvmOverloads
    fun isToushin2SpGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_TOUSHIN2SP

    @JvmOverloads
    fun isMugenHouyouGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MUGENHOUYOU

    @JvmOverloads
    fun isOtomeSenkiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_OTOMESENKI

    @JvmOverloads
    fun isGakuenHyouryuuGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_GAKUENHYOURYUU

    @JvmOverloads
    fun isMaidNoSusumeGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MAIDNOSUSUME

    @JvmOverloads
    fun isDalkGaidenGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DALKGAIDEN

    @JvmOverloads
    fun isMamanyonyoGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MAMANYONYO

    @JvmOverloads
    fun isMajoNoShokuzaiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MAJONOSHOKUZAI

    @JvmOverloads
    fun isSabotenGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SABOTEN

    @JvmOverloads
    fun isDoubleSenseiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DOUBLESENSEI

    @JvmOverloads
    fun isOjousamaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_OJOUSAMA

    @JvmOverloads
    fun isEdoranzeGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_EDORANZE

    @JvmOverloads
    fun isVanishGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_VANISH

    @JvmOverloads
    fun isHokenshitsuGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_HOKENSHITSU

    @JvmOverloads
    fun isKamunagaraGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_KAMUNAGARA

    @JvmOverloads
    fun isErumeiFlowerGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_ERUMEIFLOWER

    @JvmOverloads
    fun isErumeiWakareGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_ERUMEIWAKARE

    @JvmOverloads
    fun isManana1GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MANANA1

    @JvmOverloads
    fun isManana2GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MANANA2

    @JvmOverloads
    fun isManana3GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MANANA3

    @JvmOverloads
    fun isManana4GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MANANA4

    @JvmOverloads
    fun isManana5GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MANANA5

    @JvmOverloads
    fun isTsumaSakuraGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_TSUMASAKURA

    @JvmOverloads
    fun isShamansSanctuaryGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SHAMANSSANCTUARY

    @JvmOverloads
    fun isAliveZGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_ALIVEZ

    @JvmOverloads
    fun isDungeonsDollsGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DUNGEONSDOLLS

    @JvmOverloads
    fun isSuzumiyaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SUZUMIYA

    @JvmOverloads
    fun isShimaimaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SHIMAIMA

    @JvmOverloads
    fun isDaibanchouGaidenGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DAIBANCHOUGAIDEN

    @JvmOverloads
    fun isCosplayLemonGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_COSPLAYLEMON

    @JvmOverloads
    fun isWhipHoneyGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_WHIPHONEY

    @JvmOverloads
    fun isOnimusuGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_ONIMUSU

    @JvmOverloads
    fun isProGrxGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PROGRX

    @JvmOverloads
    fun isDpsVerNGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DPSVERN

    @JvmOverloads
    fun isSukiironoGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SUKIIRONO

    @JvmOverloads
    fun isGirlsGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_GIRLS

    @JvmOverloads
    fun isDebutGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DEBUT

    @JvmOverloads
    fun isHarukaVsEscaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_HARUKAVSESCA

    @JvmOverloads
    fun isHarukaNinjaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_HARUKANINJA

    @JvmOverloads
    fun isMeganeGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MEGANE

    @JvmOverloads
    fun isRachelSakuraGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_RACHELSAKURA

    @JvmOverloads
    fun isSabakuNikaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SABAKUNIKA

    @JvmOverloads
    fun isVanishPalmGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_VANISHPALM

    @JvmOverloads
    fun isBladeBridersGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_BLADEBRIDERS

    @JvmOverloads
    fun isDorapekoGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DORAPEKO

    @JvmOverloads
    fun isHaniwaPetitGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_HANIWAPETIT

    @JvmOverloads
    fun isYakata456GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_YAKATA456

    @JvmOverloads
    fun isUmiNiOchiteGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_UMINIOCHITE

    @JvmOverloads
    fun isGakuenHyouryuu2GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_GAKUENHYOURYUU2

    @JvmOverloads
    fun isYouseiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_YOUSEI

    @JvmOverloads
    fun isTobiraGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_TOBIRA

    @JvmOverloads
    fun isBuroburoGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_BUROBURO

    @JvmOverloads
    fun isKudakeroGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_KUDAKERO

    @JvmOverloads
    fun isLittleVampireGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_LITTLEVAMPIRE

    @JvmOverloads
    fun isIntruderGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_INTRUDER

    @JvmOverloads
    fun isCrescentGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_CRESCENT

    @JvmOverloads
    fun isTenguGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_TENGU

    @JvmOverloads
    fun isDpsGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DPS

    @JvmOverloads
    fun isYakata1GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_YAKATA1

    @JvmOverloads
    fun isSdpsTonoGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SDPSTONO

    @JvmOverloads
    fun isSdpsKaizokuGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SDPSKAIZOKU

    @JvmOverloads
    fun isProgOmakeGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_PROGOMAKE

    @JvmOverloads
    fun isAyumiHintGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_AYUMIHINT

    @JvmOverloads
    fun isAyumiLiveGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_AYUMILIVE

    @JvmOverloads
    fun isNiseNaguriGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_NISENAGURI

    @JvmOverloads
    fun isCarolGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_CAROL

    @JvmOverloads
    fun isOthellotGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_OTHELLOT

    @JvmOverloads
    fun isMasqueradeGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MASQUERADE

    @JvmOverloads
    fun isDekirukanaGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_DEKIRUKANA

    @JvmOverloads
    fun isTatakikoroshiGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_TATAKIKOROSHI

    @JvmOverloads
    fun isBalloonPopGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_BALLOONPOP

    @JvmOverloads
    fun isHiyoko2GameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_HIYOKO2

    @JvmOverloads
    fun isSelfGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_SELFGAME

    @JvmOverloads
    fun isMomoiroGuardianGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_MOMOIROGUARDIAN

    @JvmOverloads
    fun isRance1ClassicGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_RANCE1CLASSIC

    @JvmOverloads
    fun isRance2ClassicGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_RANCE2CLASSIC

    @JvmOverloads
    fun isRance3ClassicGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean =
        GameCatalog.classifyDirectory(gameDir = gameDir, dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "", saveDir = saveDir, displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "") == GameCatalog.ID_RANCE3CLASSIC

    @JvmOverloads
    fun isNonModifierBuiltInGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean = when (
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        )
    ) {
        GameCatalog.ID_GALZOO,
        GameCatalog.ID_IXSEAL,
        GameCatalog.ID_HARUKA,
        GameCatalog.ID_TSUMASHIBORI,
        GameCatalog.ID_TSUMAMIGUI3,
        GameCatalog.ID_DAIBANCHOU,
        GameCatalog.ID_DAITEIKOKU,
        GameCatalog.ID_ATLACHNACHA,
        GameCatalog.ID_REISHIKI,
        GameCatalog.ID_HARUURARE,
        GameCatalog.ID_OKUSAMAJUN,
        GameCatalog.ID_OKUSAMANTR,
        GameCatalog.ID_EVENICLE2RANCE,
        GameCatalog.ID_EVENICLEGAIDEN,
        GameCatalog.ID_WAIDONYO,
        GameCatalog.ID_RANCE6AFTER,
        GameCatalog.ID_YAKATA2,
        GameCatalog.ID_SDPSMARIA,
        GameCatalog.ID_TOUSHIN3,
        GameCatalog.ID_OYAKORANKAN,
        GameCatalog.ID_YORUGAKURU,
        GameCatalog.ID_RANCE1DIGEST,
        GameCatalog.ID_MAMAN,
        GameCatalog.ID_EVENICLERANCE,
        GameCatalog.ID_HAHARANMAN,
        GameCatalog.ID_TSUMAMIGUI2,
        GameCatalog.ID_TSUMAMIGUI3JUN,
        GameCatalog.ID_TSUMAMIGUI3NTR,
        GameCatalog.ID_DIABOLIQUE,
        GameCatalog.ID_GAKUENKING,
        GameCatalog.ID_GAKUENKINGEX,
        GameCatalog.ID_OUDOUYUUSHA,
        GameCatalog.ID_TOUSHIN1,
        GameCatalog.ID_TOUSHIN2,
        GameCatalog.ID_DARCROWS,
        GameCatalog.ID_IKUSAMIKO,
        GameCatalog.ID_ONLYYOU,
        GameCatalog.ID_SANBIKI,
        GameCatalog.ID_PERSIOM,
        GameCatalog.ID_SEEINAO,
        GameCatalog.ID_HUSHABY,
        GameCatalog.ID_AYUMI,
        GameCatalog.ID_CIELCLAIRE,
        GameCatalog.ID_NIGHTDEMON,
        GameCatalog.ID_KATSUMI,
        GameCatalog.ID_DRSTOP,
        GameCatalog.ID_DPSALL,
        GameCatalog.ID_KOREDPS,
        GameCatalog.ID_KAERUALICE,
        GameCatalog.ID_PROSTUDENTG,
        GameCatalog.ID_PROSTUDENTGOOD,
        GameCatalog.ID_PASTELCHIME,
        GameCatalog.ID_PASTELCHIME2,
        GameCatalog.ID_YAKATA3,
        GameCatalog.ID_DALK,
        GameCatalog.ID_NINGENGARI,
        GameCatalog.ID_PASCHACPP,
        GameCatalog.ID_PASCHA3,
        GameCatalog.ID_MAMATOTO,
        GameCatalog.ID_ONLYYOURECROSS,
        GameCatalog.ID_MAMORIGAMI,
        GameCatalog.ID_AMBIVALENZ,
        GameCatalog.ID_FUNNYBEE,
        GameCatalog.ID_TOUSHIN2SP,
        GameCatalog.ID_MUGENHOUYOU,
        GameCatalog.ID_OTOMESENKI,
        GameCatalog.ID_GAKUENHYOURYUU,
        GameCatalog.ID_MAIDNOSUSUME,
        GameCatalog.ID_DALKGAIDEN,
        GameCatalog.ID_MAMANYONYO,
        GameCatalog.ID_MAJONOSHOKUZAI,
        GameCatalog.ID_SABOTEN,
        GameCatalog.ID_DOUBLESENSEI,
        GameCatalog.ID_OJOUSAMA,
        GameCatalog.ID_EDORANZE,
        GameCatalog.ID_VANISH,
        GameCatalog.ID_HOKENSHITSU,
        GameCatalog.ID_KAMUNAGARA,
        GameCatalog.ID_ERUMEIFLOWER,
        GameCatalog.ID_ERUMEIWAKARE,
        GameCatalog.ID_MANANA1,
        GameCatalog.ID_MANANA2,
        GameCatalog.ID_MANANA3,
        GameCatalog.ID_MANANA4,
        GameCatalog.ID_MANANA5,
        GameCatalog.ID_TSUMASAKURA,
        GameCatalog.ID_SHAMANSSANCTUARY,
        GameCatalog.ID_ALIVEZ,
        GameCatalog.ID_DUNGEONSDOLLS,
        GameCatalog.ID_SUZUMIYA,
        GameCatalog.ID_SHIMAIMA,
        GameCatalog.ID_DAIBANCHOUGAIDEN,
        GameCatalog.ID_COSPLAYLEMON,
        GameCatalog.ID_WHIPHONEY,
        GameCatalog.ID_ONIMUSU,
        GameCatalog.ID_PROGRX,
        GameCatalog.ID_DPSVERN,
        GameCatalog.ID_SUKIIRONO,
        GameCatalog.ID_GIRLS,
        GameCatalog.ID_DEBUT,
        GameCatalog.ID_HARUKAVSESCA,
        GameCatalog.ID_HARUKANINJA,
        GameCatalog.ID_MEGANE,
        GameCatalog.ID_RACHELSAKURA,
        GameCatalog.ID_SABAKUNIKA,
        GameCatalog.ID_VANISHPALM,
        GameCatalog.ID_BLADEBRIDERS,
        GameCatalog.ID_DORAPEKO,
        GameCatalog.ID_HANIWAPETIT,
        GameCatalog.ID_YAKATA456,
        GameCatalog.ID_UMINIOCHITE,
        GameCatalog.ID_GAKUENHYOURYUU2,
        GameCatalog.ID_YOUSEI,
        GameCatalog.ID_TOBIRA,
        GameCatalog.ID_BUROBURO,
        GameCatalog.ID_KUDAKERO,
        GameCatalog.ID_LITTLEVAMPIRE,
        GameCatalog.ID_INTRUDER,
        GameCatalog.ID_CRESCENT,
        GameCatalog.ID_TENGU,
        GameCatalog.ID_DPS,
        GameCatalog.ID_YAKATA1,
        GameCatalog.ID_SDPSTONO,
        GameCatalog.ID_SDPSKAIZOKU,
        GameCatalog.ID_PROGOMAKE,
        GameCatalog.ID_AYUMIHINT,
        GameCatalog.ID_AYUMILIVE,
        GameCatalog.ID_NISENAGURI,
        GameCatalog.ID_CAROL,
        GameCatalog.ID_OTHELLOT,
        GameCatalog.ID_MASQUERADE,
        GameCatalog.ID_DEKIRUKANA,
        GameCatalog.ID_TATAKIKOROSHI,
        GameCatalog.ID_BALLOONPOP,
        GameCatalog.ID_HIYOKO2,
        GameCatalog.ID_SELFGAME,
        GameCatalog.ID_MOMOIROGUARDIAN,
        GameCatalog.ID_RANCE1CLASSIC,
        GameCatalog.ID_RANCE2CLASSIC,
        GameCatalog.ID_RANCE3CLASSIC,
        GameCatalog.ID_DPSSGFAHREN,
        GameCatalog.ID_DPSSGKATEI,
        GameCatalog.ID_DPSSGNOBUNAGA,
        GameCatalog.ID_DPSSG2ANTIQUE,
        GameCatalog.ID_DPSSG2IKENAI,
        GameCatalog.ID_DPSSG2AKAI,
        GameCatalog.ID_DPSSG3RABBIT,
        GameCatalog.ID_DPSSG3SHINKON,
        GameCatalog.ID_DPSSG3SOTSUGYOU,
        GameCatalog.ID_FUKEI,
        GameCatalog.ID_BUNKASAI,
        GameCatalog.ID_NINGYO -> true
        else -> false
    }

    fun isEscalayerRebootGameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_ESCALAYER_REBOOT

    fun isEscalayerGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (isEscalayerRebootGameDir(gameDir, dirNameFallback, saveDir) ||
            isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir)
        ) return false
        if (GameCatalog.isEscalayerGameDir(gameDir)) return true
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) && !it.name.equals("System39.ain", ignoreCase = true) }) {
                return false
            }
        }
        if (saveDir != null && saveDir.isDirectory) {
            if (saveDir.listFiles()?.any {
                    it.isFile && it.name.lowercase().startsWith("doki_s") && it.name.lowercase().endsWith(".asd")
                } == true &&
                !File(saveDir, "GlobalSave.asd").isFile &&
                !File(saveDir, "GlobalSaveData.asd").isFile
            ) {
                return true
            }
        }
        if (!dirNameFallback.isNullOrBlank()) {
            val lower = dirNameFallback.lowercase()
            if (GameCatalog.isEscalayerRebootAlias(lower)) {
                return false
            }
            if (lower == "escalayer" || lower.startsWith("escalayer-") || lower.contains("escalayer") ||
                lower.contains("超昂天使") || lower.contains("エスカレイヤー")
            ) {
                return true
            }
        }
        return false
    }

    fun isEvenicle2GameDir(
        gameDir: File?,
        dirNameFallback: String? = null,
        saveDir: File? = null
    ): Boolean =
        GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        ) == GameCatalog.ID_EVENICLE2

    fun isEvenicleGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        if (isRance10GameDir(gameDir, dirNameFallback, saveDir) ||
            isDohnaDohnaGameDir(gameDir, dirNameFallback, saveDir) ||
            isEvenicle2GameDir(gameDir, dirNameFallback, saveDir) ||
            isEscalayerRebootGameDir(gameDir, dirNameFallback, saveDir) ||
            isNonModifierBuiltInGameDir(gameDir, dirNameFallback, saveDir) ||
            isRance01GameDir(gameDir, dirNameFallback, saveDir) ||
            isRance02GameDir(gameDir, dirNameFallback, saveDir) ||
            isRance03GameDir(gameDir, dirNameFallback, saveDir) ||
            isRance06GameDir(gameDir, dirNameFallback, saveDir) ||
            isSengokuRanceGameDir(gameDir, dirNameFallback, saveDir) ||
            isRance08GameDir(gameDir, dirNameFallback, saveDir) ||
            isRance09GameDir(gameDir, dirNameFallback, saveDir) ||
            isEscalayerGameDir(gameDir, dirNameFallback, saveDir)
        ) {
            return false
        }
        val classified = GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        )
        if (!classified.startsWith(GameCatalog.PREFIX_CUSTOM) && classified != GameCatalog.ID_EVENICLE) {
            return false
        }
        if (gameDir != null && gameDir.isDirectory) {
            val files = gameDir.listFiles()
            if (files != null && files.any { it.isFile && it.name.endsWith(".ain", ignoreCase = true) }) {
                return files.any {
                    it.isFile && (
                        it.name.equals("Evenicle.ain", ignoreCase = true) ||
                            it.name.equals("Evenicle_EN.ain", ignoreCase = true)
                        )
                }
            }
        }
        if (saveDir != null && saveDir.isDirectory) {
            if ((File(saveDir, "CommonSystemData.sav").isFile || File(saveDir, "CommonOtherData.sav").isFile) &&
                !File(saveDir, "AFCommon.asd").isFile &&
                !File(saveDir, "AFBGMMode.asd").isFile &&
                !File(saveDir, "AFInfo.asd").isFile &&
                !File(saveDir, "GlobalSaveData.asd").isFile &&
                !File(saveDir, "SaveData5000.asd").isFile &&
                !File(saveDir, "GlobalSave.asd").isFile &&
                !File(saveDir, "Collection.asd").isFile
            ) {
                return true
            }
        }
        if (!dirNameFallback.isNullOrBlank()) {
            val lower = dirNameFallback.lowercase()
            if (lower == "evenicle" || lower.startsWith("evenicle-") ||
                lower.contains("イブニクル") || lower.contains("夏娃年代记")
            ) {
                return true
            }
        }
        return false
    }

    @JvmOverloads
    fun isEvenicleFamilyGameDir(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): Boolean {
        val id = GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        )
        if (GenericModifierRegistry.isEvenicleFamily(id)) return true
        return isEvenicleGameDir(gameDir, dirNameFallback, saveDir)
    }

    @JvmOverloads
    fun resolveGenericModifierGameId(gameDir: File?, dirNameFallback: String? = null, saveDir: File? = null): String? {
        val id = GameCatalog.classifyDirectory(
            gameDir = gameDir,
            dirName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: "",
            saveDir = saveDir,
            displayName = dirNameFallback ?: gameDir?.name ?: saveDir?.name ?: ""
        )
        return GenericModifierRegistry.find(id)?.id
    }

    fun syncNativeConfigPath(context: Context) {
        if (!loaded || loadedEngineIsSystem3) return
        try {
            nativeSetConfigPath(getConfigFilePath(context))
        } catch (_: Throwable) {
        }
    }

    private inline fun <T> withConfigRead(context: Context, block: (JSONObject) -> T): T =
        synchronized(configLock) {
            block(readConfigSnapshotLocked(context))
        }

    private fun readConfigJson(context: Context): JSONObject {
        synchronized(configLock) {
            val snap = readConfigSnapshotLocked(context)
            val raw = cachedConfigRaw
            return if (snap === cachedConfigJson) {
                try {
                    JSONObject(raw ?: snap.toString())
                } catch (_: Throwable) {
                    snap
                }
            } else {
                snap
            }
        }
    }

    private fun readConfigSnapshotLocked(context: Context): JSONObject {
        val cfgFile = File(context.filesDir, CONFIG_FILE_NAME)
        if (cfgFile.isFile) {
            val path = cfgFile.absolutePath
            val mtime = cfgFile.lastModified()
            val len = cfgFile.length()
            val cached = cachedConfigJson
            if (cached != null &&
                cachedConfigPath == path &&
                cachedConfigMtime == mtime &&
                cachedConfigLength == len
            ) {
                return cached
            }
            try {
                configDiskReadCountForTest++
                val json = JSONObject(cfgFile.readText(Charsets.UTF_8))
                val migratedV1 = json.optBoolean(KEY_FLOATING_DEFAULT_ON_V1, false)
                val ctrlDefaultOffV2 = json.optBoolean(KEY_CTRL_DEFAULT_OFF_V2, false)
                val disableStreamer = if (json.has(KEY_DISABLE_STREAMER_MODE)) {
                    json.optBoolean(KEY_DISABLE_STREAMER_MODE, false)
                } else {
                    (json.optInt(KEY_LOCK_MASK, 0) and LOCK_DISABLE_STREAMER_MODE) != 0
                }
                val rawMask = json.optInt(KEY_LOCK_MASK, 0)
                val mask = if (disableStreamer) {
                    rawMask or LOCK_DISABLE_STREAMER_MODE
                } else {
                    rawMask and LOCK_DISABLE_STREAMER_MODE.inv()
                }
                val dohnaMask = json.optInt(KEY_DOHNA_LOCK_MASK, 0) and LOCK_DD_ALL_MASK
                val evenicleMask = json.optInt(KEY_EVENICLE_LOCK_MASK, 0) and LOCK_EV_ALL_MASK
                val srMask = json.optInt(KEY_SR_LOCK_MASK, 0) and LOCK_SR_ALL_MASK
                val r01Mask = json.optInt(KEY_R01_LOCK_MASK, 0) and LOCK_R01_ALL_MASK
                val r02Mask = json.optInt(KEY_R02_LOCK_MASK, 0) and LOCK_R02_ALL_MASK
                val r03Mask = json.optInt(KEY_R03_LOCK_MASK, 0) and LOCK_R03_ALL_MASK
                val r08Mask = json.optInt(KEY_R08_LOCK_MASK, 0) and LOCK_R08_ALL_MASK
                val r09Mask = json.optInt(KEY_R09_LOCK_MASK, 0) and LOCK_R09_ALL_MASK
                val escMask = json.optInt(KEY_ESC_LOCK_MASK, 0) and LOCK_ESC_ALL_MASK
                json.put(KEY_DISABLE_STREAMER_MODE, disableStreamer)
                json.put(KEY_LOCK_MASK, mask)
                json.put(KEY_DOHNA_LOCK_MASK, dohnaMask)
                json.put(KEY_EVENICLE_LOCK_MASK, evenicleMask)
                json.put(KEY_SR_LOCK_MASK, srMask)
                json.put(KEY_R01_LOCK_MASK, r01Mask)
                json.put(KEY_R02_LOCK_MASK, r02Mask)
                json.put(KEY_R03_LOCK_MASK, r03Mask)
                json.put(KEY_R08_LOCK_MASK, r08Mask)
                json.put(KEY_R09_LOCK_MASK, r09Mask)
                json.put(KEY_ESC_LOCK_MASK, escMask)
                val hasLegacyUiScale = json.has(KEY_FONT_SCALE_PCT) || json.has(KEY_SCROLLBAR_SCALE_PCT)
                val fontScaleMap = sanitizeScaleMap(
                    json.optJSONObject(KEY_GAME_FONT_SCALE_PCT),
                    DEFAULT_FONT_SCALE_PCT,
                    ::clampFontScale
                )
                val sbScaleMap = sanitizeScaleMap(
                    json.optJSONObject(KEY_GAME_SCROLLBAR_SCALE_PCT),
                    DEFAULT_SCROLLBAR_SCALE_PCT,
                    ::clampScrollbarScale
                )
                val speedMap = sanitizeScaleMap(
                    json.optJSONObject(KEY_GAME_SPEED_PCT),
                    DEFAULT_GAME_SPEED_PCT,
                    ::clampGameSpeed
                )
                val audioMixerMap = sanitizeAudioMixerMap(json.optJSONObject(KEY_GAME_AUDIO_MIXER))
                json.remove(KEY_FONT_SCALE_PCT)
                json.remove(KEY_SCROLLBAR_SCALE_PCT)
                json.put(KEY_GAME_FONT_SCALE_PCT, fontScaleMap)
                json.put(KEY_GAME_SCROLLBAR_SCALE_PCT, sbScaleMap)
                json.put(KEY_GAME_SPEED_PCT, speedMap)
                json.put(KEY_GAME_AUDIO_MIXER, audioMixerMap)
                var needsSave = hasLegacyUiScale
                if (!migratedV1) {
                    json.put(KEY_FLOATING_ENABLED, true)
                    json.put(KEY_FLOATING_DEFAULT_ON_V1, true)
                    needsSave = true
                } else if (!json.has(KEY_FLOATING_ENABLED)) {
                    json.put(KEY_FLOATING_ENABLED, true)
                }
                if (!ctrlDefaultOffV2) {
                    json.put(KEY_CTRL_OVERLAY_ENABLED, false)
                    json.put(KEY_CTRL_OVERLAY_VISIBLE, false)
                    json.put(KEY_CTRL_DEFAULT_ON_V1, true)
                    json.put(KEY_CTRL_DEFAULT_OFF_V2, true)
                    needsSave = true
                } else {
                    if (!json.has(KEY_CTRL_OVERLAY_ENABLED)) {
                        json.put(KEY_CTRL_OVERLAY_ENABLED, false)
                    }
                    if (!json.optBoolean(KEY_CTRL_OVERLAY_ENABLED, false)) {
                        json.put(KEY_CTRL_OVERLAY_VISIBLE, false)
                    }
                }
                val screenshotEnabled = json.optBoolean(KEY_SCREENSHOT_OVERLAY_ENABLED, false)
                val (screenshotX, screenshotY) = sanitizeScreenshotOverlayPos(
                    json.optDouble(KEY_SCREENSHOT_OVERLAY_X, SCREENSHOT_OVERLAY_POS_UNSET.toDouble()),
                    json.optDouble(KEY_SCREENSHOT_OVERLAY_Y, SCREENSHOT_OVERLAY_POS_UNSET.toDouble())
                )
                json.put(KEY_SCREENSHOT_OVERLAY_ENABLED, screenshotEnabled)
                json.put(KEY_SCREENSHOT_OVERLAY_X, screenshotX.toDouble())
                json.put(KEY_SCREENSHOT_OVERLAY_Y, screenshotY.toDouble())
                if (needsSave) {
                    writeConfigJson(context, json)
                    return cachedConfigJson ?: json
                }
                cachedConfigPath = path
                cachedConfigMtime = mtime
                cachedConfigLength = len
                cachedConfigRaw = json.toString()
                cachedConfigJson = json
                return json
            } catch (_: Throwable) {
                invalidateConfigCacheLocked()
            }
        } else {
            invalidateConfigCacheLocked()
        }
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        val migratedV1 = prefs.getBoolean(KEY_FLOATING_DEFAULT_ON_V1, false)
        val ctrlDefaultOffV2 = prefs.getBoolean(KEY_CTRL_DEFAULT_OFF_V2, false)
        val floatingEnabled = if (!migratedV1) true else prefs.getBoolean(KEY_FLOATING_ENABLED, true)
        val ctrlEnabled = if (!ctrlDefaultOffV2) false else prefs.getBoolean(KEY_CTRL_OVERLAY_ENABLED, false)
        val ctrlVisible = if (!ctrlDefaultOffV2) false else (ctrlEnabled && prefs.getBoolean(KEY_CTRL_OVERLAY_VISIBLE, false))
        val screenshotEnabled = prefs.getBoolean(KEY_SCREENSHOT_OVERLAY_ENABLED, false)
        val (screenshotX, screenshotY) = sanitizeScreenshotOverlayPos(
            prefs.getFloat(KEY_SCREENSHOT_OVERLAY_X, SCREENSHOT_OVERLAY_POS_UNSET).toDouble(),
            prefs.getFloat(KEY_SCREENSHOT_OVERLAY_Y, SCREENSHOT_OVERLAY_POS_UNSET).toDouble()
        )
        val disableStreamer = if (prefs.contains(KEY_DISABLE_STREAMER_MODE)) {
            prefs.getBoolean(KEY_DISABLE_STREAMER_MODE, false)
        } else {
            (prefs.getInt(KEY_LOCK_MASK, 0) and LOCK_DISABLE_STREAMER_MODE) != 0
        }
        val rawMask = prefs.getInt(KEY_LOCK_MASK, 0)
        val mask = if (disableStreamer) {
            rawMask or LOCK_DISABLE_STREAMER_MODE
        } else {
            rawMask and LOCK_DISABLE_STREAMER_MODE.inv()
        }
        val dohnaMask = prefs.getInt(KEY_DOHNA_LOCK_MASK, 0) and LOCK_DD_ALL_MASK
        val evenicleMask = prefs.getInt(KEY_EVENICLE_LOCK_MASK, 0) and LOCK_EV_ALL_MASK
        val srMask = prefs.getInt(KEY_SR_LOCK_MASK, 0) and LOCK_SR_ALL_MASK
        val r01Mask = prefs.getInt(KEY_R01_LOCK_MASK, 0) and LOCK_R01_ALL_MASK
        val r02Mask = prefs.getInt(KEY_R02_LOCK_MASK, 0) and LOCK_R02_ALL_MASK
        val r03Mask = prefs.getInt(KEY_R03_LOCK_MASK, 0) and LOCK_R03_ALL_MASK
        val r08Mask = prefs.getInt(KEY_R08_LOCK_MASK, 0) and LOCK_R08_ALL_MASK
        val r09Mask = prefs.getInt(KEY_R09_LOCK_MASK, 0) and LOCK_R09_ALL_MASK
        val escMask = prefs.getInt(KEY_ESC_LOCK_MASK, 0) and LOCK_ESC_ALL_MASK
        val extraLocksMap = parseExtraLocksMap(prefs.getString(KEY_EXTRA_LOCKS, null))
        val fontScaleMap = parseScaleMapFromPrefs(
            prefs.getString(KEY_GAME_FONT_SCALE_PCT, null),
            DEFAULT_FONT_SCALE_PCT,
            ::clampFontScale
        )
        val sbScaleMap = parseScaleMapFromPrefs(
            prefs.getString(KEY_GAME_SCROLLBAR_SCALE_PCT, null),
            DEFAULT_SCROLLBAR_SCALE_PCT,
            ::clampScrollbarScale
        )
        val speedMap = parseScaleMapFromPrefs(
            prefs.getString(KEY_GAME_SPEED_PCT, null),
            DEFAULT_GAME_SPEED_PCT,
            ::clampGameSpeed
        )
        val audioMixerMap = parseAudioMixerMapFromPrefs(prefs.getString(KEY_GAME_AUDIO_MIXER, null))
        val json = JSONObject().apply {
            put(KEY_FLOATING_ENABLED, floatingEnabled)
            put(KEY_FLOATING_DEFAULT_ON_V1, true)
            put(KEY_CTRL_OVERLAY_ENABLED, ctrlEnabled)
            put(KEY_CTRL_DEFAULT_ON_V1, true)
            put(KEY_CTRL_DEFAULT_OFF_V2, true)
            put(KEY_CTRL_OVERLAY_VISIBLE, ctrlVisible)
            put(KEY_SCREENSHOT_OVERLAY_ENABLED, screenshotEnabled)
            put(KEY_SCREENSHOT_OVERLAY_X, screenshotX.toDouble())
            put(KEY_SCREENSHOT_OVERLAY_Y, screenshotY.toDouble())
            put(KEY_DISABLE_STREAMER_MODE, disableStreamer)
            put(KEY_LOCK_MASK, mask)
            put(KEY_DOHNA_LOCK_MASK, dohnaMask)
            put(KEY_EVENICLE_LOCK_MASK, evenicleMask)
            put(KEY_SR_LOCK_MASK, srMask)
            put(KEY_R01_LOCK_MASK, r01Mask)
            put(KEY_R02_LOCK_MASK, r02Mask)
            put(KEY_R03_LOCK_MASK, r03Mask)
            put(KEY_R08_LOCK_MASK, r08Mask)
            put(KEY_R09_LOCK_MASK, r09Mask)
            put(KEY_ESC_LOCK_MASK, escMask)
            if (extraLocksMap.length() > 0) put(KEY_EXTRA_LOCKS, extraLocksMap)
            put(KEY_GAME_FONT_SCALE_PCT, fontScaleMap)
            put(KEY_GAME_SCROLLBAR_SCALE_PCT, sbScaleMap)
            put(KEY_GAME_SPEED_PCT, speedMap)
            put(KEY_GAME_AUDIO_MIXER, audioMixerMap)
            put(KEY_CONFIG_SEQ, prefs.getInt(KEY_CONFIG_SEQ, 0))
        }
        if (!migratedV1 || !ctrlDefaultOffV2 ||
            prefs.contains(KEY_FONT_SCALE_PCT) || prefs.contains(KEY_SCROLLBAR_SCALE_PCT)
        ) {
            writeConfigJson(context, json)
            return cachedConfigJson ?: json
        }
        return json
    }

    private fun writeConfigJson(context: Context, json: JSONObject) {
        synchronized(configLock) {
            val floatingEnabled = json.optBoolean(KEY_FLOATING_ENABLED, true)
            val ctrlEnabled = json.optBoolean(KEY_CTRL_OVERLAY_ENABLED, false)
            val ctrlVisible = ctrlEnabled && json.optBoolean(KEY_CTRL_OVERLAY_VISIBLE, false)
            val screenshotEnabled = json.optBoolean(KEY_SCREENSHOT_OVERLAY_ENABLED, false)
            val (screenshotX, screenshotY) = sanitizeScreenshotOverlayPos(
                json.optDouble(KEY_SCREENSHOT_OVERLAY_X, SCREENSHOT_OVERLAY_POS_UNSET.toDouble()),
                json.optDouble(KEY_SCREENSHOT_OVERLAY_Y, SCREENSHOT_OVERLAY_POS_UNSET.toDouble())
            )
            val disableStreamer = if (json.has(KEY_DISABLE_STREAMER_MODE)) {
                json.optBoolean(KEY_DISABLE_STREAMER_MODE, false)
            } else {
                (json.optInt(KEY_LOCK_MASK, 0) and LOCK_DISABLE_STREAMER_MODE) != 0
            }
            val rawMask = json.optInt(KEY_LOCK_MASK, 0)
            val mask = if (disableStreamer) {
                rawMask or LOCK_DISABLE_STREAMER_MODE
            } else {
                rawMask and LOCK_DISABLE_STREAMER_MODE.inv()
            }
            val dohnaMask = json.optInt(KEY_DOHNA_LOCK_MASK, 0) and LOCK_DD_ALL_MASK
            val evenicleMask = json.optInt(KEY_EVENICLE_LOCK_MASK, 0) and LOCK_EV_ALL_MASK
            val srMask = json.optInt(KEY_SR_LOCK_MASK, 0) and LOCK_SR_ALL_MASK
            val r01Mask = json.optInt(KEY_R01_LOCK_MASK, 0) and LOCK_R01_ALL_MASK
            val r02Mask = json.optInt(KEY_R02_LOCK_MASK, 0) and LOCK_R02_ALL_MASK
            val r03Mask = json.optInt(KEY_R03_LOCK_MASK, 0) and LOCK_R03_ALL_MASK
            val r08Mask = json.optInt(KEY_R08_LOCK_MASK, 0) and LOCK_R08_ALL_MASK
            val r09Mask = json.optInt(KEY_R09_LOCK_MASK, 0) and LOCK_R09_ALL_MASK
            val escMask = json.optInt(KEY_ESC_LOCK_MASK, 0) and LOCK_ESC_ALL_MASK
            val fontScaleMap = sanitizeScaleMap(
                json.optJSONObject(KEY_GAME_FONT_SCALE_PCT),
                DEFAULT_FONT_SCALE_PCT,
                ::clampFontScale
            )
            val sbScaleMap = sanitizeScaleMap(
                json.optJSONObject(KEY_GAME_SCROLLBAR_SCALE_PCT),
                DEFAULT_SCROLLBAR_SCALE_PCT,
                ::clampScrollbarScale
            )
            val speedMap = sanitizeScaleMap(
                json.optJSONObject(KEY_GAME_SPEED_PCT),
                DEFAULT_GAME_SPEED_PCT,
                ::clampGameSpeed
            )
            val audioMixerMap = sanitizeAudioMixerMap(json.optJSONObject(KEY_GAME_AUDIO_MIXER))
            val nextSeq = json.optInt(KEY_CONFIG_SEQ, 0) + 1
            json.put(KEY_FLOATING_ENABLED, floatingEnabled)
            json.put(KEY_FLOATING_DEFAULT_ON_V1, true)
            json.put(KEY_CTRL_OVERLAY_ENABLED, ctrlEnabled)
            json.put(KEY_CTRL_DEFAULT_ON_V1, true)
            json.put(KEY_CTRL_DEFAULT_OFF_V2, true)
            json.put(KEY_CTRL_OVERLAY_VISIBLE, ctrlVisible)
            json.put(KEY_SCREENSHOT_OVERLAY_ENABLED, screenshotEnabled)
            json.put(KEY_SCREENSHOT_OVERLAY_X, screenshotX.toDouble())
            json.put(KEY_SCREENSHOT_OVERLAY_Y, screenshotY.toDouble())
            json.put(KEY_DISABLE_STREAMER_MODE, disableStreamer)
            json.put(KEY_LOCK_MASK, mask)
            json.put(KEY_DOHNA_LOCK_MASK, dohnaMask)
            json.put(KEY_EVENICLE_LOCK_MASK, evenicleMask)
            json.put(KEY_SR_LOCK_MASK, srMask)
            json.put(KEY_R01_LOCK_MASK, r01Mask)
            json.put(KEY_R02_LOCK_MASK, r02Mask)
            json.put(KEY_R03_LOCK_MASK, r03Mask)
            json.put(KEY_R08_LOCK_MASK, r08Mask)
            json.put(KEY_R09_LOCK_MASK, r09Mask)
            json.put(KEY_ESC_LOCK_MASK, escMask)
            json.remove(KEY_FONT_SCALE_PCT)
            json.remove(KEY_SCROLLBAR_SCALE_PCT)
            json.put(KEY_GAME_FONT_SCALE_PCT, fontScaleMap)
            json.put(KEY_GAME_SCROLLBAR_SCALE_PCT, sbScaleMap)
            json.put(KEY_GAME_SPEED_PCT, speedMap)
            json.put(KEY_GAME_AUDIO_MIXER, audioMixerMap)
            json.put(KEY_CONFIG_SEQ, nextSeq)
            val pid = Process.myPid()
            val tid = Thread.currentThread().id
            val seq = configTmpSeq.incrementAndGet()
            val cfgFile = File(context.filesDir, CONFIG_FILE_NAME)
            val tmpFile = File(context.filesDir, "$CONFIG_FILE_NAME.$pid.$tid.$seq.tmp")
            val payload = json.toString()
            invalidateConfigCacheLocked()
            try {
                context.filesDir.mkdirs()
                tmpFile.writeText(payload, Charsets.UTF_8)
                if (!tmpFile.renameTo(cfgFile)) {
                    cfgFile.writeText(payload, Charsets.UTF_8)
                }
                if (cfgFile.isFile) {
                    cachedConfigPath = cfgFile.absolutePath
                    cachedConfigMtime = cfgFile.lastModified()
                    cachedConfigLength = cfgFile.length()
                    cachedConfigRaw = payload
                    cachedConfigJson = JSONObject(payload)
                }
            } catch (_: Throwable) {
                invalidateConfigCacheLocked()
            } finally {
                if (tmpFile.exists()) {
                    tmpFile.delete()
                }
            }
            lastWrittenConfigSeq = nextSeq
        }
    }

    fun normalizeUiScaleGameKey(rawKey: String?): String? {
        if (rawKey.isNullOrBlank()) return null
        val trimmed = rawKey.trim().trimEnd('/', '\\')
        if (trimmed.isEmpty()) return null
        val sep = maxOf(trimmed.lastIndexOf('/'), trimmed.lastIndexOf('\\'))
        val base = (if (sep >= 0) trimmed.substring(sep + 1) else trimmed).trim()
        if (base.isEmpty() || base == "." || base == "..") return null
        return base
    }

    private fun sanitizeScaleMap(
        raw: JSONObject?,
        defaultPct: Int,
        clamp: (Int) -> Int
    ): JSONObject {
        val out = JSONObject()
        if (raw == null) return out
        val keys = raw.keys()
        while (keys.hasNext()) {
            val rawKey = keys.next()
            val normKey = normalizeUiScaleGameKey(rawKey) ?: continue
            val value = raw.opt(rawKey) as? Number ?: continue
            val clamped = clamp(value.toInt())
            if (clamped != defaultPct) {
                out.put(normKey, clamped)
            }
        }
        return out
    }

    private fun parseScaleMapFromPrefs(
        rawStr: String?,
        defaultPct: Int,
        clamp: (Int) -> Int
    ): JSONObject {
        if (rawStr.isNullOrBlank()) return JSONObject()
        return try {
            sanitizeScaleMap(JSONObject(rawStr), defaultPct, clamp)
        } catch (_: Throwable) {
            JSONObject()
        }
    }

    private fun sanitizeAudioMixerMap(raw: JSONObject?): JSONObject {
        val out = JSONObject()
        if (raw == null) return out
        val keys = raw.keys()
        while (keys.hasNext()) {
            val rawKey = keys.next()
            val normKey = normalizeUiScaleGameKey(rawKey) ?: continue
            val entry = raw.optJSONObject(rawKey) ?: continue
            val cfg = AudioMixerConfig(
                masterPct = entry.optInt("master", AUDIO_MIXER_DEFAULT_PCT),
                bgmPct = entry.optInt("bgm", AUDIO_MIXER_DEFAULT_PCT),
                sePct = entry.optInt("se", AUDIO_MIXER_DEFAULT_PCT),
                voicePct = entry.optInt("voice", AUDIO_MIXER_DEFAULT_PCT),
                muteMask = entry.optInt("muteMask", 0)
            ).clamped()
            if (!cfg.isDefault) {
                out.put(
                    normKey,
                    JSONObject()
                        .put("master", cfg.masterPct)
                        .put("bgm", cfg.bgmPct)
                        .put("se", cfg.sePct)
                        .put("voice", cfg.voicePct)
                        .put("muteMask", cfg.muteMask)
                )
            }
        }
        return out
    }

    private fun parseAudioMixerMapFromPrefs(rawStr: String?): JSONObject {
        if (rawStr.isNullOrBlank()) return JSONObject()
        return try {
            sanitizeAudioMixerMap(JSONObject(rawStr))
        } catch (_: Throwable) {
            JSONObject()
        }
    }

    fun clampFontScale(pct: Int): Int = pct.coerceIn(MIN_FONT_SCALE_PCT, MAX_FONT_SCALE_PCT)

    fun clampScrollbarScale(pct: Int): Int = pct.coerceIn(MIN_SCROLLBAR_SCALE_PCT, MAX_SCROLLBAR_SCALE_PCT)

    fun clampGameSpeed(pct: Int): Int = pct.coerceIn(MIN_GAME_SPEED_PCT, MAX_GAME_SPEED_PCT)

    @JvmOverloads
    fun formatGameSpeed(pct: Int, compact: Boolean = false): String {
        val clamped = clampGameSpeed(pct)
        val whole = clamped / 100
        val frac = clamped % 100
        return when {
            frac == 0 -> if (compact) "${whole}x" else "${whole}.0x"
            frac % 10 == 0 -> "${whole}.${frac / 10}x"
            else -> String.format(Locale.US, "%d.%02dx", whole, frac)
        }
    }

    fun clearActiveUiScaleGameKey() {
        activeUiScaleGameKey = null
        activeUiScaleFontPath = null
        activeGameSpeedKey = null
        activeAudioMixerKey = null
    }

    fun getFontScalePercent(context: Context, gameKey: String?): Int {
        val key = normalizeUiScaleGameKey(gameKey) ?: return DEFAULT_FONT_SCALE_PCT
        return withConfigRead(context) { json ->
            val map = json.optJSONObject(KEY_GAME_FONT_SCALE_PCT) ?: return@withConfigRead DEFAULT_FONT_SCALE_PCT
            val value = map.opt(key) as? Number ?: return@withConfigRead DEFAULT_FONT_SCALE_PCT
            clampFontScale(value.toInt())
        }
    }

    fun setFontScalePercent(context: Context, gameKey: String?, pct: Int) {
        val key = normalizeUiScaleGameKey(gameKey) ?: return
        val clamped = clampFontScale(pct)
        synchronized(configLock) {
            val json = readConfigJson(context)
            val map = json.optJSONObject(KEY_GAME_FONT_SCALE_PCT) ?: JSONObject()
            if (clamped == DEFAULT_FONT_SCALE_PCT) {
                map.remove(key)
            } else {
                map.put(key, clamped)
            }
            json.put(KEY_GAME_FONT_SCALE_PCT, map)
            writeConfigJson(context, json)
        }
        syncUiScaleToNativeIfActive(context, key)
    }

    fun clampLetterSpacing(pct: Int): Int = pct.coerceIn(MIN_LETTER_SPACING_PCT, MAX_LETTER_SPACING_PCT)

    fun getLetterSpacingPercent(context: Context, gameKey: String?): Int {
        val key = normalizeUiScaleGameKey(gameKey) ?: return DEFAULT_LETTER_SPACING_PCT
        return withConfigRead(context) { json ->
            val map = json.optJSONObject(KEY_GAME_LETTER_SPACING_PCT) ?: return@withConfigRead DEFAULT_LETTER_SPACING_PCT
            val value = map.opt(key) as? Number ?: return@withConfigRead DEFAULT_LETTER_SPACING_PCT
            clampLetterSpacing(value.toInt())
        }
    }

    fun setLetterSpacingPercent(context: Context, gameKey: String?, pct: Int) {
        val key = normalizeUiScaleGameKey(gameKey) ?: return
        val clamped = clampLetterSpacing(pct)
        synchronized(configLock) {
            val json = readConfigJson(context)
            val map = json.optJSONObject(KEY_GAME_LETTER_SPACING_PCT) ?: JSONObject()
            if (clamped == DEFAULT_LETTER_SPACING_PCT) {
                map.remove(key)
            } else {
                map.put(key, clamped)
            }
            json.put(KEY_GAME_LETTER_SPACING_PCT, map)
            writeConfigJson(context, json)
        }
        syncUiScaleToNativeIfActive(context, key)
    }

    /**
     * Clears both legacy per-game font scale and letter spacing overrides in a single atomic
     * config write (or zero writes if neither override was present).
     */
    fun resetLegacyFontOverrides(context: Context, gameKey: String?) {
        val key = normalizeUiScaleGameKey(gameKey) ?: return
        var changed = false
        synchronized(configLock) {
            val json = readConfigJson(context)
            val fontMap = json.optJSONObject(KEY_GAME_FONT_SCALE_PCT)
            if (fontMap != null && fontMap.has(key)) {
                fontMap.remove(key)
                json.put(KEY_GAME_FONT_SCALE_PCT, fontMap)
                changed = true
            }
            val spacingMap = json.optJSONObject(KEY_GAME_LETTER_SPACING_PCT)
            if (spacingMap != null && spacingMap.has(key)) {
                spacingMap.remove(key)
                json.put(KEY_GAME_LETTER_SPACING_PCT, spacingMap)
                changed = true
            }
            if (changed) {
                writeConfigJson(context, json)
            }
        }
        if (changed) {
            syncUiScaleToNativeIfActive(context, key)
        }
    }

    fun getScrollbarScalePercent(context: Context, gameKey: String?): Int {
        val key = normalizeUiScaleGameKey(gameKey) ?: return DEFAULT_SCROLLBAR_SCALE_PCT
        return withConfigRead(context) { json ->
            val map = json.optJSONObject(KEY_GAME_SCROLLBAR_SCALE_PCT) ?: return@withConfigRead DEFAULT_SCROLLBAR_SCALE_PCT
            val value = map.opt(key) as? Number ?: return@withConfigRead DEFAULT_SCROLLBAR_SCALE_PCT
            clampScrollbarScale(value.toInt())
        }
    }

    fun setScrollbarScalePercent(context: Context, gameKey: String?, pct: Int) {
        val key = normalizeUiScaleGameKey(gameKey) ?: return
        val clamped = clampScrollbarScale(pct)
        synchronized(configLock) {
            val json = readConfigJson(context)
            val map = json.optJSONObject(KEY_GAME_SCROLLBAR_SCALE_PCT) ?: JSONObject()
            if (clamped == DEFAULT_SCROLLBAR_SCALE_PCT) {
                map.remove(key)
            } else {
                map.put(key, clamped)
            }
            json.put(KEY_GAME_SCROLLBAR_SCALE_PCT, map)
            writeConfigJson(context, json)
        }
        syncUiScaleToNativeIfActive(context, key)
    }

    private fun syncUiScaleToNativeIfActive(context: Context, key: String) {
        if (!loaded || loadedEngineIsSystem3 || activeUiScaleGameKey != key) return
        syncUiScaleToNative(context, key)
    }

    fun syncUiScaleToNative(context: Context, gameKey: String?) {
        syncUiScaleToNative(context, gameKey, activeUiScaleFontPath)
    }

    fun syncUiScaleToNative(context: Context, gameKey: String?, fontPath: String?) {
        val fontId = FontAdjustments.fontIdForPath(context, fontPath)
        syncUiScaleToNativeWithFontId(context, gameKey, fontPath, fontId)
    }

    fun syncUiScaleToNativeWithFontId(
        context: Context,
        gameKey: String?,
        fontPath: String?,
        fontId: String
    ) {
        val key = normalizeUiScaleGameKey(gameKey)
        activeUiScaleGameKey = key
        activeUiScaleFontPath = fontPath
        if (!loaded || loadedEngineIsSystem3) return
        try {
            val (fontPct, sbPct, letterPct) = withConfigRead(context) { json ->
                if (key == null) {
                    Triple(DEFAULT_FONT_SCALE_PCT, DEFAULT_SCROLLBAR_SCALE_PCT, DEFAULT_LETTER_SPACING_PCT)
                } else {
                    val fMap = json.optJSONObject(KEY_GAME_FONT_SCALE_PCT)
                    val sMap = json.optJSONObject(KEY_GAME_SCROLLBAR_SCALE_PCT)
                    val lMap = json.optJSONObject(KEY_GAME_LETTER_SPACING_PCT)
                    val f = (fMap?.opt(key) as? Number)?.toInt()?.let(::clampFontScale) ?: DEFAULT_FONT_SCALE_PCT
                    val s = (sMap?.opt(key) as? Number)?.toInt()?.let(::clampScrollbarScale) ?: DEFAULT_SCROLLBAR_SCALE_PCT
                    val l = (lMap?.opt(key) as? Number)?.toInt()?.let(::clampLetterSpacing) ?: DEFAULT_LETTER_SPACING_PCT
                    Triple(f, s, l)
                }
            }
            val adj = if (key != null) {
                FontAdjustments.getValuesForFontId(context, key, fontId)
            } else {
                FontAdjustments.Values()
            }
            nativeSetConfigPath(getConfigFilePath(context))
            nativeSetUiScaleGameKey(key)
            nativeSetUiScale(adj.fontSizePercent ?: fontPct, sbPct)
            nativeSetLetterSpacing(adj.letterSpacingPercent ?: letterPct)
            nativeSetLineSpacing(adj.lineSpacingPercent ?: FontAdjustments.DEFAULT_LINE_SPACING_PCT)
            nativeSetOverflowGuard(adj.overflowGuard ?: true)
        } catch (_: Throwable) {
        }
    }

    fun getGameSpeedPercent(context: Context, gameKey: String?): Int {
        val key = normalizeUiScaleGameKey(gameKey) ?: return DEFAULT_GAME_SPEED_PCT
        return withConfigRead(context) { json ->
            val map = json.optJSONObject(KEY_GAME_SPEED_PCT) ?: return@withConfigRead DEFAULT_GAME_SPEED_PCT
            val value = map.opt(key) as? Number ?: return@withConfigRead DEFAULT_GAME_SPEED_PCT
            clampGameSpeed(value.toInt())
        }
    }

    fun setGameSpeedPercent(context: Context, gameKey: String?, pct: Int) {
        val key = normalizeUiScaleGameKey(gameKey)
        val clamped = clampGameSpeed(pct)
        if (key != null) {
            synchronized(configLock) {
                val json = readConfigJson(context)
                val map = json.optJSONObject(KEY_GAME_SPEED_PCT) ?: JSONObject()
                if (clamped == DEFAULT_GAME_SPEED_PCT) {
                    map.remove(key)
                } else {
                    map.put(key, clamped)
                }
                json.put(KEY_GAME_SPEED_PCT, map)
                writeConfigJson(context, json)
            }
        }
        if (loaded && !loadedEngineIsSystem3 && (key == null || activeGameSpeedKey == null || activeGameSpeedKey == key)) {
            applyLiveGameSpeedPreview(clamped)
        }
    }

    fun applyLiveGameSpeedPreview(pct: Int) {
        if (!loaded || loadedEngineIsSystem3) return
        try {
            nativeSetGameSpeed(clampGameSpeed(pct))
        } catch (_: Throwable) {
        }
    }

    fun syncGameSpeedToNative(context: Context, gameKey: String?) {
        val key = normalizeUiScaleGameKey(gameKey)
        activeGameSpeedKey = key
        if (!loaded || loadedEngineIsSystem3) return
        try {
            nativeSetGameSpeed(getGameSpeedPercent(context, key))
        } catch (_: Throwable) {
        }
    }

    fun getAudioMixerConfig(context: Context, gameKey: String?): AudioMixerConfig {
        val key = normalizeUiScaleGameKey(gameKey) ?: return AudioMixerConfig()
        return withConfigRead(context) { json ->
            val map = json.optJSONObject(KEY_GAME_AUDIO_MIXER) ?: return@withConfigRead AudioMixerConfig()
            val entry = map.optJSONObject(key) ?: return@withConfigRead AudioMixerConfig()
            AudioMixerConfig(
                masterPct = entry.optInt("master", AUDIO_MIXER_DEFAULT_PCT),
                bgmPct = entry.optInt("bgm", AUDIO_MIXER_DEFAULT_PCT),
                sePct = entry.optInt("se", AUDIO_MIXER_DEFAULT_PCT),
                voicePct = entry.optInt("voice", AUDIO_MIXER_DEFAULT_PCT),
                muteMask = entry.optInt("muteMask", 0)
            ).clamped()
        }
    }

    fun setAudioMixerConfig(context: Context, gameKey: String?, config: AudioMixerConfig) {
        val key = normalizeUiScaleGameKey(gameKey)
        val clamped = config.clamped()
        if (key != null) {
            synchronized(configLock) {
                val json = readConfigJson(context)
                val map = json.optJSONObject(KEY_GAME_AUDIO_MIXER) ?: JSONObject()
                if (clamped.isDefault) {
                    map.remove(key)
                } else {
                    val obj = JSONObject()
                        .put("master", clamped.masterPct)
                        .put("bgm", clamped.bgmPct)
                        .put("se", clamped.sePct)
                        .put("voice", clamped.voicePct)
                        .put("muteMask", clamped.muteMask)
                    map.put(key, obj)
                }
                json.put(KEY_GAME_AUDIO_MIXER, map)
                writeConfigJson(context, json)
            }
        }
        if (loaded && !loadedEngineIsSystem3 && (key == null || activeAudioMixerKey == null || activeAudioMixerKey == key)) {
            applyLiveAudioMixerPreview(clamped)
        }
    }

    fun applyLiveAudioMixerPreview(config: AudioMixerConfig) {
        if (!loaded || loadedEngineIsSystem3) return
        val clamped = config.clamped()
        try {
            nativeSetAudioMixer(
                clamped.masterPct,
                clamped.bgmPct,
                clamped.sePct,
                clamped.voicePct,
                clamped.muteMask
            )
        } catch (_: Throwable) {
        }
    }

    fun syncAudioMixerToNative(context: Context, gameKey: String?) {
        val key = normalizeUiScaleGameKey(gameKey)
        activeAudioMixerKey = key
        if (!loaded || loadedEngineIsSystem3) return
        applyLiveAudioMixerPreview(getAudioMixerConfig(context, key))
    }

    fun getNativeAudioMixerState(): NativeAudioMixerState {
        if (!loaded || loadedEngineIsSystem3) {
            return NativeAudioMixerState(false, false, false, AudioMixerConfig())
        }
        return try {
            val raw = nativeGetAudioMixerJson()
            val j = JSONObject(raw)
            val cfg = AudioMixerConfig(
                masterPct = j.optInt("master", AUDIO_MIXER_DEFAULT_PCT),
                bgmPct = j.optInt("bgm", AUDIO_MIXER_DEFAULT_PCT),
                sePct = j.optInt("se", AUDIO_MIXER_DEFAULT_PCT),
                voicePct = j.optInt("voice", AUDIO_MIXER_DEFAULT_PCT),
                muteMask = j.optInt("muteMask", 0)
            ).clamped()
            NativeAudioMixerState(
                supported = j.optBoolean("supported", false),
                initialized = j.optBoolean("initialized", false),
                hasVoice = j.optBoolean("hasVoice", false),
                config = cfg
            )
        } catch (_: Throwable) {
            NativeAudioMixerState(false, false, false, AudioMixerConfig())
        }
    }

    fun formatAudioMixerBadge(
        cfg: AudioMixerConfig,
        tr: (String, String, String) -> String
    ): String {
        val c = cfg.clamped()
        if (c.isMuted(AUDIO_MIXER_MUTE_MASTER) || c.masterPct == 0) {
            return tr("已静音", "ミュート", "Muted")
        }
        if (c.isDefault) {
            return tr("默认", "標準", "Default")
        }
        val diffs = mutableListOf<String>()
        if (c.masterPct != 100) {
            diffs.add(tr("主${c.masterPct}%", "全体${c.masterPct}%", "Master ${c.masterPct}%"))
        }
        if (c.isMuted(AUDIO_MIXER_MUTE_BGM)) {
            diffs.add(tr("BGM静音", "BGM消音", "BGM Muted"))
        } else if (c.bgmPct != 100) {
            diffs.add("BGM ${c.bgmPct}%")
        }
        if (c.isMuted(AUDIO_MIXER_MUTE_SE)) {
            diffs.add(tr("SE静音", "SE消音", "SE Muted"))
        } else if (c.sePct != 100) {
            diffs.add("SE ${c.sePct}%")
        }
        if (c.isMuted(AUDIO_MIXER_MUTE_VOICE)) {
            diffs.add(tr("语音静音", "音声消音", "Voice Muted"))
        } else if (c.voicePct != 100) {
            diffs.add(tr("语音${c.voicePct}%", "音声${c.voicePct}%", "Voice ${c.voicePct}%"))
        }
        return if (diffs.size == 1) diffs[0] else tr("已调音", "カスタム", "Custom")
    }

    @JvmName("parseQuickSaveListJson")
    internal fun parseQuickSaveListJson(raw: String): QuickSaveListResult {
        return try {
            val j = JSONObject(raw)
            val supported = j.optBoolean("supported", false)
            val arr = j.optJSONArray("slots")
            val list = mutableListOf<QuickSaveSlotInfo>()
            if (arr != null) {
                for (i in 0 until arr.length()) {
                    val item = arr.optJSONObject(i) ?: continue
                    val thumb = item.optString("thumbnailPath", "").takeIf { it.isNotBlank() }
                    list.add(
                        QuickSaveSlotInfo(
                            slot = item.optInt("slot", i + 1),
                            exists = item.optBoolean("exists", false),
                            compatible = item.optBoolean("compatible", false),
                            timestampMs = item.optLong("timestampMs", 0L),
                            thumbnailPath = thumb,
                            sizeBytes = item.optLong("sizeBytes", 0L)
                        )
                    )
                }
            }
            val parsedMaxSlots = j.optInt("maxSlots", 0)
            val maxSlots = if (parsedMaxSlots > 0) parsedMaxSlots else list.size
            QuickSaveListResult(supported, maxSlots, list)
        } catch (_: Throwable) {
            QuickSaveListResult(false, 0, emptyList())
        }
    }

    fun listQuickSaves(): QuickSaveListResult {
        if (!loadedEngineIsSystem4) {
            return QuickSaveListResult(false, 0, emptyList())
        }
        return try {
            parseQuickSaveListJson(nativeQuickSaveListJson())
        } catch (_: Throwable) {
            QuickSaveListResult(false, 0, emptyList())
        }
    }

    @JvmName("parseQuickSaveOpResult")
    internal fun parseQuickSaveOpResult(raw: String, fallbackSlot: Int): QuickSaveOpResult {
        return try {
            val j = JSONObject(raw)
            QuickSaveOpResult(
                ok = j.optBoolean("ok", false),
                slot = j.optInt("slot", fallbackSlot),
                timestampMs = j.optLong("timestampMs", 0L),
                thumbnailPath = j.optString("thumbnailPath", "").takeIf { it.isNotBlank() },
                error = j.optString("error", "").takeIf { it.isNotBlank() }
            )
        } catch (_: Throwable) {
            QuickSaveOpResult(false, fallbackSlot, 0L, null, "parse_error")
        }
    }

    fun quickSave(slot: Int): QuickSaveOpResult {
        if (!loadedEngineIsSystem4) {
            return QuickSaveOpResult(false, slot, 0L, null, "unsupported")
        }
        return try {
            parseQuickSaveOpResult(nativeQuickSave(slot), slot)
        } catch (_: Throwable) {
            QuickSaveOpResult(false, slot, 0L, null, "jni_error")
        }
    }

    fun quickLoad(slot: Int): QuickSaveOpResult {
        if (!loadedEngineIsSystem4) {
            return QuickSaveOpResult(false, slot, 0L, null, "unsupported")
        }
        return try {
            parseQuickSaveOpResult(nativeQuickLoad(slot), slot)
        } catch (_: Throwable) {
            QuickSaveOpResult(false, slot, 0L, null, "jni_error")
        }
    }

    fun quickSaveDelete(slot: Int): QuickSaveOpResult {
        if (!loadedEngineIsSystem4) {
            return QuickSaveOpResult(false, slot, 0L, null, "unsupported")
        }
        return try {
            parseQuickSaveOpResult(nativeQuickSaveDelete(slot), slot)
        } catch (_: Throwable) {
            QuickSaveOpResult(false, slot, 0L, null, "jni_error")
        }
    }

    fun getConfigSeq(context: Context): Int {
        return withConfigRead(context) { it.optInt(KEY_CONFIG_SEQ, 0) }
    }

    @JvmOverloads
    fun syncLockMaskFromNative(context: Context, expectedConfigSeq: Int = -1): Int {
        if (!loadedEngineIsSystem4) return if (expectedConfigSeq >= 0) expectedConfigSeq else getConfigSeq(context)
        return try {
            val liveMask = nativeGetLiveLocks()
            val dohnaLiveMask = getDohnaLiveLocks()
            val evenicleLiveMask = getEvenicleLiveLocks()
            val srLiveMask = getSrLiveLocks()
            val r01LiveMask = getR01LiveLocks()
            val r02LiveMask = getR02LiveLocks()
            val r03LiveMask = getR03LiveLocks()
            val r08LiveMask = getR08LiveLocks()
            val r09LiveMask = getR09LiveLocks()
            val extraLiveMasks = LinkedHashMap<String, Int>()
            for (spec in GenericModifierRegistry.all) {
                if (!spec.usesStringActions) {
                    val key = normalizeGenericLockKey(spec.id)
                    val m = try {
                        nativeGetGameLiveLocks(key) and spec.allLocksMask
                    } catch (_: Throwable) {
                        0
                    }
                    extraLiveMasks[key] = m
                }
            }
            synchronized(configLock) {
                val json = readConfigJson(context)
                val diskSeq = json.optInt(KEY_CONFIG_SEQ, 0)
                if (shouldSkipStaleConfigWrite(diskSeq, expectedConfigSeq)) {
                    return expectedConfigSeq
                }
                val savedMask = json.optInt(KEY_LOCK_MASK, 0)
                val savedDohnaMask = json.optInt(KEY_DOHNA_LOCK_MASK, 0) and LOCK_DD_ALL_MASK
                val savedEvenicleMask = json.optInt(KEY_EVENICLE_LOCK_MASK, 0) and LOCK_EV_ALL_MASK
                val savedSrMask = json.optInt(KEY_SR_LOCK_MASK, 0) and LOCK_SR_ALL_MASK
                val savedR01Mask = json.optInt(KEY_R01_LOCK_MASK, 0) and LOCK_R01_ALL_MASK
                val savedR02Mask = json.optInt(KEY_R02_LOCK_MASK, 0) and LOCK_R02_ALL_MASK
                val savedR03Mask = json.optInt(KEY_R03_LOCK_MASK, 0) and LOCK_R03_ALL_MASK
                val savedR08Mask = json.optInt(KEY_R08_LOCK_MASK, 0) and LOCK_R08_ALL_MASK
                val savedR09Mask = json.optInt(KEY_R09_LOCK_MASK, 0) and LOCK_R09_ALL_MASK
                val extraMap = json.optJSONObject(KEY_EXTRA_LOCKS) ?: JSONObject()
                var extraChanged = false
                for ((key, liveVal) in extraLiveMasks) {
                    val savedVal = extraMap.optInt(key, 0)
                    if (liveVal != savedVal) {
                        extraChanged = true
                        if (liveVal == 0) extraMap.remove(key) else extraMap.put(key, liveVal)
                    }
                }
                if (extraChanged || liveMask != savedMask ||
                    dohnaLiveMask != savedDohnaMask ||
                    evenicleLiveMask != savedEvenicleMask ||
                    srLiveMask != savedSrMask ||
                    r01LiveMask != savedR01Mask ||
                    r02LiveMask != savedR02Mask ||
                    r03LiveMask != savedR03Mask ||
                    r08LiveMask != savedR08Mask ||
                    r09LiveMask != savedR09Mask
                ) {
                    json.put(KEY_DISABLE_STREAMER_MODE, (liveMask and LOCK_DISABLE_STREAMER_MODE) != 0)
                    json.put(KEY_LOCK_MASK, liveMask)
                    json.put(KEY_DOHNA_LOCK_MASK, dohnaLiveMask)
                    json.put(KEY_EVENICLE_LOCK_MASK, evenicleLiveMask)
                    json.put(KEY_SR_LOCK_MASK, srLiveMask)
                    json.put(KEY_R01_LOCK_MASK, r01LiveMask)
                    json.put(KEY_R02_LOCK_MASK, r02LiveMask)
                    json.put(KEY_R03_LOCK_MASK, r03LiveMask)
                    json.put(KEY_R08_LOCK_MASK, r08LiveMask)
                    json.put(KEY_R09_LOCK_MASK, r09LiveMask)
                    json.put(KEY_EXTRA_LOCKS, extraMap)
                    writeConfigJson(context, json)
                }
                json.optInt(KEY_CONFIG_SEQ, 0)
            }
        } catch (_: Throwable) {
            getConfigSeq(context)
        }
    }

    fun isFloatingEnabled(context: Context): Boolean {
        return withConfigRead(context) { it.optBoolean(KEY_FLOATING_ENABLED, true) }
    }

    fun setFloatingEnabled(context: Context, enabled: Boolean) {
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_FLOATING_ENABLED, enabled)
            writeConfigJson(context, json)
        }
    }

    fun isCtrlOverlayEnabled(context: Context): Boolean {
        return withConfigRead(context) { it.optBoolean(KEY_CTRL_OVERLAY_ENABLED, false) }
    }

    fun setCtrlOverlayEnabled(context: Context, enabled: Boolean) {
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_CTRL_OVERLAY_ENABLED, enabled)
            json.put(KEY_CTRL_OVERLAY_VISIBLE, enabled)
            writeConfigJson(context, json)
        }
    }

    fun isCtrlOverlayVisible(context: Context): Boolean {
        return withConfigRead(context) { json ->
            json.optBoolean(KEY_CTRL_OVERLAY_ENABLED, false) &&
                json.optBoolean(KEY_CTRL_OVERLAY_VISIBLE, false)
        }
    }

    fun setCtrlOverlayVisible(context: Context, visible: Boolean) {
        synchronized(configLock) {
            val json = readConfigJson(context)
            val enabled = json.optBoolean(KEY_CTRL_OVERLAY_ENABLED, false)
            json.put(KEY_CTRL_OVERLAY_VISIBLE, enabled && visible)
            writeConfigJson(context, json)
        }
    }

    fun isCtrlEdgeToggleEnabled(context: Context): Boolean {
        return withConfigRead(context) { it.optBoolean(KEY_CTRL_EDGE_TOGGLE_ENABLED, true) }
    }

    fun setCtrlEdgeToggleEnabled(context: Context, enabled: Boolean) {
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_CTRL_EDGE_TOGGLE_ENABLED, enabled)
            writeConfigJson(context, json)
        }
    }

    private fun sanitizeScreenshotOverlayPos(rawX: Double, rawY: Double): Pair<Float, Float> {
        if (!rawX.isFinite() || !rawY.isFinite() || rawX < 0.0 || rawY < 0.0) {
            return SCREENSHOT_OVERLAY_POS_UNSET to SCREENSHOT_OVERLAY_POS_UNSET
        }
        return rawX.toFloat().coerceIn(0f, 1f) to rawY.toFloat().coerceIn(0f, 1f)
    }

    fun hasCustomScreenshotOverlayPosition(pos: Pair<Float, Float>): Boolean =
        pos.first.isFinite() && pos.second.isFinite() && pos.first in 0f..1f && pos.second in 0f..1f

    @JvmOverloads
    fun isScreenshotOverlayEnabled(
        context: Context,
        @Suppress("UNUSED_PARAMETER") dir: String? = null
    ): Boolean {
        return withConfigRead(context) { it.optBoolean(KEY_SCREENSHOT_OVERLAY_ENABLED, false) }
    }

    fun setScreenshotOverlayEnabled(context: Context, enabled: Boolean) {
        setScreenshotOverlayEnabled(context, null, enabled)
    }

    fun setScreenshotOverlayEnabled(
        context: Context,
        @Suppress("UNUSED_PARAMETER") dir: String?,
        enabled: Boolean
    ) {
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_SCREENSHOT_OVERLAY_ENABLED, enabled)
            writeConfigJson(context, json)
        }
    }

    @JvmOverloads
    fun getScreenshotOverlayPosition(
        context: Context,
        @Suppress("UNUSED_PARAMETER") dir: String? = null
    ): Pair<Float, Float> {
        return withConfigRead(context) { json ->
            sanitizeScreenshotOverlayPos(
                json.optDouble(KEY_SCREENSHOT_OVERLAY_X, SCREENSHOT_OVERLAY_POS_UNSET.toDouble()),
                json.optDouble(KEY_SCREENSHOT_OVERLAY_Y, SCREENSHOT_OVERLAY_POS_UNSET.toDouble())
            )
        }
    }

    fun setScreenshotOverlayPosition(context: Context, nx: Float, ny: Float) {
        setScreenshotOverlayPosition(context, null, nx, ny)
    }

    fun setScreenshotOverlayPosition(
        context: Context,
        @Suppress("UNUSED_PARAMETER") dir: String?,
        nx: Float,
        ny: Float
    ) {
        if (!nx.isFinite() || !ny.isFinite()) return
        val cx = nx.coerceIn(0f, 1f)
        val cy = ny.coerceIn(0f, 1f)
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_SCREENSHOT_OVERLAY_X, cx.toDouble())
            json.put(KEY_SCREENSHOT_OVERLAY_Y, cy.toDouble())
            writeConfigJson(context, json)
        }
    }

    fun resetScreenshotOverlayPosition(context: Context) {
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_SCREENSHOT_OVERLAY_X, SCREENSHOT_OVERLAY_POS_UNSET.toDouble())
            json.put(KEY_SCREENSHOT_OVERLAY_Y, SCREENSHOT_OVERLAY_POS_UNSET.toDouble())
            writeConfigJson(context, json)
        }
    }

    fun getSavedLockMask(context: Context): Int {
        return withConfigRead(context) { it.optInt(KEY_LOCK_MASK, 0) }
    }

    fun getLiveLockCount(context: Context): Int {
        return Integer.bitCount(getSavedLockMask(context) and LOCK_DISABLE_STREAMER_MODE.inv())
    }

    fun setSavedLockMask(context: Context, mask: Int) {
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_DISABLE_STREAMER_MODE, (mask and LOCK_DISABLE_STREAMER_MODE) != 0)
            json.put(KEY_LOCK_MASK, mask)
            writeConfigJson(context, json)
        }
        if (loadedEngineIsSystem4) {
            try {
                nativeSetConfigPath(getConfigFilePath(context))
                nativeSetLiveLocks(mask)
            } catch (_: Throwable) {
            }
        }
    }

    fun setLiveLocksOnlyMask(context: Context, liveMask: Int) {
        val merged = synchronized(configLock) {
            val keepStreamer = isDisableStreamerModeEnabled(context)
            if (keepStreamer) {
                (liveMask and LOCK_DISABLE_STREAMER_MODE.inv()) or LOCK_DISABLE_STREAMER_MODE
            } else {
                liveMask and LOCK_DISABLE_STREAMER_MODE.inv()
            }
        }
        setSavedLockMask(context, merged)
    }

    /**
     * Returns the Rance 10 field updates required for 100% treasure drops without mutating
     * combat stats such as `itemStar` or `partyIsFixStatus`.
     */
    fun treasure100ActionParams(): Map<String, Int> = linkedMapOf(
        "perFindTreasure" to 999,
        "treasureNotGetCount" to 99,
        "rareLuck" to 999,
    )

    /**
     * Builds the Rance 10 action / save-mod JSON for 100% treasure drops from
     * [treasure100ActionParams].
     */
    fun createTreasure100ActionJson(): JSONObject = JSONObject().apply {
        for ((key, value) in treasure100ActionParams()) {
            put(key, value)
        }
    }

    /**
     * Computes the updated Rance 10 bitmask when enabling a live lock bit, preserving all
     * existing live lock bits and [LOCK_DISABLE_STREAMER_MODE].
     */
    fun computeEnabledLiveLockMask(
        currentMask: Int,
        disableStreamerMode: Boolean,
        lockBit: Int,
    ): Int {
        val liveBits = (currentMask or lockBit) and LOCK_DISABLE_STREAMER_MODE.inv()
        val keepStreamer = disableStreamerMode || (currentMask and LOCK_DISABLE_STREAMER_MODE) != 0
        return if (keepStreamer) (liveBits or LOCK_DISABLE_STREAMER_MODE) else liveBits
    }

    /**
     * Persistently enables a Rance 10 live lock bit while preserving existing live locks and
     * the streamer-mode flag, pushing the merged mask to native when loaded.
     */
    fun enableLiveLockBit(context: Context, lockBit: Int): Int {
        val merged = synchronized(configLock) {
            computeEnabledLiveLockMask(
                getSavedLockMask(context),
                isDisableStreamerModeEnabled(context),
                lockBit,
            )
        }
        setSavedLockMask(context, merged)
        return merged
    }

    fun isDisableStreamerModeEnabled(context: Context): Boolean {
        return withConfigRead(context) { it.optBoolean(KEY_DISABLE_STREAMER_MODE, false) }
    }

    fun setDisableStreamerModeEnabled(context: Context, enabled: Boolean) {
        val next = synchronized(configLock) {
            val cur = getSavedLockMask(context)
            if (enabled) (cur or LOCK_DISABLE_STREAMER_MODE) else (cur and LOCK_DISABLE_STREAMER_MODE.inv())
        }
        setSavedLockMask(context, next)
    }

    fun getSavedDohnaLockMask(context: Context): Int {
        return withConfigRead(context) { it.optInt(KEY_DOHNA_LOCK_MASK, 0) and LOCK_DD_ALL_MASK }
    }

    fun getDohnaLiveLockCount(context: Context): Int {
        return Integer.bitCount(getSavedDohnaLockMask(context))
    }

    fun setSavedDohnaLockMask(context: Context, mask: Int) {
        val clean = mask and LOCK_DD_ALL_MASK
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_DOHNA_LOCK_MASK, clean)
            writeConfigJson(context, json)
        }
        if (loadedEngineIsSystem4) {
            try {
                nativeSetConfigPath(getConfigFilePath(context))
                setDohnaLiveLocks(clean)
            } catch (_: Throwable) {
            }
        }
    }

    fun setDohnaLiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetDohnaLiveLocks(mask and LOCK_DD_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getDohnaLiveLocks(): Int {
        if (!loadedEngineIsSystem4) return 0
        return try {
            nativeGetDohnaLiveLocks() and LOCK_DD_ALL_MASK
        } catch (_: Throwable) {
            0
        }
    }

    fun getSavedEvenicleLockMask(context: Context): Int {
        return withConfigRead(context) { it.optInt(KEY_EVENICLE_LOCK_MASK, 0) and LOCK_EV_ALL_MASK }
    }

    fun getEvenicleLiveLockCount(context: Context): Int {
        return Integer.bitCount(getSavedEvenicleLockMask(context))
    }

    fun setSavedEvenicleLockMask(context: Context, mask: Int) {
        val clean = mask and LOCK_EV_ALL_MASK
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(KEY_EVENICLE_LOCK_MASK, clean)
            writeConfigJson(context, json)
        }
        if (loadedEngineIsSystem4) {
            try {
                nativeSetConfigPath(getConfigFilePath(context))
                setEvenicleLiveLocks(clean)
            } catch (_: Throwable) {
            }
        }
    }

    fun setEvenicleLiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetEvenicleLiveLocks(mask and LOCK_EV_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getEvenicleLiveLocks(): Int {
        if (!loadedEngineIsSystem4) return 0
        return try {
            nativeGetEvenicleLiveLocks() and LOCK_EV_ALL_MASK
        } catch (_: Throwable) {
            0
        }
    }

    private fun getSavedMaskedLock(context: Context, key: String, allMask: Int): Int {
        return withConfigRead(context) { it.optInt(key, 0) and allMask }
    }

    private fun setSavedMaskedLock(
        context: Context,
        key: String,
        allMask: Int,
        mask: Int,
        pushNative: (Int) -> Unit,
        isSystem35: Boolean = false
    ) {
        val clean = mask and allMask
        synchronized(configLock) {
            val json = readConfigJson(context)
            json.put(key, clean)
            writeConfigJson(context, json)
        }
        if (loaded && !loadedEngineIsSystem3 && loadedEngineIsSystem35 == isSystem35) {
            try {
                if (!isSystem35) {
                    nativeSetConfigPath(getConfigFilePath(context))
                }
                pushNative(clean)
            } catch (_: Throwable) {
            }
        }
    }

    private fun safeGetNativeMask(allMask: Int, reader: () -> Int): Int {
        if (!loadedEngineIsSystem4) return 0
        return try {
            reader() and allMask
        } catch (_: Throwable) {
            0
        }
    }

    fun getSavedSrLockMask(context: Context): Int = getSavedMaskedLock(context, KEY_SR_LOCK_MASK, LOCK_SR_ALL_MASK)
    fun getSrLiveLockCount(context: Context): Int = Integer.bitCount(getSavedSrLockMask(context))
    fun setSavedSrLockMask(context: Context, mask: Int) =
        setSavedMaskedLock(context, KEY_SR_LOCK_MASK, LOCK_SR_ALL_MASK, mask, ::setSrLiveLocks)

    fun setSrLiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetSrLiveLocks(mask and LOCK_SR_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getSrLiveLocks(): Int = safeGetNativeMask(LOCK_SR_ALL_MASK) { nativeGetSrLiveLocks() }

    fun getSavedR01LockMask(context: Context): Int = getSavedMaskedLock(context, KEY_R01_LOCK_MASK, LOCK_R01_ALL_MASK)
    fun getR01LiveLockCount(context: Context): Int = Integer.bitCount(getSavedR01LockMask(context))
    fun setSavedR01LockMask(context: Context, mask: Int) =
        setSavedMaskedLock(context, KEY_R01_LOCK_MASK, LOCK_R01_ALL_MASK, mask, ::setR01LiveLocks)

    fun setR01LiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetR01LiveLocks(mask and LOCK_R01_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getR01LiveLocks(): Int {
        if (!loadedEngineIsSystem4) return 0
        return try {
            nativeGetR01LiveLocks() and LOCK_R01_ALL_MASK
        } catch (_: Throwable) {
            0
        }
    }

    fun getSavedR02LockMask(context: Context): Int = getSavedMaskedLock(context, KEY_R02_LOCK_MASK, LOCK_R02_ALL_MASK)
    fun getR02LiveLockCount(context: Context): Int = Integer.bitCount(getSavedR02LockMask(context))
    fun setSavedR02LockMask(context: Context, mask: Int) =
        setSavedMaskedLock(context, KEY_R02_LOCK_MASK, LOCK_R02_ALL_MASK, mask, ::setR02LiveLocks)

    fun setR02LiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetR02LiveLocks(mask and LOCK_R02_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getR02LiveLocks(): Int {
        if (!loadedEngineIsSystem4) return 0
        return try {
            nativeGetR02LiveLocks() and LOCK_R02_ALL_MASK
        } catch (_: Throwable) {
            0
        }
    }

    fun getSavedR03LockMask(context: Context): Int = getSavedMaskedLock(context, KEY_R03_LOCK_MASK, LOCK_R03_ALL_MASK)
    fun getR03LiveLockCount(context: Context): Int = Integer.bitCount(getSavedR03LockMask(context))
    fun setSavedR03LockMask(context: Context, mask: Int) =
        setSavedMaskedLock(context, KEY_R03_LOCK_MASK, LOCK_R03_ALL_MASK, mask, ::setR03LiveLocks)

    fun setR03LiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetR03LiveLocks(mask and LOCK_R03_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getR03LiveLocks(): Int = safeGetNativeMask(LOCK_R03_ALL_MASK) { nativeGetR03LiveLocks() }

    fun getSavedR08LockMask(context: Context): Int = getSavedMaskedLock(context, KEY_R08_LOCK_MASK, LOCK_R08_ALL_MASK)
    fun getR08LiveLockCount(context: Context): Int = Integer.bitCount(getSavedR08LockMask(context))
    fun setSavedR08LockMask(context: Context, mask: Int) =
        setSavedMaskedLock(context, KEY_R08_LOCK_MASK, LOCK_R08_ALL_MASK, mask, ::setR08LiveLocks)

    fun setR08LiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetR08LiveLocks(mask and LOCK_R08_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getR08LiveLocks(): Int = safeGetNativeMask(LOCK_R08_ALL_MASK) { nativeGetR08LiveLocks() }

    fun getSavedR09LockMask(context: Context): Int = getSavedMaskedLock(context, KEY_R09_LOCK_MASK, LOCK_R09_ALL_MASK)
    fun getR09LiveLockCount(context: Context): Int = Integer.bitCount(getSavedR09LockMask(context))
    fun setSavedR09LockMask(context: Context, mask: Int) =
        setSavedMaskedLock(context, KEY_R09_LOCK_MASK, LOCK_R09_ALL_MASK, mask, ::setR09LiveLocks)

    fun setR09LiveLocks(mask: Int) {
        if (!loadedEngineIsSystem4) return
        try {
            nativeSetR09LiveLocks(mask and LOCK_R09_ALL_MASK)
        } catch (_: Throwable) {
        }
    }

    fun getR09LiveLocks(): Int = safeGetNativeMask(LOCK_R09_ALL_MASK) { nativeGetR09LiveLocks() }

    fun getSavedEscLockMask(context: Context): Int = getSavedMaskedLock(context, KEY_ESC_LOCK_MASK, LOCK_ESC_ALL_MASK)
    fun getEscLiveLockCount(context: Context): Int = Integer.bitCount(getSavedEscLockMask(context))
    fun setSavedEscLockMask(context: Context, mask: Int) =
        setSavedMaskedLock(context, KEY_ESC_LOCK_MASK, LOCK_ESC_ALL_MASK, mask, { clean ->
            nativeSetLiveLocks(clean)
        }, isSystem35 = true)

    private fun parseExtraLocksMap(raw: String?): JSONObject {
        if (raw.isNullOrBlank()) return JSONObject()
        return try {
            val parsed = JSONObject(raw)
            val clean = JSONObject()
            val it = parsed.keys()
            while (it.hasNext()) {
                val k = it.next()
                val v = parsed.optInt(k, 0)
                if (v != 0) clean.put(k, v)
            }
            clean
        } catch (_: Throwable) {
            JSONObject()
        }
    }

    private fun normalizeGenericLockKey(gameId: String): String =
        if (gameId == GameCatalog.ID_ESCALAYER_REBOOT) "escalayerreboot" else gameId

    fun syncAllSavedSystem4LocksToNative(context: Context) {
        if (!loadedEngineIsSystem4) return
        val json = readConfigJson(context)
        nativeSetLiveLocks(json.optInt(KEY_LOCK_MASK, 0))
        setDohnaLiveLocks(json.optInt(KEY_DOHNA_LOCK_MASK, 0) and LOCK_DD_ALL_MASK)
        setEvenicleLiveLocks(json.optInt(KEY_EVENICLE_LOCK_MASK, 0) and LOCK_EV_ALL_MASK)
        setSrLiveLocks(json.optInt(KEY_SR_LOCK_MASK, 0) and LOCK_SR_ALL_MASK)
        setR01LiveLocks(json.optInt(KEY_R01_LOCK_MASK, 0) and LOCK_R01_ALL_MASK)
        setR02LiveLocks(json.optInt(KEY_R02_LOCK_MASK, 0) and LOCK_R02_ALL_MASK)
        setR03LiveLocks(json.optInt(KEY_R03_LOCK_MASK, 0) and LOCK_R03_ALL_MASK)
        setR08LiveLocks(json.optInt(KEY_R08_LOCK_MASK, 0) and LOCK_R08_ALL_MASK)
        setR09LiveLocks(json.optInt(KEY_R09_LOCK_MASK, 0) and LOCK_R09_ALL_MASK)
        val extraMap = json.optJSONObject(KEY_EXTRA_LOCKS)
        for (spec in GenericModifierRegistry.all) {
            if (!spec.usesStringActions) {
                val mask = if (extraMap != null) {
                    val key = normalizeGenericLockKey(spec.id)
                    extraMap.optInt(key, extraMap.optInt(spec.id, 0)) and spec.allLocksMask
                } else {
                    0
                }
                setGenericLiveLocks(spec.id, mask)
            }
        }
    }

    fun getSavedGenericLockMask(context: Context, gameId: String): Int {
        val spec = GenericModifierRegistry.find(gameId)
        val key = normalizeGenericLockKey(gameId)
        val raw = withConfigRead(context) { json ->
            val map = json.optJSONObject(KEY_EXTRA_LOCKS) ?: return@withConfigRead 0
            map.optInt(key, map.optInt(gameId, 0))
        }
        return if (spec != null) (raw and spec.allLocksMask) else raw
    }

    fun getGenericLiveLockCount(context: Context, gameId: String): Int =
        Integer.bitCount(getSavedGenericLockMask(context, gameId))

    @JvmOverloads
    fun setSavedGenericLockMask(context: Context, gameId: String, mask: Int, isSystem35: Boolean = false) {
        val spec = GenericModifierRegistry.find(gameId)
        val clean = if (spec != null) (mask and spec.allLocksMask) else mask
        val key = normalizeGenericLockKey(gameId)
        val isStringActionGame = isSystem35 || (spec?.usesStringActions == true)
        synchronized(configLock) {
            val json = readConfigJson(context)
            val map = json.optJSONObject(KEY_EXTRA_LOCKS) ?: JSONObject()
            if (key != gameId) map.remove(gameId)
            if (clean == 0) {
                map.remove(key)
            } else {
                map.put(key, clean)
            }
            json.put(KEY_EXTRA_LOCKS, map)
            writeConfigJson(context, json)
        }
        if (loaded) {
            try {
                val isSys3Spec = spec?.isSystem3 == true
                val isSys35Spec = if (spec != null) spec.isSystem35 else isSystem35
                when {
                    loadedEngineIsSystem3 && isSys3Spec -> {
                        nativeSetGameLiveLocks(key, clean)
                        try {
                            org.libsdl.app.SDLActivity.nativeSetenv("ALICEHUB_SYS3_MODIFIER_LOCKS", clean.toString())
                        } catch (_: Throwable) {
                        }
                    }
                    loadedEngineIsSystem35 && isSys35Spec -> {
                        nativeSetLiveLocks(clean)
                    }
                    loadedEngineIsSystem4 && !isStringActionGame -> {
                        nativeSetConfigPath(getConfigFilePath(context))
                        nativeSetGameLiveLocks(key, clean)
                    }
                }
            } catch (_: Throwable) {
            }
        }
    }

    fun setGenericLiveLocks(gameId: String, mask: Int) {
        if (!loaded || loadedEngineIsSystem35) return
        val spec = GenericModifierRegistry.find(gameId)
        if (loadedEngineIsSystem3) {
            if (spec == null || !spec.isSystem3) return
        } else {
            if (spec != null && spec.usesStringActions) return
        }
        val clean = if (spec != null) (mask and spec.allLocksMask) else mask
        try {
            nativeSetGameLiveLocks(normalizeGenericLockKey(gameId), clean)
            if (loadedEngineIsSystem3) {
                try {
                    org.libsdl.app.SDLActivity.nativeSetenv("ALICEHUB_SYS3_MODIFIER_LOCKS", clean.toString())
                } catch (_: Throwable) {
                }
            }
        } catch (_: Throwable) {
        }
    }

    @JvmOverloads
    fun syncGenericS35LockMaskFromNative(context: Context, gameId: String, expectedConfigSeq: Int = -1): Int {
        if (!loaded || !loadedEngineIsSystem35) return if (expectedConfigSeq >= 0) expectedConfigSeq else getConfigSeq(context)
        val spec = GenericModifierRegistry.find(gameId)
            ?: return if (expectedConfigSeq >= 0) expectedConfigSeq else getConfigSeq(context)
        val key = normalizeGenericLockKey(gameId)
        return try {
            val live = nativeGetLiveLocks() and spec.allLocksMask
            synchronized(configLock) {
                val json = readConfigJson(context)
                val diskSeq = json.optInt(KEY_CONFIG_SEQ, 0)
                if (shouldSkipStaleConfigWrite(diskSeq, expectedConfigSeq)) {
                    return expectedConfigSeq
                }
                val map = json.optJSONObject(KEY_EXTRA_LOCKS) ?: JSONObject()
                val saved = map.optInt(key, map.optInt(gameId, 0)) and spec.allLocksMask
                if (live != saved || (key != gameId && map.has(gameId))) {
                    if (key != gameId) map.remove(gameId)
                    if (live == 0) map.remove(key) else map.put(key, live)
                    json.put(KEY_EXTRA_LOCKS, map)
                    writeConfigJson(context, json)
                }
                json.optInt(KEY_CONFIG_SEQ, 0)
            }
        } catch (_: Throwable) {
            if (expectedConfigSeq >= 0) expectedConfigSeq else getConfigSeq(context)
        }
    }

    @JvmOverloads
    fun syncEscLockMaskFromNative(context: Context, expectedConfigSeq: Int = -1): Int {
        if (!loaded || !loadedEngineIsSystem35) return if (expectedConfigSeq >= 0) expectedConfigSeq else getConfigSeq(context)
        return try {
            val escLive = nativeGetLiveLocks() and LOCK_ESC_ALL_MASK
            synchronized(configLock) {
                val json = readConfigJson(context)
                val diskSeq = json.optInt(KEY_CONFIG_SEQ, 0)
                if (shouldSkipStaleConfigWrite(diskSeq, expectedConfigSeq)) {
                    return expectedConfigSeq
                }
                val savedEsc = json.optInt(KEY_ESC_LOCK_MASK, 0) and LOCK_ESC_ALL_MASK
                if (escLive != savedEsc) {
                    json.put(KEY_ESC_LOCK_MASK, escLive)
                    writeConfigJson(context, json)
                }
                json.optInt(KEY_CONFIG_SEQ, 0)
            }
        } catch (_: Throwable) {
            if (expectedConfigSeq >= 0) expectedConfigSeq else getConfigSeq(context)
        }
    }

    fun readStreamerModeForDir(saveDir: File): Int {
        val f1 = File(saveDir, "GameConfig.asd")
        val f2 = File(File(saveDir, "SaveData"), "GameConfig.asd")
        val target = if (f1.isFile) f1 else if (f2.isFile) f2 else return -1
        if (!ensureLoaded()) return -1
        return try {
            nativeReadStreamerMode(target.absolutePath)
        } catch (_: Throwable) {
            -1
        }
    }

    fun writeStreamerModeForDir(saveDir: File, streamerModeEnabled: Boolean): Boolean {
        val f1 = File(saveDir, "GameConfig.asd")
        val f2 = File(File(saveDir, "SaveData"), "GameConfig.asd")
        if (!f1.isFile && !f2.isFile) return false
        if (!ensureLoaded()) return false
        var anyOk = false
        try {
            if (f1.isFile && nativeWriteStreamerMode(f1.absolutePath, streamerModeEnabled)) {
                anyOk = true
            }
            if (f2.isFile && nativeWriteStreamerMode(f2.absolutePath, streamerModeEnabled)) {
                anyOk = true
            }
        } catch (_: Throwable) {
        }
        return anyOk
    }

    fun hasFullUnlockBackup(saveDir: File): Boolean {
        val names = listOf("Collection.asd", "GlobalSave.asd", "AFCGMode.asd", "AFBGMMode.asd")
        val subSaveData = File(saveDir, "SaveData")
        return names.any {
            File(saveDir, it + UNLOCK_BAK_SUFFIX).isFile ||
                File(subSaveData, it + UNLOCK_BAK_SUFFIX).isFile
        }
    }

    fun restoreFullUnlockBackup(saveDir: File): Int {
        val names = listOf("Collection.asd", "GlobalSave.asd", "AFCGMode.asd", "AFBGMMode.asd")
        var restored = 0
        val subSaveData = File(saveDir, "SaveData")
        for (name in names) {
            val bak = File(saveDir, name + UNLOCK_BAK_SUFFIX)
            val dst = File(saveDir, name)
            if (bak.isFile) {
                bak.copyTo(dst, overwrite = true)
                bak.delete()
                restored++
            }
            if (subSaveData.isDirectory) {
                val subBak = File(subSaveData, name + UNLOCK_BAK_SUFFIX)
                val subDst = File(subSaveData, name)
                if (subBak.isFile) {
                    subBak.copyTo(subDst, overwrite = true)
                    subBak.delete()
                }
            }
        }
        return restored
    }

    @JvmOverloads
    fun backupSaveFileBeforeMod(file: File, recordAbsent: Boolean = false): File {
        val bak = File(file.parentFile, file.name + MOD_BAK_SUFFIX)
        val absent = File(file.parentFile, file.name + MOD_ABSENT_SUFFIX)
        if (file.isFile) {
            absent.delete()
            file.copyTo(bak, overwrite = true)
        } else if (recordAbsent && !bak.isFile) {
            file.parentFile?.mkdirs()
            absent.writeText("", Charsets.UTF_8)
        }
        return bak
    }

    fun hasModBackup(file: File): Boolean {
        if (File(file.parentFile, file.name + MOD_BAK_SUFFIX).isFile) return true
        return File(file.parentFile, file.name + MOD_ABSENT_SUFFIX).isFile && file.isFile
    }

    fun restoreModBackup(file: File): Boolean {
        val bak = File(file.parentFile, file.name + MOD_BAK_SUFFIX)
        val absent = File(file.parentFile, file.name + MOD_ABSENT_SUFFIX)
        if (bak.isFile) {
            bak.copyTo(file, overwrite = true)
            absent.delete()
            return true
        }
        if (absent.isFile) {
            val deleted = !file.exists() || file.delete()
            absent.delete()
            return deleted
        }
        return false
    }

    private fun resolveActiveGlobalSaveDir(saveDir: File): File {
        val sub = File(saveDir, "SaveData")
        if (File(saveDir, "GlobalSave.asd").isFile ||
            File(saveDir, "Collection.asd").isFile ||
            File(saveDir, "CommonSystemData.sav").isFile
        ) {
            return saveDir
        }
        if (File(sub, "GlobalSave.asd").isFile ||
            File(sub, "Collection.asd").isFile ||
            File(sub, "CommonSystemData.sav").isFile
        ) {
            return sub
        }
        return saveDir
    }

    fun hasGlobalSaveFiles(saveDir: File): Boolean {
        val sub = File(saveDir, "SaveData")
        return File(saveDir, "GlobalSave.asd").isFile ||
            File(saveDir, "Collection.asd").isFile ||
            File(saveDir, "CommonSystemData.sav").isFile ||
            File(sub, "GlobalSave.asd").isFile ||
            File(sub, "Collection.asd").isFile ||
            File(sub, "CommonSystemData.sav").isFile
    }

    fun isGlobalSaveModFieldAvailable(saveDir: File, key: String): Boolean {
        val name = when (key) {
            "gamePlayCount", "itemStarRank", "setAllCharRank", "setTakeOverCardCount" -> "GlobalSave.asd"
            "leaderAtkRatio", "trophyExpBonus", "trophyStatusMaxPer" -> "Collection.asd"
            else -> return hasGlobalSaveFiles(saveDir)
        }
        return File(saveDir, name).isFile || File(File(saveDir, "SaveData"), name).isFile
    }

    fun parseGlobalSaveFlagEdit(input: String, initial: String): Int? {
        val value = input.toIntOrNull()
        if (value == 0 || value == 1) return value
        if (value != null && value == initial.toIntOrNull()) return null
        throw IllegalArgumentException()
    }

    fun backupGlobalSaveFilesBeforeMod(saveDir: File) {
        val activeDir = resolveActiveGlobalSaveDir(saveDir)
        val sub = File(saveDir, "SaveData")
        for (dir in listOf(saveDir, sub)) {
            if (!dir.isDirectory && dir != activeDir) continue
            val g = File(dir, "GlobalSave.asd")
            val c = File(dir, "Collection.asd")
            val s = File(dir, "CommonSystemData.sav")
            if (g.isFile) backupSaveFileBeforeMod(g)
            if (c.isFile) backupSaveFileBeforeMod(c)
            if (s.isFile || dir == activeDir) {
                backupSaveFileBeforeMod(s, recordAbsent = true)
            }
        }
    }

    fun hasGlobalSaveModBackup(saveDir: File): Boolean {
        val sub = File(saveDir, "SaveData")
        val names = listOf("GlobalSave.asd", "Collection.asd", "CommonSystemData.sav")
        return names.any { name ->
            hasModBackup(File(saveDir, name)) ||
                (sub.isDirectory && hasModBackup(File(sub, name)))
        }
    }

    fun restoreGlobalSaveModBackup(saveDir: File): Boolean {
        val sub = File(saveDir, "SaveData")
        val names = listOf("GlobalSave.asd", "Collection.asd", "CommonSystemData.sav")
        var anyOk = false
        for (name in names) {
            if (restoreModBackup(File(saveDir, name))) anyOk = true
            if (sub.isDirectory && restoreModBackup(File(sub, name))) anyOk = true
        }
        return anyOk
    }

    fun readGlobalSaveSummaryForDir(saveDir: File): String {
        val sub = File(saveDir, "SaveData")
        val g1 = File(saveDir, "GlobalSave.asd")
        val g2 = File(sub, "GlobalSave.asd")
        val c1 = File(saveDir, "Collection.asd")
        val c2 = File(sub, "Collection.asd")
        val s1 = File(saveDir, "CommonSystemData.sav")
        val s2 = File(sub, "CommonSystemData.sav")
        var gp = if (g1.isFile) g1.absolutePath else if (g2.isFile) g2.absolutePath else ""
        val cp = if (c1.isFile) c1.absolutePath else if (c2.isFile) c2.absolutePath else ""
        if (gp.isEmpty() && cp.isEmpty()) {
            if (s1.isFile) {
                gp = g1.absolutePath
            } else if (s2.isFile) {
                gp = g2.absolutePath
            }
        }
        return nativeReadGlobalSaveSummary(gp, cp)
    }

    fun writeGlobalSaveModForDir(saveDir: File, modSpec: String): Boolean {
        val sub = File(saveDir, "SaveData")
        val g1 = File(saveDir, "GlobalSave.asd")
        val g2 = File(sub, "GlobalSave.asd")
        val c1 = File(saveDir, "Collection.asd")
        val c2 = File(sub, "Collection.asd")
        val s1 = File(saveDir, "CommonSystemData.sav")
        val s2 = File(sub, "CommonSystemData.sav")
        var gp = if (g1.isFile) g1.absolutePath else if (g2.isFile) g2.absolutePath else ""
        val cp = if (c1.isFile) c1.absolutePath else if (c2.isFile) c2.absolutePath else ""
        if (gp.isEmpty() && cp.isEmpty()) {
            if (s1.isFile) {
                gp = g1.absolutePath
            } else if (s2.isFile) {
                gp = g2.absolutePath
            } else {
                return false
            }
        }
        return nativeWriteGlobalSaveMod(gp, cp, modSpec)
    }

    @JvmStatic
    external fun nativeReadLocalSaveSummary(path: String): String

    @JvmStatic
    external fun nativeWriteLocalSaveMod(path: String, modSpec: String): Boolean

    @JvmStatic
    external fun nativeReadGlobalSaveSummary(globalPath: String, collectionPath: String): String

    @JvmStatic
    external fun nativeWriteGlobalSaveMod(globalPath: String, collectionPath: String, modSpec: String): Boolean

    @JvmStatic
    external fun nativeGetLiveStateJson(): String

    @JvmStatic
    external fun nativeSetLiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetLiveLocks(): Int

    @JvmStatic
    external fun nativeSetDohnaLiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetDohnaLiveLocks(): Int

    @JvmStatic
    external fun nativeSetEvenicleLiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetEvenicleLiveLocks(): Int

    @JvmStatic
    external fun nativeSetSrLiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetSrLiveLocks(): Int

    @JvmStatic
    external fun nativeSetR01LiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetR01LiveLocks(): Int

    @JvmStatic
    external fun nativeSetR02LiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetR02LiveLocks(): Int

    @JvmStatic
    external fun nativeSetR03LiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetR03LiveLocks(): Int

    @JvmStatic
    external fun nativeSetR08LiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetR08LiveLocks(): Int

    @JvmStatic
    external fun nativeSetR09LiveLocks(mask: Int)

    @JvmStatic
    external fun nativeGetR09LiveLocks(): Int

    @JvmStatic
    external fun nativeGetCurrentGame(): String

    @JvmStatic
    external fun nativeSetGameLiveLocks(gameId: String, mask: Int)

    @JvmStatic
    external fun nativeGetGameLiveLocks(gameId: String): Int

    @JvmStatic
    external fun nativeApplyLiveAction(actionSpec: String)

    fun getFloatingMenuOrder(ctx: Context): List<String> {
        val raw = ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_FLOATING_MENU_ORDER, null)
            ?: return emptyList()
        if (raw.isBlank()) return emptyList()
        val seen = LinkedHashSet<String>()
        for (part in raw.split(',')) {
            val id = part.trim()
            if (id.isNotEmpty() && seen.size < 64) {
                seen.add(id)
            }
        }
        return seen.toList()
    }

    fun setFloatingMenuOrder(ctx: Context, order: List<String>) {
        val clean = LinkedHashSet<String>()
        for (raw in order) {
            val id = raw.trim()
            if (id.isNotEmpty() && clean.size < 64) {
                clean.add(id)
            }
        }
        val prefs = ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        if (clean.isEmpty()) {
            prefs.edit().remove(KEY_FLOATING_MENU_ORDER).apply()
        } else {
            prefs.edit().putString(KEY_FLOATING_MENU_ORDER, clean.joinToString(",")).apply()
        }
    }

    fun clearFloatingMenuOrder(ctx: Context) {
        ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .remove(KEY_FLOATING_MENU_ORDER)
            .apply()
    }

    fun <T> applyFloatingMenuOrder(
        entries: List<T>,
        savedOrder: List<String>,
        idOf: (T) -> String
    ): List<T> {
        if (savedOrder.isEmpty() || entries.size <= 1) return entries
        val byId = LinkedHashMap<String, T>(entries.size)
        for (entry in entries) {
            byId.putIfAbsent(idOf(entry), entry)
        }
        val out = ArrayList<T>(entries.size)
        val emitted = HashSet<String>(entries.size)
        for (id in savedOrder) {
            val entry = byId[id]
            if (entry != null && emitted.add(id)) {
                out.add(entry)
            }
        }
        for (entry in entries) {
            val id = idOf(entry)
            if (emitted.add(id)) {
                out.add(entry)
            }
        }
        return out
    }

    fun mergeFloatingMenuOrder(
        previousSaved: List<String>,
        visibleNewOrder: List<String>
    ): List<String> {
        val visibleSet = visibleNewOrder.toHashSet()
        val out = ArrayList<String>(maxOf(previousSaved.size, visibleNewOrder.size))
        val emitted = HashSet<String>()
        var cursor = 0
        for (id in previousSaved) {
            if (visibleSet.contains(id)) {
                while (cursor < visibleNewOrder.size && emitted.contains(visibleNewOrder[cursor])) {
                    cursor++
                }
                if (cursor < visibleNewOrder.size) {
                    val nextId = visibleNewOrder[cursor++]
                    out.add(nextId)
                    emitted.add(nextId)
                }
            } else if (id.isNotBlank() && emitted.add(id)) {
                out.add(id)
            }
        }
        while (cursor < visibleNewOrder.size) {
            val nextId = visibleNewOrder[cursor++]
            if (nextId.isNotBlank() && emitted.add(nextId)) {
                out.add(nextId)
            }
        }
        return out
    }

    @JvmStatic
    external fun nativeReadStreamerMode(configPath: String): Int

    @JvmStatic
    external fun nativeWriteStreamerMode(configPath: String, enabled: Boolean): Boolean

    @JvmStatic
    external fun nativeSetConfigPath(path: String)

    @JvmStatic
    external fun nativeSetCtrlSkip(enabled: Boolean)

    @JvmStatic
    external fun nativeGetCtrlSkip(): Boolean

    @JvmStatic
    external fun nativeRestartGame()

    fun restartGame() {
        try {
            nativeRestartGame()
        } catch (_: Throwable) {
        }
    }

    @JvmStatic
    external fun nativeQuitGame()

    fun quitGame(): Boolean {
        return try {
            nativeQuitGame()
            true
        } catch (_: Throwable) {
            false
        }
    }

    @JvmStatic
    external fun nativeSetUiScaleGameKey(gameKey: String?)

    @JvmStatic
    external fun nativeSetUiScale(fontPct: Int, scrollbarPct: Int)

    @JvmStatic
    external fun nativeGetFontScale(): Int

    @JvmStatic
    external fun nativeGetScrollbarScale(): Int

    @JvmStatic
    external fun nativeSetLetterSpacing(pct: Int)

    @JvmStatic
    external fun nativeGetLetterSpacing(): Int

    @JvmStatic
    external fun nativeSetLineSpacing(pct: Int)

    @JvmStatic
    external fun nativeGetLineSpacing(): Int

    @JvmStatic
    external fun nativeSetOverflowGuard(enabled: Boolean)

    @JvmStatic
    external fun nativeGetOverflowGuard(): Boolean

    @JvmStatic
    external fun nativeReloadUpscaler()

    fun reloadUpscalerNative() {
        if (!loaded) return
        try {
            nativeReloadUpscaler()
        } catch (_: UnsatisfiedLinkError) {
        } catch (_: Throwable) {
        }
    }

    @JvmStatic
    external fun nativeSetGameSpeed(speedPct: Int)

    @JvmStatic
    external fun nativeGetGameSpeed(): Int

    @JvmStatic
    external fun nativeSetAudioMixer(
        masterPct: Int,
        bgmPct: Int,
        sePct: Int,
        voicePct: Int,
        muteMask: Int
    )

    @JvmStatic
    external fun nativeGetAudioMixerJson(): String

    @JvmStatic
    external fun nativeQuickSave(slot: Int): String

    @JvmStatic
    external fun nativeQuickLoad(slot: Int): String

    @JvmStatic
    external fun nativeQuickSaveListJson(): String

    @JvmStatic
    external fun nativeQuickSaveDelete(slot: Int): String

    @JvmStatic
    external fun nativeExportPcSaveFile(srcPath: String, dstPath: String): Boolean

    @JvmStatic
    external fun nativeExportPcSaveFileWithAin(srcPath: String, dstPath: String, ainPath: String?): Boolean

    @JvmStatic
    external fun nativeSaveFileHasXSystem4OnlyState(srcPath: String): Boolean

    fun isX4ssSaveFile(file: File): Boolean {
        if (!file.isFile || file.length() < 8L) return false
        return try {
            file.inputStream().use { input ->
                val hdr = ByteArray(8)
                if (input.read(hdr) != 8) return@use false
                hdr[0] == 'X'.code.toByte() &&
                    hdr[1] == '4'.code.toByte() &&
                    hdr[2] == 'S'.code.toByte() &&
                    hdr[3] == 'S'.code.toByte() &&
                    hdr[4].toInt() == 1 &&
                    hdr[5].toInt() == 0 &&
                    hdr[6].toInt() == 0 &&
                    hdr[7].toInt() == 0
            }
        } catch (_: Throwable) {
            false
        }
    }

    fun isJsonDebugSaveFile(file: File): Boolean {
        if (!file.isFile || file.length() < 2L) return false
        val lower = file.name.lowercase(java.util.Locale.ROOT)
        if (!lower.endsWith(".asd") && !lower.endsWith(".sav") && !lower.endsWith(".rsm")) return false
        return try {
            file.inputStream().use { input ->
                val buf = ByteArray(64)
                val n = input.read(buf)
                if (n <= 0) return@use false
                var idx = 0
                if (n >= 3 && buf[0] == 0xEF.toByte() && buf[1] == 0xBB.toByte() && buf[2] == 0xBF.toByte()) {
                    idx = 3
                }
                while (idx < n) {
                    val b = buf[idx].toInt() and 0xFF
                    if (b == ' '.code || b == '\t'.code || b == '\r'.code || b == '\n'.code) {
                        idx++
                    } else {
                        return@use b == '{'.code
                    }
                }
                false
            }
        } catch (_: Throwable) {
            false
        }
    }

    fun hasXSystem4OnlyState(file: File): Boolean {
        if (!file.isFile || file.length() < 2L) return false
        if (isJsonDebugSaveFile(file)) return true
        if (file.length() < 4L) return false
        if (!ensureLoaded()) return false
        return try {
            nativeSaveFileHasXSystem4OnlyState(file.absolutePath)
        } catch (_: Throwable) {
            false
        }
    }

    private fun readChunk(input: java.io.InputStream, buf: ByteArray): Int {
        var total = 0
        while (total < buf.size) {
            val n = input.read(buf, total, buf.size - total)
            if (n < 0) break
            total += n
        }
        return total
    }

    internal fun filesDiffer(a: File, b: File): Boolean {
        if (a.length() != b.length()) return true
        val bufA = ByteArray(64 * 1024)
        val bufB = ByteArray(64 * 1024)
        a.inputStream().use { inA ->
            b.inputStream().use { inB ->
                while (true) {
                    val nA = readChunk(inA, bufA)
                    val nB = readChunk(inB, bufB)
                    if (nA != nB) return true
                    if (nA == 0) return false
                    for (i in 0 until nA) {
                        if (bufA[i] != bufB[i]) return true
                    }
                }
            }
        }
    }

    @Throws(java.io.IOException::class)
    internal fun stageSaveFileForPcInternal(
        srcFile: File,
        scratchDir: File,
        ainPath: String? = null,
        exporter: (File, File, String?) -> Boolean
    ): Pair<File, Boolean> {
        val isX4ss = isX4ssSaveFile(srcFile)
        scratchDir.mkdirs()
        val tmpOut = File.createTempFile("pc_conv_", ".bin", scratchDir)
        var keep = false
        try {
            val effectiveAin = ainPath?.takeIf { it.isNotBlank() }
            if (!exporter(srcFile, tmpOut, effectiveAin)) {
                val kind = if (isX4ss) "X4SS save" else "save"
                throw java.io.IOException("Failed to convert $kind ${srcFile.name} to PC format")
            }
            if (!tmpOut.isFile || isX4ssSaveFile(tmpOut)) {
                throw java.io.IOException("Refused to export unconverted X4SS save ${srcFile.name}")
            }
            val converted = isX4ss || filesDiffer(srcFile, tmpOut)
            keep = true
            return tmpOut to converted
        } finally {
            if (!keep) tmpOut.delete()
        }
    }

    @Throws(java.io.IOException::class)
    fun stageSaveFileForPc(
        srcFile: File,
        scratchDir: File,
        ainPath: String? = null
    ): Pair<File, Boolean> {
        return stageSaveFileForPcInternal(
            srcFile = srcFile,
            scratchDir = scratchDir,
            ainPath = ainPath,
            exporter = { src, dst, ain ->
                if (!ensureLoaded()) {
                    throw java.io.IOException("Failed to load native library for PC save conversion")
                }
                nativeExportPcSaveFileWithAin(src.absolutePath, dst.absolutePath, ain)
            }
        )
    }

    @JvmStatic
    @JvmName("copySaveFileForPcWithExporter")
    @Throws(java.io.IOException::class)
    internal fun copySaveFileForPcInternal(
        srcFile: File,
        dstStream: java.io.OutputStream,
        scratchDir: File,
        ainPath: String? = null,
        exporter: (File, File, String?) -> Boolean
    ): Boolean {
        val (tmpOut, converted) = stageSaveFileForPcInternal(
            srcFile = srcFile,
            scratchDir = scratchDir,
            ainPath = ainPath,
            exporter = exporter
        )
        try {
            tmpOut.inputStream().buffered().use { input ->
                input.copyTo(dstStream)
            }
            return converted
        } finally {
            tmpOut.delete()
        }
    }

    /**
     * Streams [srcFile] to [dstStream], exporting in Windows PC-compatible format using
     * [ainPath] when available (converting X4SS StructSave files, repairing GD\x01\x01
     * schemas, folding `.comment` sidecars into gsave v8, and decrypting v6+ RSM files).
     * Returns true when the exported output was converted/modified relative to [srcFile].
     * Never silently copies an unconverted X4SS file on failure.
     */
    @JvmOverloads
    @Throws(java.io.IOException::class)
    fun copySaveFileForPc(
        srcFile: File,
        dstStream: java.io.OutputStream,
        scratchDir: File,
        ainPath: String? = null
    ): Boolean {
        return copySaveFileForPcInternal(
            srcFile = srcFile,
            dstStream = dstStream,
            scratchDir = scratchDir,
            ainPath = ainPath,
            exporter = { src, dst, ain ->
                if (!ensureLoaded()) {
                    throw java.io.IOException("Failed to load native library for PC save conversion")
                }
                nativeExportPcSaveFileWithAin(src.absolutePath, dst.absolutePath, ain)
            }
        )
    }
}
