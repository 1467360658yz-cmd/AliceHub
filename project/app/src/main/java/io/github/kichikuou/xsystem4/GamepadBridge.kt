package io.github.kichikuou.xsystem4

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.hardware.input.InputManager
import android.widget.Toast
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

enum class VirtualControlKind(val id: Int) {
    BUTTON(0),
    DPAD(1),
    STICK(2);

    companion object {
        fun fromId(id: Int): VirtualControlKind =
            values().firstOrNull { it.id == id } ?: BUTTON
    }
}

enum class VirtualButtonShape(val id: Int) {
    CIRCLE(0),
    PILL(1),
    SQUARE(2);

    companion object {
        fun fromId(id: Int): VirtualButtonShape =
            values().firstOrNull { it.id == id } ?: CIRCLE
    }
}

data class GamepadActionSpec(
    val type: Int = GamepadBridge.ACTION_NONE,
    val code: Int = 0,
    val code2: Int = 0,
    val toggleMode: Boolean = false
) {
    fun toJson(): JSONObject = JSONObject()
        .put("type", type)
        .put("code", code)
        .put("code2", code2)
        .put("toggle", toggleMode)

    companion object {
        fun fromJson(obj: JSONObject?): GamepadActionSpec {
            if (obj == null) return GamepadActionSpec()
            return GamepadActionSpec(
                type = obj.optInt("type", GamepadBridge.ACTION_NONE),
                code = obj.optInt("code", 0),
                code2 = obj.optInt("code2", 0),
                toggleMode = obj.optBoolean("toggle", false)
            )
        }
    }
}

data class VirtualControlSpec(
    val id: String,
    val slotId: Int,
    val kind: VirtualControlKind,
    val label: String,
    val xNorm: Float,
    val yNorm: Float,
    val scale: Float = 1.0f,
    val opacity: Float = 1.0f,
    val visible: Boolean = true,
    val shape: VirtualButtonShape = VirtualButtonShape.CIRCLE,
    val stickMode: Int = GamepadBridge.STICK_NONE,
    val action: GamepadActionSpec = GamepadActionSpec(),
    val isCustom: Boolean = false
) {
    fun toJson(): JSONObject = JSONObject()
        .put("id", id)
        .put("slotId", slotId)
        .put("kind", kind.id)
        .put("label", label)
        .put("xNorm", xNorm.toDouble())
        .put("yNorm", yNorm.toDouble())
        .put("scale", scale.toDouble())
        .put("opacity", opacity.toDouble())
        .put("visible", visible)
        .put("shape", shape.id)
        .put("stickMode", stickMode)
        .put("action", action.toJson())
        .put("isCustom", isCustom)

    companion object {
        fun fromJson(obj: JSONObject): VirtualControlSpec {
            return VirtualControlSpec(
                id = obj.optString("id", "btn"),
                slotId = obj.optInt("slotId", 0),
                kind = VirtualControlKind.fromId(obj.optInt("kind", 0)),
                label = obj.optString("label", ""),
                xNorm = obj.optDouble("xNorm", 0.5).toFloat().coerceIn(GamepadBridge.POS_X_MIN, GamepadBridge.POS_X_MAX),
                yNorm = obj.optDouble("yNorm", 0.5).toFloat().coerceIn(GamepadBridge.POS_Y_MIN, GamepadBridge.POS_Y_MAX),
                scale = obj.optDouble("scale", 1.0).toFloat().coerceIn(GamepadBridge.CONTROL_SCALE_MIN, GamepadBridge.CONTROL_SCALE_MAX),
                opacity = obj.optDouble("opacity", 1.0).toFloat().coerceIn(GamepadBridge.CONTROL_OPACITY_MIN, 1.0f),
                visible = obj.optBoolean("visible", true),
                shape = VirtualButtonShape.fromId(obj.optInt("shape", 0)),
                stickMode = obj.optInt("stickMode", GamepadBridge.STICK_NONE),
                action = GamepadActionSpec.fromJson(obj.optJSONObject("action")),
                isCustom = obj.optBoolean("isCustom", false)
            )
        }
    }
}

data class PhysicalPadConfig(
    val enabled: Boolean = false,
    val swapAbXy: Boolean = false,
    val leftStickMode: Int = GamepadBridge.STICK_MOUSE,
    val rightStickMode: Int = GamepadBridge.STICK_WHEEL,
    val dpadMode: Int = GamepadBridge.STICK_ARROWS,
    val deadzonePct: Int = 18,
    val cursorSpeedPct: Int = 100,
    // Persisted for compatibility; no rumble output is implemented yet, so the UI hides it.
    val rumbleEnabled: Boolean = false,
    val bindings: Map<Int, GamepadActionSpec> = GamepadBridge.defaultPhysicalBindings()
) {
    fun toJson(): JSONObject {
        val bindObj = JSONObject()
        for ((slot, spec) in bindings) {
            bindObj.put(slot.toString(), spec.toJson())
        }
        return JSONObject()
            .put("enabled", enabled)
            .put("swapAbXy", swapAbXy)
            .put("leftStickMode", leftStickMode)
            .put("rightStickMode", rightStickMode)
            .put("dpadMode", dpadMode)
            .put("deadzonePct", deadzonePct.coerceIn(GamepadBridge.DEADZONE_PCT_MIN, GamepadBridge.DEADZONE_PCT_MAX))
            .put("cursorSpeedPct", cursorSpeedPct.coerceIn(GamepadBridge.CURSOR_SPEED_PCT_MIN, GamepadBridge.CURSOR_SPEED_PCT_MAX))
            .put("rumbleEnabled", rumbleEnabled)
            .put("bindings", bindObj)
    }

    companion object {
        fun fromJson(obj: JSONObject?): PhysicalPadConfig {
            if (obj == null) return PhysicalPadConfig()
            val defaults = GamepadBridge.defaultPhysicalBindings().toMutableMap()
            val bindObj = obj.optJSONObject("bindings")
            if (bindObj != null) {
                for (slot in 0 until GamepadBridge.NR_PAD_SLOTS) {
                    val b = bindObj.optJSONObject(slot.toString())
                    if (b != null) {
                        defaults[slot] = GamepadActionSpec.fromJson(b)
                    }
                }
            }
            return PhysicalPadConfig(
                enabled = obj.optBoolean("enabled", false),
                swapAbXy = obj.optBoolean("swapAbXy", false),
                leftStickMode = obj.optInt("leftStickMode", GamepadBridge.STICK_MOUSE),
                rightStickMode = obj.optInt("rightStickMode", GamepadBridge.STICK_WHEEL),
                dpadMode = obj.optInt("dpadMode", GamepadBridge.STICK_ARROWS),
                deadzonePct = obj.optInt("deadzonePct", 18).coerceIn(GamepadBridge.DEADZONE_PCT_MIN, GamepadBridge.DEADZONE_PCT_MAX),
                cursorSpeedPct = obj.optInt("cursorSpeedPct", 100).coerceIn(GamepadBridge.CURSOR_SPEED_PCT_MIN, GamepadBridge.CURSOR_SPEED_PCT_MAX),
                rumbleEnabled = obj.optBoolean("rumbleEnabled", false),
                bindings = defaults
            )
        }
    }
}

data class VirtualPadConfig(
    val enabled: Boolean = false,
    val presetId: String = GamepadBridge.PRESET_VN_MOUSE,
    val globalScalePct: Int = 100,
    val globalOpacityPct: Int = 58,
    val hapticFeedback: Boolean = false,
    val gridSnap: Boolean = false,
    val controls: List<VirtualControlSpec> = GamepadBridge.buildPresetControls(GamepadBridge.PRESET_VN_MOUSE),
    val abxySwapMigrated: Boolean = true
) {
    val leftStickMode: Int
        get() = controls.firstOrNull { it.id == "stick_l" && it.visible }?.stickMode
            ?: GamepadBridge.STICK_MOUSE

    val rightStickMode: Int
        get() = controls.firstOrNull { it.id == "stick_r" && it.visible }?.stickMode
            ?: GamepadBridge.STICK_NONE

    fun toJson(): JSONObject {
        val arr = JSONArray()
        for (c in controls) {
            arr.put(c.toJson())
        }
        return JSONObject()
            .put("enabled", enabled)
            .put("presetId", presetId)
            .put("globalScalePct", globalScalePct.coerceIn(GamepadBridge.GLOBAL_SCALE_PCT_MIN, GamepadBridge.GLOBAL_SCALE_PCT_MAX))
            .put("globalOpacityPct", globalOpacityPct.coerceIn(GamepadBridge.GLOBAL_OPACITY_PCT_MIN, GamepadBridge.GLOBAL_OPACITY_PCT_MAX))
            .put("hapticFeedback", hapticFeedback)
            .put("gridSnap", gridSnap)
            .put("leftStickMode", leftStickMode)
            .put("rightStickMode", rightStickMode)
            .put("abxySwapMigrated", abxySwapMigrated)
            .put("controls", arr)
    }

    companion object {
        fun fromJson(obj: JSONObject?): VirtualPadConfig {
            if (obj == null) return VirtualPadConfig()
            val rawPreset = obj.optString("presetId", GamepadBridge.PRESET_VN_MOUSE)
            val preset = when (rawPreset) {
                GamepadBridge.PRESET_RPG_DUNGEON -> GamepadBridge.PRESET_RPG_DUNGEON
                GamepadBridge.PRESET_EMPTY -> GamepadBridge.PRESET_EMPTY
                else -> GamepadBridge.PRESET_VN_MOUSE
            }
            val arr = obj.optJSONArray("controls")
            // An explicitly saved (possibly empty) control list is kept as-is so that
            // deleted preset buttons and the empty layout are not re-populated on load.
            val parsedControls = if (arr != null) {
                val list = ArrayList<VirtualControlSpec>(arr.length())
                for (i in 0 until arr.length()) {
                    val item = arr.optJSONObject(i) ?: continue
                    list.add(VirtualControlSpec.fromJson(item))
                }
                list
            } else {
                GamepadBridge.buildPresetControls(preset)
            }
            val migrated = if (arr != null) obj.optBoolean("abxySwapMigrated", false) else true
            return VirtualPadConfig(
                enabled = obj.optBoolean("enabled", false),
                presetId = preset,
                globalScalePct = obj.optInt("globalScalePct", 100).coerceIn(GamepadBridge.GLOBAL_SCALE_PCT_MIN, GamepadBridge.GLOBAL_SCALE_PCT_MAX),
                globalOpacityPct = obj.optInt("globalOpacityPct", 58).coerceIn(GamepadBridge.GLOBAL_OPACITY_PCT_MIN, GamepadBridge.GLOBAL_OPACITY_PCT_MAX),
                hapticFeedback = obj.optBoolean("hapticFeedback", false),
                gridSnap = obj.optBoolean("gridSnap", false),
                controls = parsedControls,
                abxySwapMigrated = migrated
            )
        }
    }
}

data class GamepadProfile(
    val version: Int = 1,
    val seq: Long = 0L,
    val perGameOverride: Boolean = false,
    val virtual: VirtualPadConfig = VirtualPadConfig(),
    val physical: PhysicalPadConfig = PhysicalPadConfig()
) {
    fun toJson(): JSONObject = JSONObject()
        .put("version", version)
        .put("seq", seq)
        .put("perGameOverride", perGameOverride)
        .put("virtual", virtual.toJson())
        .put("physical", physical.toJson())

    companion object {
        fun fromJson(obj: JSONObject?): GamepadProfile {
            if (obj == null) return GamepadProfile()
            return GamepadProfile(
                version = obj.optInt("version", 1),
                seq = obj.optLong("seq", 0L),
                perGameOverride = obj.optBoolean("perGameOverride", false),
                virtual = VirtualPadConfig.fromJson(obj.optJSONObject("virtual")),
                physical = PhysicalPadConfig.fromJson(obj.optJSONObject("physical"))
            )
        }
    }
}

data class ConnectedControllerInfo(
    val deviceId: Int,
    val name: String,
    val vendorId: Int,
    val productId: Int,
    val descriptor: String
)

data class KeyActionEntry(
    val labelZh: String,
    val labelJa: String,
    val labelEn: String,
    val shortBadge: String,
    val action: GamepadActionSpec
)

object GamepadBridge {
    private const val PROFILE_DIR = "gamepad_profiles"
    private const val DEFAULT_PROFILE_FILE = "default.json"
    private const val VIRTUAL_ABXY_LAYOUT_FILE = "virtual_abxy_layout.txt"
    private const val VIRTUAL_SWAP_ABXY_DEFAULT_SLOT = 12

    // Action types (keep in sync with xsystem4/include/input.h)
    const val ACTION_NONE = 0
    const val ACTION_VK = 1
    const val ACTION_MOUSE_BTN = 2
    const val ACTION_MOUSE_WHEEL = 3
    const val ACTION_CTRL_TOGGLE = 4
    const val ACTION_JOYPAD_BTN = 5
    const val ACTION_COMBO = 6
    const val ACTION_EMU_CMD = 7

    // Stick / D-Pad modes (keep in sync with xsystem4/include/input.h)
    const val STICK_NONE = 0
    const val STICK_MOUSE = 1
    const val STICK_ARROWS = 2
    const val STICK_WASD = 3
    const val STICK_WHEEL = 4
    const val STICK_JOYPAD = 5

    // Emulator UI commands
    const val EMU_TOGGLE_VPAD = 1
    const val EMU_OPEN_MENU = 2
    const val EMU_TOGGLE_CURSOR = 3
    const val EMU_SCREENSHOT = 4
    const val EMU_OPEN_EDITOR = 5
    const val EMU_QUICKSAVE = 6
    const val EMU_QUICKLOAD = 7
    const val EMU_TOGGLE_ABXY_SWAP = 8

    // Physical controller slot indices (keep in sync with xsystem4/include/input.h)
    const val PAD_A = 0
    const val PAD_B = 1
    const val PAD_X = 2
    const val PAD_Y = 3
    const val PAD_BACK = 4
    const val PAD_GUIDE = 5
    const val PAD_START = 6
    const val PAD_L3 = 7
    const val PAD_R3 = 8
    const val PAD_LB = 9
    const val PAD_RB = 10
    const val PAD_DPAD_UP = 11
    const val PAD_DPAD_DOWN = 12
    const val PAD_DPAD_LEFT = 13
    const val PAD_DPAD_RIGHT = 14
    const val PAD_LT = 15
    const val PAD_RT = 16
    const val NR_PAD_SLOTS = 17

    // Windows VK_* virtual key codes (keep in sync with xsystem4/include/input.h)
    const val VK_LBUTTON = 0x01
    const val VK_RBUTTON = 0x02
    const val VK_MBUTTON = 0x04
    const val VK_BACK = 0x08
    const val VK_TAB = 0x09
    const val VK_RETURN = 0x0D
    const val VK_SHIFT = 0x10
    const val VK_CONTROL = 0x11
    const val VK_MENU = 0x12
    const val VK_ESCAPE = 0x1B
    const val VK_SPACE = 0x20
    const val VK_PRIOR = 0x21
    const val VK_NEXT = 0x22
    const val VK_END = 0x23
    const val VK_HOME = 0x24
    const val VK_LEFT = 0x25
    const val VK_UP = 0x26
    const val VK_RIGHT = 0x27
    const val VK_DOWN = 0x28
    const val VK_INSERT = 0x2D
    const val VK_DELETE = 0x2E

    const val VIRTUAL_SWAP_ABXY_ID = "btn_abxy_swap"

    const val PRESET_VN_MOUSE = "vn_mouse"
    const val PRESET_RPG_DUNGEON = "rpg_dungeon"
    const val PRESET_EMPTY = "empty"

    const val MAX_VPAD_SLOTS = 32

    // Shared value ranges for virtual controls. Loading, the editor and the quick dialog must
    // all use these so values never jump when a profile is re-opened.
    const val POS_X_MIN = 0.04f
    const val POS_X_MAX = 0.96f
    const val POS_Y_MIN = 0.06f
    const val POS_Y_MAX = 0.94f
    const val CONTROL_SCALE_MIN = 0.6f
    const val CONTROL_SCALE_MAX = 1.6f
    const val CONTROL_OPACITY_MIN = 0.3f
    const val GLOBAL_SCALE_PCT_MIN = 60
    const val GLOBAL_SCALE_PCT_MAX = 150
    const val GLOBAL_OPACITY_PCT_MIN = 20
    const val GLOBAL_OPACITY_PCT_MAX = 100
    const val DEADZONE_PCT_MIN = 5
    const val DEADZONE_PCT_MAX = 45
    const val CURSOR_SPEED_PCT_MIN = 20
    const val CURSOR_SPEED_PCT_MAX = 300
    /** Editor snap step (normalized); the editor grid is drawn on the same step. */
    const val GRID_STEP = 0.025f

    @JvmStatic
    external fun nativeSetGamepadConfigJson(json: String)

    @JvmStatic
    external fun nativeSetVirtualStick(stickId: Int, x: Float, y: Float)

    @JvmStatic
    external fun nativeSetVirtualDPad(
        stickMode: Int,
        left: Boolean,
        right: Boolean,
        up: Boolean,
        down: Boolean
    )

    @JvmStatic
    external fun nativeSetVirtualButton(
        slotId: Int,
        actionType: Int,
        code: Int,
        code2: Int,
        toggleMode: Boolean,
        pressed: Boolean
    )

    @JvmStatic
    external fun nativeClearVirtualInputs()

    @JvmStatic
    external fun nativeSetAndroidControllerKey(deviceId: Int, keycode: Int, pressed: Boolean)

    @JvmStatic
    external fun nativeSetAndroidControllerMotion(
        deviceId: Int,
        lx: Float,
        ly: Float,
        rx: Float,
        ry: Float,
        lt: Float,
        rt: Float,
        hatX: Float,
        hatY: Float
    )

    @JvmStatic
    external fun nativeGetControllerStatusJson(): String

    @JvmStatic
    external fun nativeResetGamepadCursor(visible: Boolean)

    fun tr(context: Context, zh: String, ja: String, en: String): String {
        val lang = AppSettings.resolveLocale(context).language
        return when {
            lang.startsWith("zh") -> zh
            lang.startsWith("ja") -> ja
            else -> en
        }
    }

    /**
     * Button/layout customization is only allowed outside a running game session
     * (launcher, settings, game hub, and the standalone gamepad editor).
     * Context wrappers around [XSystem4Activity] are treated as in-session.
     */
    fun resolveActivity(context: Context): Activity? {
        var ctx: Context? = context
        while (ctx is ContextWrapper) {
            if (ctx is Activity) return ctx
            ctx = ctx.baseContext
        }
        return null
    }

    fun canEditButtonsAndLayout(context: Context): Boolean =
        resolveActivity(context) !is XSystem4Activity

    fun notifyButtonsAndLayoutEditingBlocked(context: Context) {
        Toast.makeText(
            context,
            tr(
                context,
                "游戏进行中无法自定义按键与布局，请先退出游戏，在「设置 → 手柄设置」中修改。",
                "プレイ中はキー配置とレイアウトを編集できません。ゲームを終了し、「設定 → パッド設定」から変更してください。",
                "Buttons and layout can't be customized while a game is running. Exit the game and change them in Settings → Gamepad."
            ),
            Toast.LENGTH_LONG
        ).show()
    }

    private val legacySuffixRegex = Regex("^(.*)_u[0-9a-f]{8}$")

    fun normalizeGameProfileKey(gameRootOrId: String?): String? {
        if (gameRootOrId.isNullOrBlank()) return null
        val trimmed = gameRootOrId.trim().trimEnd('/')
        val base = File(trimmed).name.ifBlank { trimmed }
        val sanitized = base.replace(Regex("[^A-Za-z0-9._-]"), "_")
        if (sanitized.isBlank()) return null
        // Preserve ASCII keys verbatim (keeps idempotency & existing profiles intact);
        // append a deterministic UTF-8 CRC32 suffix when non-ASCII/special chars were collapsed
        // so localized directory names like "Rance10-原版" and "Rance10-日版" never collide.
        if (sanitized == base) {
            return sanitized
        }
        val crc = java.util.zip.CRC32()
        crc.update(base.toByteArray(Charsets.UTF_8))
        val suffix = String.format(java.util.Locale.ROOT, "%08x", crc.value)
        return "${sanitized}_u$suffix"
    }

    private fun legacyGameProfileKey(normalizedKey: String): String? {
        val m = legacySuffixRegex.matchEntire(normalizedKey) ?: return null
        val prefix = m.groupValues[1]
        return prefix.takeIf { it.isNotBlank() && it.contains('_') }
    }

    private fun profileDir(context: Context): File =
        File(context.filesDir, PROFILE_DIR).apply { mkdirs() }

    private fun defaultProfileFile(context: Context): File =
        File(profileDir(context), DEFAULT_PROFILE_FILE)

    private fun gameProfileFile(context: Context, profileKey: String): File =
        File(profileDir(context), "game_$profileKey.json")

    private val profileIoLock = Any()

    private fun readProfileFile(file: File): GamepadProfile? {
        synchronized(profileIoLock) {
            if (!file.isFile) return null
            return try {
                val raw = file.readText(Charsets.UTF_8)
                if (raw.isBlank()) null else GamepadProfile.fromJson(JSONObject(raw))
            } catch (_: Throwable) {
                null
            }
        }
    }

    private fun writeProfileFile(file: File, profile: GamepadProfile) {
        synchronized(profileIoLock) {
            file.parentFile?.mkdirs()
            val pid = android.os.Process.myPid()
            val tid = Thread.currentThread().id
            val nano = System.nanoTime()
            val tmp = File(file.parentFile, "${file.name}.$pid.$tid.$nano.tmp")
            val payload = profile.toJson().toString()
            try {
                tmp.writeText(payload, Charsets.UTF_8)
                if (!tmp.renameTo(file)) {
                    file.writeText(payload, Charsets.UTF_8)
                }
            } finally {
                if (tmp.exists()) {
                    tmp.delete()
                }
            }
        }
    }

    private fun readGameProfileWithLegacyFallback(context: Context, key: String): GamepadProfile? {
        val direct = readProfileFile(gameProfileFile(context, key))
        if (direct != null) return direct
        val legacy = legacyGameProfileKey(key) ?: return null
        return readProfileFile(gameProfileFile(context, legacy))
    }

    fun hasPerGameOverride(context: Context, profileKey: String?): Boolean {
        val key = normalizeGameProfileKey(profileKey) ?: return false
        val p = readGameProfileWithLegacyFallback(context, key)
        return p != null && p.perGameOverride
    }

    fun loadProfile(context: Context, profileKey: String? = null): GamepadProfile {
        val key = normalizeGameProfileKey(profileKey)
        if (key != null) {
            val gameProfile = readGameProfileWithLegacyFallback(context, key)
            if (gameProfile != null && gameProfile.perGameOverride) {
                return withVirtualAbxySwapButton(gameProfile)
            }
        }
        return withVirtualAbxySwapButton(readProfileFile(defaultProfileFile(context)) ?: GamepadProfile())
    }

    /** The global (non per-game) profile, ignoring any per-game override. */
    fun loadGlobalProfile(context: Context): GamepadProfile =
        withVirtualAbxySwapButton(readProfileFile(defaultProfileFile(context)) ?: GamepadProfile())

    private fun virtualAbxyLayoutFile(context: Context): File =
        File(context.filesDir, VIRTUAL_ABXY_LAYOUT_FILE)

    /**
     * Persisted in an atomic file in [Context.getFilesDir] instead of SharedPreferences because
     * XSystem4Activity runs in the `:game` process while GamepadEditorActivity runs in the main
     * process.
     */
    fun loadVirtualAbxyNintendoLayout(context: Context): Boolean {
        synchronized(profileIoLock) {
            val file = virtualAbxyLayoutFile(context)
            if (!file.isFile) return false
            return try {
                file.readText(Charsets.UTF_8).trim() == "1"
            } catch (_: Throwable) {
                false
            }
        }
    }

    fun saveVirtualAbxyNintendoLayout(context: Context, enabled: Boolean) {
        synchronized(profileIoLock) {
            val file = virtualAbxyLayoutFile(context)
            file.parentFile?.mkdirs()
            val pid = android.os.Process.myPid()
            val tid = Thread.currentThread().id
            val nano = System.nanoTime()
            val tmp = File(file.parentFile, "${file.name}.$pid.$tid.$nano.tmp")
            val payload = if (enabled) "1\n" else "0\n"
            try {
                tmp.writeText(payload, Charsets.UTF_8)
                if (!tmp.renameTo(file)) {
                    file.writeText(payload, Charsets.UTF_8)
                }
            } catch (_: Throwable) {
            } finally {
                if (tmp.exists()) {
                    tmp.delete()
                }
            }
        }
    }

    /**
     * Profiles saved before the ABXY layout toggle existed do not contain its button.
     * Migrate once (gated by [VirtualPadConfig.abxySwapMigrated]) so deliberately deleting
     * `btn_abxy_swap` in the editor is respected on subsequent loads.
     */
    fun withVirtualAbxySwapButton(profile: GamepadProfile): GamepadProfile {
        val virtual = profile.virtual
        if (virtual.abxySwapMigrated) return profile
        if (virtual.controls.isEmpty() || virtual.controls.any { it.id == VIRTUAL_SWAP_ABXY_ID }) {
            return profile.copy(virtual = virtual.copy(abxySwapMigrated = true))
        }
        val ctrlIndex = virtual.controls.indexOfFirst {
            it.kind == VirtualControlKind.BUTTON && it.action.type == ACTION_CTRL_TOGGLE
        }
        if (ctrlIndex < 0) {
            return profile.copy(virtual = virtual.copy(abxySwapMigrated = true))
        }
        val ctrl = virtual.controls[ctrlIndex]
        val usedButtonSlots = virtual.controls
            .filter { it.kind == VirtualControlKind.BUTTON }
            .map { it.slotId }
            .toSet()
        val slot = if (!usedButtonSlots.contains(VIRTUAL_SWAP_ABXY_DEFAULT_SLOT)) {
            VIRTUAL_SWAP_ABXY_DEFAULT_SLOT
        } else {
            nextFreeCustomSlotId(virtual.controls)
        }
        if (slot < 0) {
            return profile.copy(virtual = virtual.copy(abxySwapMigrated = true))
        }
        val yNorm = if (ctrl.yNorm + 0.12f > POS_Y_MAX - 0.03f) {
            (ctrl.yNorm - 0.12f).coerceAtLeast(POS_Y_MIN)
        } else {
            (ctrl.yNorm + 0.12f).coerceAtMost(POS_Y_MAX)
        }
        val button = VirtualControlSpec(
            id = VIRTUAL_SWAP_ABXY_ID,
            slotId = slot,
            kind = VirtualControlKind.BUTTON,
            label = "ABXY",
            xNorm = ctrl.xNorm,
            yNorm = yNorm,
            scale = ctrl.scale,
            opacity = ctrl.opacity,
            visible = ctrl.visible,
            shape = ctrl.shape,
            action = GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_ABXY_SWAP)
        )
        val nextControls = ArrayList<VirtualControlSpec>(virtual.controls.size + 1)
        nextControls.addAll(virtual.controls.subList(0, ctrlIndex + 1))
        nextControls.add(button)
        nextControls.addAll(virtual.controls.subList(ctrlIndex + 1, virtual.controls.size))
        return profile.copy(
            virtual = virtual.copy(
                controls = nextControls,
                abxySwapMigrated = true
            )
        )
    }

    private fun disablePerGameOverrideFile(context: Context, key: String) {
        val legacy = legacyGameProfileKey(key)
        val hasLegacyFile = legacy != null && synchronized(profileIoLock) {
            gameProfileFile(context, legacy).isFile
        }
        if (hasLegacyFile) {
            // Preserve the shared legacy file for any other localized directory while writing
            // an explicit no-override record at this key so readGameProfileWithLegacyFallback
            // stops falling back and loadProfile uses the global profile.
            writeProfileFile(
                gameProfileFile(context, key),
                GamepadProfile(seq = System.currentTimeMillis(), perGameOverride = false)
            )
        } else {
            synchronized(profileIoLock) {
                gameProfileFile(context, key).delete()
            }
        }
    }

    fun saveProfile(
        context: Context,
        profile: GamepadProfile,
        profileKey: String? = null,
        saveAsPerGame: Boolean = false
    ): GamepadProfile {
        val nextSeq = maxOf(System.currentTimeMillis(), profile.seq + 1L)
        val stamped = profile.copy(
            seq = nextSeq,
            perGameOverride = saveAsPerGame && normalizeGameProfileKey(profileKey) != null,
            virtual = profile.virtual.copy(abxySwapMigrated = true)
        )
        val key = normalizeGameProfileKey(profileKey)
        if (saveAsPerGame && key != null) {
            writeProfileFile(gameProfileFile(context, key), stamped)
        } else {
            if (key != null) {
                disablePerGameOverrideFile(context, key)
            }
            writeProfileFile(defaultProfileFile(context), stamped.copy(perGameOverride = false))
        }
        return stamped
    }

    fun clearPerGameOverride(context: Context, profileKey: String?) {
        val key = normalizeGameProfileKey(profileKey) ?: return
        disablePerGameOverrideFile(context, key)
    }

    fun syncProfileToNative(profile: GamepadProfile) {
        if (!GameModifierBridge.ensureLoaded()) return
        try {
            nativeSetGamepadConfigJson(profile.toJson().toString())
        } catch (_: Throwable) {
        }
    }

    fun loadAndSyncToNative(context: Context, profileKey: String? = null): GamepadProfile {
        val p = loadProfile(context, profileKey)
        syncProfileToNative(p)
        return p
    }

    fun defaultPhysicalBindings(): Map<Int, GamepadActionSpec> = linkedMapOf(
        PAD_A to GamepadActionSpec(ACTION_MOUSE_BTN, VK_LBUTTON),
        PAD_B to GamepadActionSpec(ACTION_MOUSE_BTN, VK_RBUTTON),
        PAD_X to GamepadActionSpec(ACTION_VK, VK_SPACE),
        PAD_Y to GamepadActionSpec(ACTION_VK, VK_RETURN),
        PAD_LB to GamepadActionSpec(ACTION_MOUSE_WHEEL, 1),
        PAD_RB to GamepadActionSpec(ACTION_MOUSE_WHEEL, -1),
        PAD_LT to GamepadActionSpec(ACTION_VK, VK_ESCAPE),
        PAD_RT to GamepadActionSpec(ACTION_CTRL_TOGGLE, 0),
        PAD_BACK to GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_CURSOR),
        PAD_START to GamepadActionSpec(ACTION_EMU_CMD, EMU_OPEN_MENU),
        PAD_GUIDE to GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_VPAD),
        PAD_L3 to GamepadActionSpec(ACTION_VK, VK_SHIFT),
        PAD_R3 to GamepadActionSpec(ACTION_MOUSE_BTN, VK_MBUTTON),
        PAD_DPAD_UP to GamepadActionSpec(ACTION_NONE, 0),
        PAD_DPAD_DOWN to GamepadActionSpec(ACTION_NONE, 0),
        PAD_DPAD_LEFT to GamepadActionSpec(ACTION_NONE, 0),
        PAD_DPAD_RIGHT to GamepadActionSpec(ACTION_NONE, 0)
    )

    fun rpgPhysicalBindings(): Map<Int, GamepadActionSpec> = linkedMapOf(
        PAD_A to GamepadActionSpec(ACTION_VK, VK_RETURN),
        PAD_B to GamepadActionSpec(ACTION_VK, VK_ESCAPE),
        PAD_X to GamepadActionSpec(ACTION_VK, VK_SPACE),
        PAD_Y to GamepadActionSpec(ACTION_VK, VK_TAB),
        PAD_LB to GamepadActionSpec(ACTION_VK, VK_PRIOR),
        PAD_RB to GamepadActionSpec(ACTION_VK, VK_NEXT),
        PAD_LT to GamepadActionSpec(ACTION_MOUSE_BTN, VK_RBUTTON),
        PAD_RT to GamepadActionSpec(ACTION_CTRL_TOGGLE, 0),
        PAD_BACK to GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_CURSOR),
        PAD_START to GamepadActionSpec(ACTION_EMU_CMD, EMU_OPEN_MENU),
        PAD_GUIDE to GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_VPAD),
        PAD_L3 to GamepadActionSpec(ACTION_VK, VK_SHIFT),
        PAD_R3 to GamepadActionSpec(ACTION_MOUSE_BTN, VK_LBUTTON),
        PAD_DPAD_UP to GamepadActionSpec(ACTION_NONE, 0),
        PAD_DPAD_DOWN to GamepadActionSpec(ACTION_NONE, 0),
        PAD_DPAD_LEFT to GamepadActionSpec(ACTION_NONE, 0),
        PAD_DPAD_RIGHT to GamepadActionSpec(ACTION_NONE, 0)
    )

    fun presetShortName(context: Context, presetId: String): String = when (presetId) {
        PRESET_RPG_DUNGEON -> "RPG"
        PRESET_EMPTY -> emptyPresetName(context)
        else -> "ADV"
    }

    fun emptyPresetName(context: Context): String = tr(context, "空布局", "空レイアウト", "Empty")

    /**
     * Built-in ADV preset labels are stored in Chinese (and existing profiles already contain
     * them). Show them localized as long as the user has not renamed the control.
     */
    fun displayLabel(context: Context, spec: VirtualControlSpec): String = when {
        spec.id == "stick_l" && spec.label == "鼠标" -> tr(context, "鼠标", "マウス", "Mouse")
        spec.id == "btn_l1" && spec.label == "回看↑" -> tr(context, "回看↑", "履歴↑", "Back↑")
        spec.id == "btn_r1" && spec.label == "滚轮↓" -> tr(context, "滚轮↓", "ホイール↓", "Wheel↓")
        spec.id == "btn_select" && spec.label == "光标" -> tr(context, "光标", "カーソル", "Cursor")
        spec.id == "btn_start" && spec.label == "菜单" -> tr(context, "菜单", "メニュー", "Menu")
        else -> spec.label
    }

    /**
     * Whether replacing [current] with [targetPresetId] would throw away something the user
     * cannot get back by re-picking a preset: a customised layout, or (for the empty preset)
     * any controls at all.
     */
    fun presetSwitchLosesLayout(current: VirtualPadConfig, targetPresetId: String): Boolean {
        if (current.controls.isEmpty()) return false
        val target = buildPresetControls(targetPresetId)
        if (current.controls == target) return false
        if (targetPresetId == PRESET_EMPTY) return true
        return current.controls != buildPresetControls(current.presetId)
    }

    fun buildPresetControls(presetId: String): List<VirtualControlSpec> {
        return when (presetId) {
            PRESET_EMPTY -> emptyList()
            PRESET_RPG_DUNGEON -> listOf(
                VirtualControlSpec("dpad", 0, VirtualControlKind.DPAD, "D-PAD", 0.12f, 0.68f, 1.05f, 1.0f, true, VirtualButtonShape.SQUARE, STICK_ARROWS),
                VirtualControlSpec("stick_l", 1, VirtualControlKind.STICK, "L", 0.23f, 0.44f, 0.85f, 0.85f, false, VirtualButtonShape.CIRCLE, STICK_MOUSE),
                VirtualControlSpec("btn_l2", 2, VirtualControlKind.BUTTON, "L2", 0.07f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_MOUSE_BTN, VK_RBUTTON)),
                VirtualControlSpec("btn_l1", 3, VirtualControlKind.BUTTON, "L1", 0.16f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_MOUSE_WHEEL, 1)),
                VirtualControlSpec("btn_r1", 4, VirtualControlKind.BUTTON, "R1", 0.84f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_MOUSE_WHEEL, -1)),
                VirtualControlSpec("btn_r2", 5, VirtualControlKind.BUTTON, "Ctrl", 0.93f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_CTRL_TOGGLE, 0)),
                VirtualControlSpec(VIRTUAL_SWAP_ABXY_ID, 12, VirtualControlKind.BUTTON, "ABXY", 0.93f, 0.34f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_ABXY_SWAP)),
                VirtualControlSpec("btn_y", 6, VirtualControlKind.BUTTON, "Y", 0.87f, 0.48f, 0.96f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_VK, VK_TAB)),
                VirtualControlSpec("btn_x", 7, VirtualControlKind.BUTTON, "X", 0.80f, 0.64f, 0.96f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_VK, VK_SPACE)),
                VirtualControlSpec("btn_b", 8, VirtualControlKind.BUTTON, "B", 0.94f, 0.64f, 0.96f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_VK, VK_ESCAPE)),
                VirtualControlSpec("btn_a", 9, VirtualControlKind.BUTTON, "A", 0.87f, 0.80f, 1.02f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_VK, VK_RETURN)),
                VirtualControlSpec("btn_select", 10, VirtualControlKind.BUTTON, "SEL", 0.34f, 0.92f, 0.85f, 0.9f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_VK, VK_SHIFT, toggleMode = true)),
                VirtualControlSpec("btn_start", 11, VirtualControlKind.BUTTON, "MENU", 0.66f, 0.92f, 0.85f, 0.9f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_EMU_CMD, EMU_OPEN_MENU))
            )
            else -> listOf( // PRESET_VN_MOUSE
                VirtualControlSpec("dpad", 0, VirtualControlKind.DPAD, "D-PAD", 0.11f, 0.45f, 0.90f, 1.0f, true, VirtualButtonShape.SQUARE, STICK_ARROWS),
                VirtualControlSpec("stick_l", 1, VirtualControlKind.STICK, "鼠标", 0.13f, 0.77f, 0.96f, 1.0f, true, VirtualButtonShape.CIRCLE, STICK_MOUSE),
                VirtualControlSpec("btn_l2", 2, VirtualControlKind.BUTTON, "Esc", 0.06f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_VK, VK_ESCAPE)),
                VirtualControlSpec("btn_l1", 3, VirtualControlKind.BUTTON, "回看↑", 0.15f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_MOUSE_WHEEL, 1)),
                VirtualControlSpec("btn_r1", 4, VirtualControlKind.BUTTON, "滚轮↓", 0.85f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_MOUSE_WHEEL, -1)),
                VirtualControlSpec("btn_r2", 5, VirtualControlKind.BUTTON, "Ctrl", 0.94f, 0.22f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_CTRL_TOGGLE, 0)),
                VirtualControlSpec(VIRTUAL_SWAP_ABXY_ID, 12, VirtualControlKind.BUTTON, "ABXY", 0.94f, 0.34f, 0.90f, 1.0f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_ABXY_SWAP)),
                VirtualControlSpec("btn_y", 6, VirtualControlKind.BUTTON, "Y", 0.87f, 0.49f, 0.96f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_VK, VK_RETURN)),
                VirtualControlSpec("btn_x", 7, VirtualControlKind.BUTTON, "X", 0.80f, 0.65f, 0.96f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_VK, VK_SPACE)),
                VirtualControlSpec("btn_b", 8, VirtualControlKind.BUTTON, "B", 0.94f, 0.65f, 0.96f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_MOUSE_BTN, VK_RBUTTON)),
                VirtualControlSpec("btn_a", 9, VirtualControlKind.BUTTON, "A", 0.87f, 0.81f, 1.02f, 1.0f, true, VirtualButtonShape.CIRCLE, action = GamepadActionSpec(ACTION_MOUSE_BTN, VK_LBUTTON)),
                VirtualControlSpec("btn_select", 10, VirtualControlKind.BUTTON, "光标", 0.31f, 0.92f, 0.85f, 0.9f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_CURSOR)),
                VirtualControlSpec("btn_start", 11, VirtualControlKind.BUTTON, "菜单", 0.69f, 0.92f, 0.85f, 0.9f, true, VirtualButtonShape.PILL, action = GamepadActionSpec(ACTION_EMU_CMD, EMU_OPEN_MENU))
            )
        }
    }

    /** slotId for controls that never send button events (D-Pad / sticks). */
    const val NO_SLOT = -1

    /**
     * First native button slot not used by another button. Only buttons occupy slots, so slots
     * freed by deleted preset buttons (0-11) are reused and D-Pad / sticks never consume one.
     */
    fun nextFreeCustomSlotId(controls: List<VirtualControlSpec>): Int {
        val used = controls.filter { it.kind == VirtualControlKind.BUTTON }.map { it.slotId }.toSet()
        for (id in 0 until MAX_VPAD_SLOTS) {
            if (!used.contains(id)) return id
        }
        return -1
    }

    /** Smallest "K<n>" label not already used by a control. */
    fun nextCustomButtonLabel(controls: List<VirtualControlSpec>): String {
        val used = controls.map { it.label }.toSet()
        var n = 1
        while (used.contains("K$n")) n++
        return "K$n"
    }

    /**
     * Spawn position for a new control: the screen centre, or the nearest point on a small
     * grid around it that is not already occupied, so repeated adds don't stack.
     */
    fun nextSpawnPosition(controls: List<VirtualControlSpec>): Pair<Float, Float> {
        val minDist = 0.06f
        val step = 0.08f
        for (ring in 0..4) {
            for (dy in -ring..ring) {
                for (dx in -ring..ring) {
                    if (maxOf(kotlin.math.abs(dx), kotlin.math.abs(dy)) != ring) continue
                    val x = (0.5f + dx * step).coerceIn(POS_X_MIN, POS_X_MAX)
                    val y = (0.5f + dy * step).coerceIn(POS_Y_MIN, POS_Y_MAX)
                    val free = controls.none {
                        kotlin.math.abs(it.xNorm - x) < minDist && kotlin.math.abs(it.yNorm - y) < minDist
                    }
                    if (free) return x to y
                }
            }
        }
        return 0.5f to 0.5f
    }

    fun buildKeyActionCatalog(): List<Pair<String, List<KeyActionEntry>>> {
        val common = listOf(
            KeyActionEntry("鼠标左键", "左クリック", "Left Click", "左键", GamepadActionSpec(ACTION_MOUSE_BTN, VK_LBUTTON)),
            KeyActionEntry("鼠标右键", "右クリック", "Right Click", "右键", GamepadActionSpec(ACTION_MOUSE_BTN, VK_RBUTTON)),
            KeyActionEntry("鼠标中键", "中クリック", "Middle Click", "中键", GamepadActionSpec(ACTION_MOUSE_BTN, VK_MBUTTON)),
            KeyActionEntry("滚轮向上", "ホイール上", "Wheel Up", "滚轮↑", GamepadActionSpec(ACTION_MOUSE_WHEEL, 1)),
            KeyActionEntry("滚轮向下", "ホイール下", "Wheel Down", "滚轮↓", GamepadActionSpec(ACTION_MOUSE_WHEEL, -1)),
            KeyActionEntry("Ctrl 快进", "Ctrl 早送り", "Ctrl Skip", "Ctrl", GamepadActionSpec(ACTION_CTRL_TOGGLE, 0)),
            KeyActionEntry("按住 Ctrl", "Ctrl ホールド", "Hold Ctrl", "Ctrl", GamepadActionSpec(ACTION_VK, VK_CONTROL)),
            KeyActionEntry("Enter", "Enter", "Enter", "Enter", GamepadActionSpec(ACTION_VK, VK_RETURN)),
            KeyActionEntry("Esc", "Esc", "Esc", "Esc", GamepadActionSpec(ACTION_VK, VK_ESCAPE)),
            KeyActionEntry("Space", "Space", "Space", "Space", GamepadActionSpec(ACTION_VK, VK_SPACE)),
            KeyActionEntry("Shift", "Shift", "Shift", "Shift", GamepadActionSpec(ACTION_VK, VK_SHIFT)),
            KeyActionEntry("Tab", "Tab", "Tab", "Tab", GamepadActionSpec(ACTION_VK, VK_TAB)),
            KeyActionEntry("Alt", "Alt", "Alt", "Alt", GamepadActionSpec(ACTION_VK, VK_MENU)),
            KeyActionEntry("Backspace", "Backspace", "Backspace", "Bksp", GamepadActionSpec(ACTION_VK, VK_BACK))
        )

        val nav = listOf(
            KeyActionEntry("方向 ↑", "上 ↑", "Up ↑", "↑", GamepadActionSpec(ACTION_VK, VK_UP)),
            KeyActionEntry("方向 ↓", "下 ↓", "Down ↓", "↓", GamepadActionSpec(ACTION_VK, VK_DOWN)),
            KeyActionEntry("方向 ←", "左 ←", "Left ←", "←", GamepadActionSpec(ACTION_VK, VK_LEFT)),
            KeyActionEntry("方向 →", "右 →", "Right →", "→", GamepadActionSpec(ACTION_VK, VK_RIGHT)),
            KeyActionEntry("PgUp", "PgUp", "PgUp", "PgUp", GamepadActionSpec(ACTION_VK, VK_PRIOR)),
            KeyActionEntry("PgDn", "PgDn", "PgDn", "PgDn", GamepadActionSpec(ACTION_VK, VK_NEXT)),
            KeyActionEntry("Home", "Home", "Home", "Home", GamepadActionSpec(ACTION_VK, VK_HOME)),
            KeyActionEntry("End", "End", "End", "End", GamepadActionSpec(ACTION_VK, VK_END)),
            KeyActionEntry("Insert", "Insert", "Insert", "Ins", GamepadActionSpec(ACTION_VK, VK_INSERT)),
            KeyActionEntry("Delete", "Delete", "Delete", "Del", GamepadActionSpec(ACTION_VK, VK_DELETE))
        )

        val fkeys = (1..12).map { n ->
            KeyActionEntry("F$n", "F$n", "F$n", "F$n", GamepadActionSpec(ACTION_VK, 0x6F + n))
        }

        val lettersAndNums = ArrayList<KeyActionEntry>().apply {
            for (c in 'A'..'Z') {
                add(KeyActionEntry(c.toString(), c.toString(), c.toString(), c.toString(), GamepadActionSpec(ACTION_VK, c.code)))
            }
            for (d in '0'..'9') {
                add(KeyActionEntry(d.toString(), d.toString(), d.toString(), d.toString(), GamepadActionSpec(ACTION_VK, d.code)))
            }
        }

        val emuAndCombos = listOf(
            KeyActionEntry("显隐虚拟键", "仮想パッド切替", "Toggle Pad", "手柄", GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_VPAD)),
            KeyActionEntry("打开菜单", "メニュー", "Menu", "菜单", GamepadActionSpec(ACTION_EMU_CMD, EMU_OPEN_MENU)),
            KeyActionEntry("布局编辑", "レイアウト編集", "Editor", "编辑", GamepadActionSpec(ACTION_EMU_CMD, EMU_OPEN_EDITOR)),
            KeyActionEntry("切换光标", "カーソル切替", "Cursor", "光标", GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_CURSOR)),
            KeyActionEntry("截图", "スクショ", "Shot", "截图", GamepadActionSpec(ACTION_EMU_CMD, EMU_SCREENSHOT)),
            KeyActionEntry("即时存档", "クイックセーブ", "Quick Save", "快存", GamepadActionSpec(ACTION_EMU_CMD, EMU_QUICKSAVE)),
            KeyActionEntry("即时读档", "クイックロード", "Quick Load", "快读", GamepadActionSpec(ACTION_EMU_CMD, EMU_QUICKLOAD)),
            KeyActionEntry("切换 ABXY", "ABXY 切替", "ABXY Swap", "ABXY", GamepadActionSpec(ACTION_EMU_CMD, EMU_TOGGLE_ABXY_SWAP)),
            KeyActionEntry("Ctrl+S", "Ctrl+S", "Ctrl+S", "C+S", GamepadActionSpec(ACTION_COMBO, 'S'.code, VK_CONTROL)),
            KeyActionEntry("Ctrl+L", "Ctrl+L", "Ctrl+L", "C+L", GamepadActionSpec(ACTION_COMBO, 'L'.code, VK_CONTROL)),
            KeyActionEntry("Shift+Ent", "Shift+Ent", "Shift+Ent", "S+Ent", GamepadActionSpec(ACTION_COMBO, VK_RETURN, VK_SHIFT)),
            KeyActionEntry("手柄 A", "Joy A", "Joy A", "JA", GamepadActionSpec(ACTION_JOYPAD_BTN, PAD_A)),
            KeyActionEntry("手柄 B", "Joy B", "Joy B", "JB", GamepadActionSpec(ACTION_JOYPAD_BTN, PAD_B)),
            KeyActionEntry("无", "なし", "None", "无", GamepadActionSpec(ACTION_NONE, 0))
        )

        return listOf(
            "常用" to common,
            "方向" to nav,
            "F1-F12" to fkeys,
            "字母数字" to lettersAndNums,
            "高级" to emuAndCombos
        )
    }

    fun formatActionLabel(context: Context, spec: GamepadActionSpec): String {
        val base = when (spec.type) {
            ACTION_NONE -> tr(context, "未设", "なし", "None")
            ACTION_MOUSE_BTN -> when (spec.code) {
                VK_RBUTTON -> tr(context, "右键", "右クリック", "RClick")
                VK_MBUTTON -> tr(context, "中键", "中クリック", "MClick")
                else -> tr(context, "左键", "左クリック", "LClick")
            }
            ACTION_MOUSE_WHEEL -> if (spec.code >= 0) {
                tr(context, "滚轮↑", "ホイール上", "Wheel↑")
            } else {
                tr(context, "滚轮↓", "ホイール下", "Wheel↓")
            }
            ACTION_CTRL_TOGGLE -> tr(context, "Ctrl快进", "Ctrl早送り", "CtrlSkip")
            ACTION_JOYPAD_BTN -> "Joy#${spec.code}"
            ACTION_COMBO -> "${vkName(spec.code2)}+${vkName(spec.code)}"
            ACTION_EMU_CMD -> when (spec.code) {
                EMU_TOGGLE_VPAD -> tr(context, "显隐手柄", "パッド切替", "TogglePad")
                EMU_OPEN_MENU -> tr(context, "菜单", "メニュー", "Menu")
                EMU_TOGGLE_CURSOR -> tr(context, "光标", "カーソル", "Cursor")
                EMU_SCREENSHOT -> tr(context, "截图", "スクショ", "Shot")
                EMU_OPEN_EDITOR -> tr(context, "编辑", "編集", "Editor")
                EMU_QUICKSAVE -> tr(context, "即时存档", "クイックセーブ", "Quick Save")
                EMU_QUICKLOAD -> tr(context, "即时读档", "クイックロード", "Quick Load")
                EMU_TOGGLE_ABXY_SWAP -> tr(context, "切换 ABXY", "ABXY 切替", "ABXY Swap")
                else -> "Emu#${spec.code}"
            }
            ACTION_VK -> vkName(spec.code)
            else -> "?"
        }
        return if (spec.toggleMode && spec.type in listOf(ACTION_VK, ACTION_MOUSE_BTN, ACTION_COMBO)) {
            "$base·${tr(context, "锁", "固定", "Lock")}"
        } else {
            base
        }
    }

    fun vkName(vk: Int): String = when (vk) {
        VK_LBUTTON -> "LClick"
        VK_RBUTTON -> "RClick"
        VK_MBUTTON -> "MClick"
        VK_BACK -> "Bksp"
        VK_TAB -> "Tab"
        VK_RETURN -> "Enter"
        VK_SHIFT -> "Shift"
        VK_CONTROL -> "Ctrl"
        VK_MENU -> "Alt"
        VK_ESCAPE -> "Esc"
        VK_SPACE -> "Space"
        VK_PRIOR -> "PgUp"
        VK_NEXT -> "PgDn"
        VK_END -> "End"
        VK_HOME -> "Home"
        VK_LEFT -> "←"
        VK_UP -> "↑"
        VK_RIGHT -> "→"
        VK_DOWN -> "↓"
        VK_INSERT -> "Ins"
        VK_DELETE -> "Del"
        in '0'.code..'9'.code -> vk.toChar().toString()
        in 'A'.code..'Z'.code -> vk.toChar().toString()
        in 0x70..0x7B -> "F${vk - 0x6F}"
        else -> String.format(Locale.US, "0x%02X", vk)
    }

    fun stickModeLabel(context: Context, mode: Int): String = when (mode) {
        STICK_MOUSE -> tr(context, "鼠标", "マウス", "Mouse")
        STICK_ARROWS -> tr(context, "方向键", "方向キー", "Arrows")
        STICK_WASD -> "WASD"
        STICK_WHEEL -> tr(context, "滚轮", "ホイール", "Wheel")
        STICK_JOYPAD -> tr(context, "摇杆", "スティック", "Joypad")
        else -> tr(context, "关闭", "OFF", "OFF")
    }

    fun nextStickMode(current: Int, allowWheel: Boolean = true): Int {
        val order = if (allowWheel) {
            intArrayOf(STICK_MOUSE, STICK_ARROWS, STICK_WASD, STICK_WHEEL, STICK_JOYPAD, STICK_NONE)
        } else {
            intArrayOf(STICK_MOUSE, STICK_ARROWS, STICK_WASD, STICK_JOYPAD, STICK_NONE)
        }
        val idx = order.indexOf(current)
        return order[(idx + 1) % order.size]
    }

    fun nextButtonShape(current: VirtualButtonShape): VirtualButtonShape = when (current) {
        VirtualButtonShape.CIRCLE -> VirtualButtonShape.PILL
        VirtualButtonShape.PILL -> VirtualButtonShape.SQUARE
        VirtualButtonShape.SQUARE -> VirtualButtonShape.CIRCLE
    }

    fun shapeLabel(context: Context, shape: VirtualButtonShape): String = when (shape) {
        VirtualButtonShape.CIRCLE -> tr(context, "圆", "丸", "Circle")
        VirtualButtonShape.PILL -> tr(context, "条", "ピル", "Pill")
        VirtualButtonShape.SQUARE -> tr(context, "方", "四角", "Square")
    }

    @Suppress("UNUSED_PARAMETER")
    fun physicalSlotName(context: Context, slot: Int): String = when (slot) {
        PAD_A -> "A"
        PAD_B -> "B"
        PAD_X -> "X"
        PAD_Y -> "Y"
        PAD_LB -> "LB / L1"
        PAD_RB -> "RB / R1"
        PAD_LT -> "LT / L2"
        PAD_RT -> "RT / R2"
        PAD_BACK -> "Select"
        PAD_START -> "Start"
        PAD_GUIDE -> "Home"
        PAD_L3 -> "L3"
        PAD_R3 -> "R3"
        PAD_DPAD_UP -> "↑"
        PAD_DPAD_DOWN -> "↓"
        PAD_DPAD_LEFT -> "←"
        PAD_DPAD_RIGHT -> "→"
        else -> "#$slot"
    }

    private data class DeviceAxisCaps(
        val isPhysicalGamepad: Boolean,
        val useZForRx: Boolean,
        val useRzForRy: Boolean
    )

    private val deviceAxisCapsCache = ConcurrentHashMap<Int, DeviceAxisCaps>()

    @JvmStatic
    @JvmOverloads
    fun invalidateDeviceCache(deviceId: Int = -1) {
        if (deviceId < 0) {
            deviceAxisCapsCache.clear()
        } else {
            deviceAxisCapsCache.remove(deviceId)
        }
    }

    private fun isPhysicalGamepadDeviceFromDevice(dev: InputDevice): Boolean {
        if (dev.isVirtual) return false
        val src = dev.sources
        val isGamepad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
        val isJoystick = (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        // SOURCE_DPAD alone is not enough: many keyboards and TV remotes report it, and treating
        // them as controllers swallowed their arrow / Enter keys.
        if (!isGamepad && !isJoystick) return false
        val name = dev.name.orEmpty().lowercase(Locale.ROOT)
        if (name.contains("accelerometer") || name.contains("sensor") || name.contains("fingerprint") || name.contains("gpio")) {
            return false
        }
        return true
    }

    private fun resolveDeviceAxisCaps(deviceId: Int, eventDevice: InputDevice?): DeviceAxisCaps {
        if (deviceId < 0) return DeviceAxisCaps(isPhysicalGamepad = false, useZForRx = true, useRzForRy = true)
        deviceAxisCapsCache[deviceId]?.let { return it }
        val dev = eventDevice ?: InputDevice.getDevice(deviceId)
            ?: return DeviceAxisCaps(isPhysicalGamepad = false, useZForRx = true, useRzForRy = true)
        val isPhysical = isPhysicalGamepadDeviceFromDevice(dev)
        val caps = if (isPhysical) {
            val hasZ = dev.getMotionRange(MotionEvent.AXIS_Z, InputDevice.SOURCE_JOYSTICK) != null
            val hasRx = dev.getMotionRange(MotionEvent.AXIS_RX, InputDevice.SOURCE_JOYSTICK) != null
            val hasRz = dev.getMotionRange(MotionEvent.AXIS_RZ, InputDevice.SOURCE_JOYSTICK) != null
            val hasRy = dev.getMotionRange(MotionEvent.AXIS_RY, InputDevice.SOURCE_JOYSTICK) != null
            DeviceAxisCaps(
                isPhysicalGamepad = true,
                useZForRx = hasZ || !hasRx,
                useRzForRy = hasRz || !hasRy
            )
        } else {
            DeviceAxisCaps(isPhysicalGamepad = false, useZForRx = true, useRzForRy = true)
        }
        if (deviceAxisCapsCache.size >= 64) {
            deviceAxisCapsCache.clear()
        }
        deviceAxisCapsCache[deviceId] = caps
        return caps
    }

    fun isPhysicalGamepadDevice(deviceId: Int): Boolean {
        if (deviceId < 0) return false
        val dev = InputDevice.getDevice(deviceId) ?: return false
        return isPhysicalGamepadDeviceFromDevice(dev)
    }

    fun isGamepadKeyEvent(event: KeyEvent): Boolean {
        val code = event.keyCode
        val isPadKey = KeyEvent.isGamepadButton(code) ||
            code == KeyEvent.KEYCODE_DPAD_UP ||
            code == KeyEvent.KEYCODE_DPAD_DOWN ||
            code == KeyEvent.KEYCODE_DPAD_LEFT ||
            code == KeyEvent.KEYCODE_DPAD_RIGHT ||
            code == KeyEvent.KEYCODE_DPAD_CENTER
        val fromPadSrc = (event.source and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (event.source and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        if (fromPadSrc || isPadKey) {
            return resolveDeviceAxisCaps(event.deviceId, event.device).isPhysicalGamepad || KeyEvent.isGamepadButton(code)
        }
        return false
    }

    fun queryConnectedControllers(context: Context): List<ConnectedControllerInfo> {
        val out = ArrayList<ConnectedControllerInfo>()
        try {
            val im = context.getSystemService(Context.INPUT_SERVICE) as? InputManager ?: return out
            for (id in im.inputDeviceIds) {
                if (!isPhysicalGamepadDevice(id)) continue
                val dev = InputDevice.getDevice(id) ?: continue
                // Only count devices that actually have joystick motion ranges or gamepad capability
                val hasGamepad = (dev.sources and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                val hasJoystick = (dev.sources and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                if (!hasGamepad && !hasJoystick) continue
                out.add(
                    ConnectedControllerInfo(
                        deviceId = id,
                        name = dev.name ?: "Game Controller",
                        vendorId = dev.vendorId,
                        productId = dev.productId,
                        descriptor = dev.descriptor ?: ""
                    )
                )
            }
        } catch (_: Throwable) {
        }
        return out
    }

    fun androidKeyCodeToPadSlot(keyCode: Int): Int? = when (keyCode) {
        KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_1, KeyEvent.KEYCODE_DPAD_CENTER -> PAD_A
        KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_2 -> PAD_B
        KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_3 -> PAD_X
        KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_4 -> PAD_Y
        KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_5 -> PAD_LB
        KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_6 -> PAD_RB
        KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_7 -> PAD_LT
        KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_8 -> PAD_RT
        KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_BUTTON_9 -> PAD_BACK
        KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_10 -> PAD_START
        KeyEvent.KEYCODE_BUTTON_MODE -> PAD_GUIDE
        KeyEvent.KEYCODE_BUTTON_THUMBL, KeyEvent.KEYCODE_BUTTON_11 -> PAD_L3
        KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_BUTTON_12 -> PAD_R3
        KeyEvent.KEYCODE_DPAD_UP -> PAD_DPAD_UP
        KeyEvent.KEYCODE_DPAD_DOWN -> PAD_DPAD_DOWN
        KeyEvent.KEYCODE_DPAD_LEFT -> PAD_DPAD_LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> PAD_DPAD_RIGHT
        else -> null
    }

    fun extractMotionAxesInto(ev: MotionEvent, out: FloatArray): Boolean {
        if ((ev.source and InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return false
        if (ev.action != MotionEvent.ACTION_MOVE) return false
        val caps = resolveDeviceAxisCaps(ev.deviceId, ev.device)
        if (!caps.isPhysicalGamepad) return false
        out[0] = ev.getAxisValue(MotionEvent.AXIS_X)
        out[1] = ev.getAxisValue(MotionEvent.AXIS_Y)
        out[2] = if (caps.useZForRx) ev.getAxisValue(MotionEvent.AXIS_Z) else ev.getAxisValue(MotionEvent.AXIS_RX)
        out[3] = if (caps.useRzForRy) ev.getAxisValue(MotionEvent.AXIS_RZ) else ev.getAxisValue(MotionEvent.AXIS_RY)
        out[4] = maxOf(ev.getAxisValue(MotionEvent.AXIS_LTRIGGER), ev.getAxisValue(MotionEvent.AXIS_BRAKE))
        out[5] = maxOf(ev.getAxisValue(MotionEvent.AXIS_RTRIGGER), ev.getAxisValue(MotionEvent.AXIS_GAS))
        out[6] = ev.getAxisValue(MotionEvent.AXIS_HAT_X)
        out[7] = ev.getAxisValue(MotionEvent.AXIS_HAT_Y)
        return true
    }

    fun extractMotionAxes(ev: MotionEvent): FloatArray? {
        val out = FloatArray(8)
        return if (extractMotionAxesInto(ev, out)) out else null
    }
}
