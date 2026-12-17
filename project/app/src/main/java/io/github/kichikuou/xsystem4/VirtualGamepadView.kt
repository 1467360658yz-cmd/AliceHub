package io.github.kichikuou.xsystem4

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.util.SparseArray
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import android.widget.Toast
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt

class VirtualGamepadView(context: Context) : View(context) {

    interface Listener {
        fun onControlTappedInEditor(control: VirtualControlSpec)
        fun onControlMovedInEditor(control: VirtualControlSpec)
        fun onSelectionClearedInEditor() {}
        fun onControlDragChangedInEditor(dragging: Boolean) {}
    }

    private class ControlGeometry(
        var spec: VirtualControlSpec,
        val cx: Float,
        val cy: Float,
        val halfW: Float,
        val halfH: Float,
        val radius: Float
    ) {
        fun contains(x: Float, y: Float): Boolean {
            return if (spec.kind == VirtualControlKind.BUTTON && spec.shape != VirtualButtonShape.CIRCLE) {
                val pad = radius * 0.14f
                x >= cx - halfW - pad && x <= cx + halfW + pad &&
                    y >= cy - halfH - pad && y <= cy + halfH + pad
            } else {
                hypot((x - cx).toDouble(), (y - cy).toDouble()) <= radius * 1.18
            }
        }
    }

    private data class ActiveTouch(
        val controlId: String,
        val kind: VirtualControlKind,
        val startX: Float,
        val startY: Float,
        val origXNorm: Float,
        val origYNorm: Float,
        var dragging: Boolean = false
    )

    var listener: Listener? = null

    /**
     * Resolves the view (the SDL surface) that should receive touches which do not hit any
     * control while this overlay already owns the gesture. Without this, once a finger holds a
     * virtual control every additional finger is captured by this full-screen overlay and the
     * game never sees it.
     */
    var passthroughTargetProvider: (() -> View?)? = null

    private val passthroughIds = LinkedHashSet<Int>()
    private val passthroughLastPos = HashMap<Int, android.graphics.PointF>() // in target coords
    private var passthroughDownTime = 0L
    private var lastPassthroughDeviceId = 0
    private var lastPassthroughSource = android.view.InputDevice.SOURCE_TOUCHSCREEN
    private val tmpLoc = IntArray(2)
    private var passthroughIdxScratch = IntArray(16)
    private var passthroughPropsScratch = Array(16) { MotionEvent.PointerProperties() }
    private var passthroughCoordsScratch = Array(16) { MotionEvent.PointerCoords() }

    private var profile: GamepadProfile = GamepadProfile()
    private var editMode: Boolean = false
    private var selectedControlId: String? = null
    private var ctrlToggleLatched: Boolean = false
    private var hiddenByMovie: Boolean = false
    private var editorAccentColor: Int = 0xFFA9B6FF.toInt()

    fun setEditorAccentColor(color: Int) {
        editorAccentColor = color
        invalidate()
    }

    private val activeTouches = SparseArray<ActiveTouch>()
    private val pressedButtonIds = HashSet<String>()
    private val toggledLatchedIds = HashSet<String>()
    private val stickPositions = HashMap<String, android.graphics.PointF>() // id -> (-1..1, -1..1)
    private val activeStickIds = HashSet<String>()
    private val dpadDirs = BooleanArray(4) // L, R, U, D

    private var abxySwapped: Boolean = GamepadBridge.loadVirtualAbxyNintendoLayout(context)
    private val density = resources.displayMetrics.density
    private fun dp(v: Float): Float = v * density

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = dp(1.4f)
    }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        typeface = Typeface.DEFAULT_BOLD
        textAlign = Paint.Align.CENTER
    }
    private val subTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xCCFFFFFF.toInt()
        textAlign = Paint.Align.CENTER
    }
    private val editorDashPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = dp(1.5f)
        pathEffect = DashPathEffect(floatArrayOf(dp(5f), dp(4f)), 0f)
    }
    private val gridPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = dp(0.8f)
        color = 0x26FFFFFF
    }
    private val tmpRect = RectF()
    private val tmpPath = Path()

    init {
        isClickable = false
        isFocusable = false
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        reloadAbxyLayout()
    }

    fun reloadAbxyLayout() {
        val next = GamepadBridge.loadVirtualAbxyNintendoLayout(context)
        if (abxySwapped != next) {
            abxySwapped = next
            invalidateGeometryCache()
            invalidate()
        }
    }

    fun setProfile(newProfile: GamepadProfile) {
        val oldProfile = profile
        if (!editMode) {
            releaseAllInputs()
        }
        profile = newProfile
        val existingGeoms = cachedGeoms
        if (existingGeoms != null && oldProfile.virtual.globalScalePct == newProfile.virtual.globalScalePct) {
            val oldControls = oldProfile.virtual.controls
            val newControls = newProfile.virtual.controls
            if (oldControls === newControls) {
                // Non-geometry property change (e.g. global opacity, deadzone, gridSnap): keep cached geometry & labels.
            } else if (canReuseGeometries(oldControls, newControls)) {
                var labelsChanged = false
                var geomIdx = 0
                for (i in newControls.indices) {
                    val oldSpec = oldControls[i]
                    val newSpec = newControls[i]
                    if (oldSpec.label != newSpec.label ||
                        oldSpec.action != newSpec.action ||
                        oldSpec.stickMode != newSpec.stickMode
                    ) {
                        labelsChanged = true
                    }
                    if (newSpec.visible || editMode) {
                        if (geomIdx < existingGeoms.size) {
                            existingGeoms[geomIdx].spec = newSpec
                        }
                        geomIdx++
                    }
                }
                if (geomIdx != existingGeoms.size) {
                    invalidateGeometryCache()
                } else if (labelsChanged) {
                    cachedDisplayLabels.clear()
                }
            } else {
                invalidateGeometryCache()
            }
        } else {
            invalidateGeometryCache()
        }
        updateVisibilityState()
        invalidate()
    }

    private fun canReuseGeometries(
        oldControls: List<VirtualControlSpec>,
        newControls: List<VirtualControlSpec>
    ): Boolean {
        if (oldControls === newControls) return true
        if (oldControls.size != newControls.size) return false
        for (i in oldControls.indices) {
            val a = oldControls[i]
            val b = newControls[i]
            if (a.id != b.id ||
                a.kind != b.kind ||
                a.visible != b.visible ||
                a.shape != b.shape ||
                a.scale != b.scale ||
                a.xNorm != b.xNorm ||
                a.yNorm != b.yNorm
            ) {
                return false
            }
        }
        return true
    }

    fun getProfile(): GamepadProfile = profile

    fun setEditMode(enabled: Boolean, selectedId: String? = selectedControlId) {
        if (editMode == enabled && selectedControlId == selectedId) return
        releaseAllInputs()
        editMode = enabled
        selectedControlId = if (enabled) selectedId else null
        invalidateGeometryCache()
        updateVisibilityState()
        invalidate()
    }

    fun isLayoutEditMode(): Boolean = editMode

    fun setSelectedControlId(id: String?) {
        selectedControlId = id
        invalidate()
    }

    fun setCtrlToggleLatched(latched: Boolean) {
        if (ctrlToggleLatched != latched) {
            ctrlToggleLatched = latched
            invalidate()
        }
    }

    fun setHiddenByMovie(hidden: Boolean) {
        if (hiddenByMovie != hidden) {
            hiddenByMovie = hidden
            if (hidden && !editMode) {
                releaseAllInputs()
            }
            updateVisibilityState()
        }
    }

    internal fun resumeVisibilityState(): String =
        "visible=$visibility enabled=${profile.virtual.enabled} " +
            "movie=$hiddenByMovie edit=$editMode " +
            "controls=${profile.virtual.controls.size}"

    private fun updateVisibilityState() {
        val shouldShow = editMode ||
            (profile.virtual.enabled && !hiddenByMovie)
        visibility = if (shouldShow) VISIBLE else GONE
    }

    fun releaseAllInputs() {
        activeTouches.clear()
        cancelPassthrough()
        pressedButtonIds.clear()
        // Native reset clears toggle latches too; keep UI state in sync.
        toggledLatchedIds.clear()
        activeStickIds.clear()
        dpadDirs.fill(false)
        if (!editMode && GameModifierBridge.isLoaded()) {
            try {
                GamepadBridge.nativeClearVirtualInputs()
            } catch (_: Throwable) {
            }
        }
        invalidate()
    }

    private var cachedGeoms: List<ControlGeometry>? = null
    private var cachedGeomWidth = -1
    private var cachedGeomHeight = -1
    private var cachedGeomEditMode = false
    private val cachedDisplayLabels = HashMap<String, String>()
    private val tmpFm = Paint.FontMetrics()
    private val dpadArrowLabels = arrayOf("◀", "▶", "▲", "▼")
    private val dpadOffsetsX = FloatArray(4)
    private val dpadOffsetsY = FloatArray(4)

    private fun invalidateGeometryCache() {
        cachedGeoms = null
        cachedDisplayLabels.clear()
    }

    private fun pairedFaceButtonId(id: String): String? = when (id) {
        "btn_a" -> "btn_b"
        "btn_b" -> "btn_a"
        "btn_x" -> "btn_y"
        "btn_y" -> "btn_x"
        else -> null
    }

    private fun pairedFaceControl(spec: VirtualControlSpec): VirtualControlSpec? {
        if (!abxySwapped || spec.kind != VirtualControlKind.BUTTON || !spec.visible) return null
        val pairedId = pairedFaceButtonId(spec.id) ?: return null
        return profile.virtual.controls.firstOrNull {
            it.id == pairedId && it.kind == VirtualControlKind.BUTTON && it.visible
        }
    }

    private fun resolveDisplayLabel(spec: VirtualControlSpec): String {
        if (spec.id == GamepadBridge.VIRTUAL_SWAP_ABXY_ID) {
            return if (abxySwapped) "BAYX" else "ABXY"
        }
        return cachedDisplayLabels.getOrPut(spec.id) {
            val shownSpec = pairedFaceControl(spec) ?: spec
            GamepadBridge.displayLabel(context, shownSpec)
        }
    }

    /** Toggle between the Xbox (ABXY) and Nintendo (BAYX) face-button layouts. */
    fun toggleAbxySwap() {
        // Release held / toggle-latched inputs before flipping so no native slot stays stuck
        // with its previous action; Android nativeClearVirtualInputs preserves ctrlSkipLatched.
        releaseAllInputs()
        abxySwapped = !abxySwapped
        GamepadBridge.saveVirtualAbxyNintendoLayout(context, abxySwapped)
        invalidateGeometryCache()
        invalidate()
        Toast.makeText(
            context,
            GamepadBridge.tr(
                context,
                if (abxySwapped) "按键布局：任天堂（BAYX）" else "按键布局：Xbox（ABXY）",
                if (abxySwapped) "ボタン配置：任天堂（BAYX）" else "ボタン配置：Xbox（ABXY）",
                if (abxySwapped) "Button layout: Nintendo (BAYX)" else "Button layout: Xbox (ABXY)"
            ),
            Toast.LENGTH_SHORT
        ).show()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        cachedGeoms = null
    }

    private fun computeGeometries(): List<ControlGeometry> {
        val wInt = width
        val hInt = height
        val existing = cachedGeoms
        if (existing != null && cachedGeomWidth == wInt && cachedGeomHeight == hInt && cachedGeomEditMode == editMode) {
            return existing
        }
        val w = wInt.toFloat()
        val h = hInt.toFloat()
        if (w <= 0f || h <= 0f) return emptyList()
        val shortEdge = min(w, h)
        val globalScale = profile.virtual.globalScalePct / 100f
        val list = ArrayList<ControlGeometry>(profile.virtual.controls.size)
        for (spec in profile.virtual.controls) {
            if (!spec.visible && !editMode) continue
            val s = spec.scale * globalScale
            val baseRadius = when (spec.kind) {
                VirtualControlKind.DPAD -> (shortEdge * 0.145f).coerceIn(dp(18f), dp(74f))
                VirtualControlKind.STICK -> (shortEdge * 0.140f).coerceIn(dp(18f), dp(70f))
                VirtualControlKind.BUTTON -> when (spec.shape) {
                    VirtualButtonShape.CIRCLE -> (shortEdge * 0.068f).coerceIn(dp(10f), dp(36f))
                    VirtualButtonShape.PILL -> (shortEdge * 0.044f).coerceIn(dp(7f), dp(24f))
                    VirtualButtonShape.SQUARE -> (shortEdge * 0.062f).coerceIn(dp(10f), dp(34f))
                }
            }
            val r = baseRadius * s
            val hw = if (spec.kind == VirtualControlKind.BUTTON && spec.shape == VirtualButtonShape.PILL) {
                r * 1.75f
            } else {
                r
            }
            val hh = r
            val cx = (spec.xNorm * w).coerceIn(hw + dp(4f), (w - hw - dp(4f)).coerceAtLeast(hw))
            val cy = (spec.yNorm * h).coerceIn(hh + dp(4f), (h - hh - dp(4f)).coerceAtLeast(hh))
            list.add(ControlGeometry(spec, cx, cy, hw, hh, r))
        }
        cachedGeoms = list
        cachedGeomWidth = wInt
        cachedGeomHeight = hInt
        cachedGeomEditMode = editMode
        return list
    }

    private fun hitTestControl(geoms: List<ControlGeometry>, x: Float, y: Float): ControlGeometry? {
        for (i in geoms.indices.reversed()) {
            if (geoms[i].contains(x, y)) return geoms[i]
        }
        return null
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (visibility != VISIBLE) return false
        val geoms = computeGeometries()
        if (geoms.isEmpty() && !editMode) return false

        val action = event.actionMasked
        val actionIndex = event.actionIndex

        if (editMode) {
            return handleEditorTouch(event, action, geoms)
        }

        when (action) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val pid = event.getPointerId(actionIndex)
                val x = event.getX(actionIndex)
                val y = event.getY(actionIndex)
                val hit = hitTestControl(geoms, x, y)
                if (hit == null) {
                    if (action == MotionEvent.ACTION_DOWN) return false
                    // Extra finger outside every control: hand it to the game surface.
                    if (passthroughIds.isEmpty()) passthroughDownTime = event.eventTime
                    passthroughIds.add(pid)
                    forwardPassthrough(event, pid, isDown = true)
                    return true
                }
                activeTouches.put(
                    pid,
                    ActiveTouch(
                        controlId = hit.spec.id,
                        kind = hit.spec.kind,
                        startX = x,
                        startY = y,
                        origXNorm = hit.spec.xNorm,
                        origYNorm = hit.spec.yNorm
                    )
                )
                if (profile.virtual.hapticFeedback) {
                    try {
                        performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                    } catch (_: Throwable) {
                    }
                }
                applyControlTouchUpdate(hit, x, y, true)
                invalidate()
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                if (passthroughIds.isNotEmpty()) forwardPassthrough(event, -1, isDown = false)
                if (activeTouches.size() == 0) return passthroughIds.isNotEmpty()
                var visualChanged = false
                for (i in 0 until event.pointerCount) {
                    val pid = event.getPointerId(i)
                    val active = activeTouches.get(pid) ?: continue
                    val geom = findGeomById(geoms, active.controlId) ?: continue
                    if (geom.spec.kind == VirtualControlKind.DPAD || geom.spec.kind == VirtualControlKind.STICK) {
                        applyControlTouchUpdate(geom, event.getX(i), event.getY(i), true)
                        visualChanged = true
                    }
                }
                if (visualChanged) {
                    invalidate()
                }
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                val pid = event.getPointerId(actionIndex)
                if (passthroughIds.contains(pid)) {
                    forwardPassthrough(event, pid, isDown = false)
                    passthroughIds.remove(pid)
                    passthroughLastPos.remove(pid)
                    return true
                }
                val active = activeTouches.get(pid)
                if (active != null) {
                    activeTouches.remove(pid)
                    var remainingPointerIdx = -1
                    if (action == MotionEvent.ACTION_POINTER_UP) {
                        for (i in 0 until activeTouches.size()) {
                            if (activeTouches.valueAt(i).controlId == active.controlId) {
                                val candidateIdx = event.findPointerIndex(activeTouches.keyAt(i))
                                if (candidateIdx >= 0 && candidateIdx != actionIndex) {
                                    remainingPointerIdx = candidateIdx
                                    break
                                }
                            }
                        }
                    }
                    val geom = findGeomById(geoms, active.controlId)
                    if (geom != null) {
                        if (remainingPointerIdx >= 0) {
                            if (geom.spec.kind == VirtualControlKind.DPAD || geom.spec.kind == VirtualControlKind.STICK) {
                                applyControlTouchUpdate(
                                    geom,
                                    event.getX(remainingPointerIdx),
                                    event.getY(remainingPointerIdx),
                                    true
                                )
                            }
                        } else {
                            applyControlTouchRelease(geom)
                        }
                    }
                    invalidate()
                    return true
                }
                return activeTouches.size() > 0 || passthroughIds.isNotEmpty()
            }
            MotionEvent.ACTION_CANCEL -> {
                releaseAllInputs()
                return false
            }
        }
        return activeTouches.size() > 0 || passthroughIds.isNotEmpty()
    }

    private fun findGeomById(geoms: List<ControlGeometry>, id: String): ControlGeometry? {
        for (i in 0 until geoms.size) {
            val g = geoms[i]
            if (g.spec.id == id) return g
        }
        return null
    }

    private fun ensurePassthroughCapacity(needed: Int) {
        if (needed <= passthroughIdxScratch.size) return
        val newCap = maxOf(needed, passthroughIdxScratch.size * 2)
        passthroughIdxScratch = IntArray(newCap)
        passthroughPropsScratch = Array(newCap) { idx ->
            if (idx < passthroughPropsScratch.size) passthroughPropsScratch[idx]
            else MotionEvent.PointerProperties()
        }
        passthroughCoordsScratch = Array(newCap) { idx ->
            if (idx < passthroughCoordsScratch.size) passthroughCoordsScratch[idx]
            else MotionEvent.PointerCoords()
        }
    }

    /**
     * Re-dispatches the pointers tracked in [passthroughIds] to the game surface as a
     * self-contained gesture. [actionPid] is the pointer going down/up (or -1 for MOVE).
     */
    private fun forwardPassthrough(event: MotionEvent, actionPid: Int, isDown: Boolean) {
        val target = passthroughTargetProvider?.invoke() ?: return
        val ptrCount = event.pointerCount
        ensurePassthroughCapacity(ptrCount)
        var count = 0
        for (i in 0 until ptrCount) {
            if (passthroughIds.contains(event.getPointerId(i))) {
                passthroughIdxScratch[count++] = i
            }
        }
        if (count == 0) return
        getLocationOnScreen(tmpLoc)
        val ox = tmpLoc[0]
        val oy = tmpLoc[1]
        target.getLocationOnScreen(tmpLoc)
        val dx = (ox - tmpLoc[0]).toFloat()
        val dy = (oy - tmpLoc[1]).toFloat()
        val props = passthroughPropsScratch
        val coords = passthroughCoordsScratch
        var actionIdx = 0
        for (k in 0 until count) {
            val i = passthroughIdxScratch[k]
            val p = props[k]
            val c = coords[k]
            event.getPointerProperties(i, p)
            event.getPointerCoords(i, c)
            c.x += dx
            c.y += dy
            if (p.id == actionPid) actionIdx = k
            val pos = passthroughLastPos[p.id]
            if (pos != null) {
                pos.set(c.x, c.y)
            } else {
                passthroughLastPos[p.id] = android.graphics.PointF(c.x, c.y)
            }
        }
        val outAction = when {
            actionPid < 0 -> MotionEvent.ACTION_MOVE
            count == 1 -> if (isDown) MotionEvent.ACTION_DOWN else MotionEvent.ACTION_UP
            else -> (if (isDown) MotionEvent.ACTION_POINTER_DOWN else MotionEvent.ACTION_POINTER_UP) or
                (actionIdx shl MotionEvent.ACTION_POINTER_INDEX_SHIFT)
        }
        lastPassthroughDeviceId = event.deviceId
        lastPassthroughSource = if (event.source != 0) {
            event.source
        } else {
            android.view.InputDevice.SOURCE_TOUCHSCREEN
        }
        val out = MotionEvent.obtain(
            passthroughDownTime, event.eventTime, outAction, count, props, coords,
            event.metaState, event.buttonState, 1f, 1f, event.deviceId, 0, event.source, event.flags
        )
        try {
            target.dispatchTouchEvent(out)
        } catch (_: Throwable) {
        } finally {
            out.recycle()
        }
    }

    private fun cancelPassthrough() {
        if (passthroughIds.isEmpty()) return
        val target = passthroughTargetProvider?.invoke()
        val ids = passthroughIds.filter { passthroughLastPos.containsKey(it) }
        if (target != null && ids.isNotEmpty()) {
            val now = android.os.SystemClock.uptimeMillis()
            val props = Array(ids.size) { k ->
                MotionEvent.PointerProperties().apply {
                    id = ids[k]
                    toolType = MotionEvent.TOOL_TYPE_FINGER
                }
            }
            val coords = Array(ids.size) { k ->
                MotionEvent.PointerCoords().apply {
                    val pos = passthroughLastPos[ids[k]]!!
                    x = pos.x
                    y = pos.y
                    pressure = 1f
                    size = 1f
                }
            }
            val out = MotionEvent.obtain(
                passthroughDownTime, now, MotionEvent.ACTION_CANCEL, ids.size, props, coords,
                0, 0, 1f, 1f, lastPassthroughDeviceId, 0, lastPassthroughSource, 0
            )
            try {
                target.dispatchTouchEvent(out)
            } catch (_: Throwable) {
            } finally {
                out.recycle()
            }
        }
        passthroughIds.clear()
        passthroughLastPos.clear()
    }

    private fun handleEditorTouch(
        event: MotionEvent,
        action: Int,
        geoms: List<ControlGeometry>
    ): Boolean {
        val w = width.toFloat().coerceAtLeast(1f)
        val h = height.toFloat().coerceAtLeast(1f)
        when (action) {
            MotionEvent.ACTION_DOWN -> {
                val x = event.x
                val y = event.y
                val hit = hitTestControl(geoms, x, y)
                if (hit == null) {
                    if (selectedControlId != null) {
                        selectedControlId = null
                        invalidate()
                        listener?.onSelectionClearedInEditor()
                    }
                    return true
                }
                parent?.requestDisallowInterceptTouchEvent(true)
                selectedControlId = hit.spec.id
                activeTouches.put(
                    event.getPointerId(0),
                    ActiveTouch(
                        controlId = hit.spec.id,
                        kind = hit.spec.kind,
                        startX = x,
                        startY = y,
                        origXNorm = hit.spec.xNorm,
                        origYNorm = hit.spec.yNorm
                    )
                )
                invalidate()
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                val pid = event.getPointerId(0)
                val active = activeTouches.get(pid) ?: return true
                val dx = event.x - active.startX
                val dy = event.y - active.startY
                if (abs(dx) > dp(6f) || abs(dy) > dp(6f)) {
                    if (!active.dragging) {
                        active.dragging = true
                        listener?.onControlDragChangedInEditor(true)
                    }
                }
                if (active.dragging) {
                    var nx = (active.origXNorm + dx / w).coerceIn(GamepadBridge.POS_X_MIN, GamepadBridge.POS_X_MAX)
                    var ny = (active.origYNorm + dy / h).coerceIn(GamepadBridge.POS_Y_MIN, GamepadBridge.POS_Y_MAX)
                    if (profile.virtual.gridSnap) {
                        val g = GamepadBridge.GRID_STEP
                        nx = ((nx / g).roundToInt() * g).coerceIn(GamepadBridge.POS_X_MIN, GamepadBridge.POS_X_MAX)
                        ny = ((ny / g).roundToInt() * g).coerceIn(GamepadBridge.POS_Y_MIN, GamepadBridge.POS_Y_MAX)
                    }
                    updateControlSpec(active.controlId) { it.copy(xNorm = nx, yNorm = ny) }
                    invalidate()
                }
                return true
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                parent?.requestDisallowInterceptTouchEvent(false)
                val pid = event.getPointerId(0)
                val active = activeTouches.get(pid)
                activeTouches.remove(pid)
                if (active != null) {
                    if (active.dragging) {
                        listener?.onControlDragChangedInEditor(false)
                    }
                    val current = profile.virtual.controls.firstOrNull { it.id == active.controlId }
                    if (current != null) {
                        if (active.dragging) {
                            listener?.onControlMovedInEditor(current)
                        } else if (action == MotionEvent.ACTION_UP) {
                            listener?.onControlTappedInEditor(current)
                        }
                    }
                }
                invalidate()
                return true
            }
        }
        return true
    }

    private fun updateControlSpec(id: String, transform: (VirtualControlSpec) -> VirtualControlSpec) {
        val nextControls = profile.virtual.controls.map { spec ->
            if (spec.id == id) transform(spec) else spec
        }
        profile = profile.copy(virtual = profile.virtual.copy(controls = nextControls))
        invalidateGeometryCache()
    }

    private fun applyControlTouchUpdate(geom: ControlGeometry, x: Float, y: Float, pressed: Boolean) {
        val spec = geom.spec
        when (spec.kind) {
            VirtualControlKind.BUTTON -> {
                val wasDown = pressedButtonIds.contains(spec.id)
                if (pressed && !wasDown) {
                    pressedButtonIds.add(spec.id)
                    if (effectiveActionFor(spec).toggleMode) {
                        if (toggledLatchedIds.contains(spec.id)) {
                            toggledLatchedIds.remove(spec.id)
                        } else {
                            toggledLatchedIds.add(spec.id)
                        }
                    }
                    sendButtonNative(spec, true)
                }
            }
            VirtualControlKind.DPAD -> {
                val dx = x - geom.cx
                val dy = y - geom.cy
                val dist = hypot(dx.toDouble(), dy.toDouble()).toFloat()
                if (dist > geom.radius * 0.16f) {
                    val threshold = dist * 0.38f
                    dpadDirs[0] = dx < -threshold // Left
                    dpadDirs[1] = dx > threshold  // Right
                    dpadDirs[2] = dy < -threshold // Up
                    dpadDirs[3] = dy > threshold  // Down
                } else {
                    dpadDirs[0] = false
                    dpadDirs[1] = false
                    dpadDirs[2] = false
                    dpadDirs[3] = false
                }
                if (GameModifierBridge.isLoaded()) {
                    try {
                        GamepadBridge.nativeSetVirtualDPad(
                            spec.stickMode, dpadDirs[0], dpadDirs[1], dpadDirs[2], dpadDirs[3]
                        )
                    } catch (_: Throwable) {
                    }
                }
            }
            VirtualControlKind.STICK -> {
                val travel = (geom.radius * 0.68f).coerceAtLeast(1f)
                var dx = x - geom.cx
                var dy = y - geom.cy
                val dist = hypot(dx.toDouble(), dy.toDouble()).toFloat()
                if (dist > travel) {
                    dx = dx / dist * travel
                    dy = dy / dist * travel
                }
                val nx = (dx / travel).coerceIn(-1f, 1f)
                val ny = (dy / travel).coerceIn(-1f, 1f)
                val pos = stickPositions[spec.id]
                if (pos != null) {
                    pos.set(nx, ny)
                } else {
                    stickPositions[spec.id] = android.graphics.PointF(nx, ny)
                }
                activeStickIds.add(spec.id)
                val stickIdx = if (spec.id == "stick_r") 1 else 0
                if (GameModifierBridge.isLoaded()) {
                    try {
                        GamepadBridge.nativeSetVirtualStick(stickIdx, nx, ny)
                    } catch (_: Throwable) {
                    }
                }
            }
        }
    }

    private fun applyControlTouchRelease(geom: ControlGeometry) {
        val spec = geom.spec
        when (spec.kind) {
            VirtualControlKind.BUTTON -> {
                if (pressedButtonIds.remove(spec.id)) {
                    sendButtonNative(spec, false)
                }
            }
            VirtualControlKind.DPAD -> {
                dpadDirs.fill(false)
                if (GameModifierBridge.isLoaded()) {
                    try {
                        GamepadBridge.nativeSetVirtualDPad(spec.stickMode, false, false, false, false)
                    } catch (_: Throwable) {
                    }
                }
            }
            VirtualControlKind.STICK -> {
                activeStickIds.remove(spec.id)
                stickPositions[spec.id]?.set(0f, 0f)
                val stickIdx = if (spec.id == "stick_r") 1 else 0
                if (GameModifierBridge.isLoaded()) {
                    try {
                        GamepadBridge.nativeSetVirtualStick(stickIdx, 0f, 0f)
                    } catch (_: Throwable) {
                    }
                }
            }
        }
    }

    private fun sendButtonNative(spec: VirtualControlSpec, pressed: Boolean) {
        if (!GameModifierBridge.isLoaded()) return
        val action = effectiveActionFor(spec)
        try {
            GamepadBridge.nativeSetVirtualButton(
                spec.slotId,
                action.type,
                action.code,
                action.code2,
                action.toggleMode,
                pressed
            )
        } catch (_: Throwable) {
        }
    }

    /** In Nintendo layout canonical face buttons (btn_a↔btn_b, btn_x↔btn_y) trade places. */
    private fun effectiveActionFor(spec: VirtualControlSpec): GamepadActionSpec =
        pairedFaceControl(spec)?.action ?: spec.action

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width <= 0 || height <= 0) return

        if (editMode && profile.virtual.gridSnap) {
            drawEditorGrid(canvas)
        }

        val geoms = computeGeometries()
        val globalOpacity = profile.virtual.globalOpacityPct / 100f

        for (geom in geoms) {
            val spec = geom.spec
            val baseAlpha = (globalOpacity * spec.opacity).coerceIn(0.15f, 1.0f)
            val alphaInt = when {
                !spec.visible -> 72
                editMode -> (baseAlpha * 255).toInt().coerceIn(145, 255)
                else -> (baseAlpha * 255).toInt().coerceIn(30, 255)
            }
            when (spec.kind) {
                VirtualControlKind.DPAD -> drawDPad(canvas, geom, alphaInt)
                VirtualControlKind.STICK -> drawStick(canvas, geom, alphaInt)
                VirtualControlKind.BUTTON -> drawButton(canvas, geom, alphaInt)
            }
            if (editMode) {
                drawEditorFrame(canvas, geom)
            }
        }
    }

    private fun drawEditorGrid(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        // Draw exactly the snap lattice: faint lines every GRID_STEP, stronger every 2nd.
        val step = GamepadBridge.GRID_STEP
        val n = (1f / step).roundToInt()
        for (i in 1 until n) {
            val f = i * step
            gridPaint.color = if (i % 2 == 0) 0x16FFFFFF else 0x0BFFFFFF
            canvas.drawLine(w * f, 0f, w * f, h, gridPaint)
            canvas.drawLine(0f, h * f, w, h * f, gridPaint)
        }
        gridPaint.color = 0x3BA9B6FF
        canvas.drawLine(w * 0.5f, 0f, w * 0.5f, h, gridPaint)
        canvas.drawLine(0f, h * 0.5f, w, h * 0.5f, gridPaint)
    }

    private fun drawEditorFrame(canvas: Canvas, geom: ControlGeometry) {
        val isSel = geom.spec.id == selectedControlId
        if (!isSel && geom.spec.visible) return

        val pad = dp(5f)
        val left = geom.cx - geom.halfW - pad
        val top = geom.cy - geom.halfH - pad
        val right = geom.cx + geom.halfW + pad
        val bottom = geom.cy + geom.halfH + pad
        tmpRect.set(left, top, right, bottom)

        if (isSel) {
            strokePaint.color = editorAccentColor
            strokePaint.strokeWidth = dp(1.8f)
            val cr = if (geom.spec.kind == VirtualControlKind.BUTTON && geom.spec.shape == VirtualButtonShape.CIRCLE) {
                (right - left) * 0.5f
            } else {
                dp(12f)
            }
            canvas.drawRoundRect(tmpRect, cr, cr, strokePaint)
            fillPaint.color = editorAccentColor
            val dotR = dp(3.2f)
            canvas.drawCircle(left, top, dotR, fillPaint)
            canvas.drawCircle(right, top, dotR, fillPaint)
            canvas.drawCircle(left, bottom, dotR, fillPaint)
            canvas.drawCircle(right, bottom, dotR, fillPaint)
        } else {
            editorDashPaint.color = 0x77FF9C92
            editorDashPaint.strokeWidth = dp(1.1f)
            canvas.drawRoundRect(tmpRect, dp(10f), dp(10f), editorDashPaint)
        }
    }

    private fun drawDPad(canvas: Canvas, geom: ControlGeometry, alphaInt: Int) {
        val r = geom.radius
        val cx = geom.cx
        val cy = geom.cy
        val armW = r * 0.34f

        // Base backdrop circle
        fillPaint.color = Color.argb((alphaInt * 0.35f).toInt(), 12, 16, 24)
        canvas.drawCircle(cx, cy, r * 0.96f, fillPaint)

        // Cross outline
        tmpPath.reset()
        tmpPath.moveTo(cx - armW, cy - r * 0.92f)
        tmpPath.lineTo(cx + armW, cy - r * 0.92f)
        tmpPath.lineTo(cx + armW, cy - armW)
        tmpPath.lineTo(cx + r * 0.92f, cy - armW)
        tmpPath.lineTo(cx + r * 0.92f, cy + armW)
        tmpPath.lineTo(cx + armW, cy + armW)
        tmpPath.lineTo(cx + armW, cy + r * 0.92f)
        tmpPath.lineTo(cx - armW, cy + r * 0.92f)
        tmpPath.lineTo(cx - armW, cy + armW)
        tmpPath.lineTo(cx - r * 0.92f, cy + armW)
        tmpPath.lineTo(cx - r * 0.92f, cy - armW)
        tmpPath.lineTo(cx - armW, cy - armW)
        tmpPath.close()

        fillPaint.color = Color.argb((alphaInt * 0.68f).toInt(), 24, 28, 38)
        canvas.drawPath(tmpPath, fillPaint)
        strokePaint.color = Color.argb((alphaInt * 0.85f).toInt(), 210, 224, 248)
        strokePaint.strokeWidth = dp(1.4f)
        canvas.drawPath(tmpPath, strokePaint)

        // Direction highlight wedges + arrows
        val arrowOff = r * 0.62f
        dpadOffsetsX[0] = -arrowOff; dpadOffsetsX[1] = arrowOff; dpadOffsetsX[2] = 0f; dpadOffsetsX[3] = 0f
        dpadOffsetsY[0] = 0f; dpadOffsetsY[1] = 0f; dpadOffsetsY[2] = -arrowOff; dpadOffsetsY[3] = arrowOff
        textPaint.textSize = (r * 0.30f).coerceIn(dp(10f), dp(18f))
        textPaint.getFontMetrics(tmpFm)
        val textCenterOffset = -(tmpFm.ascent + tmpFm.descent) * 0.5f

        for (dirIdx in 0 until 4) {
            val active = dpadDirs[dirIdx]
            if (active) {
                fillPaint.color = Color.argb(alphaInt.coerceAtLeast(160), 66, 165, 245)
                when (dirIdx) {
                    0 -> tmpRect.set(cx - r * 0.90f, cy - armW, cx - armW, cy + armW)
                    1 -> tmpRect.set(cx + armW, cy - armW, cx + r * 0.90f, cy + armW)
                    2 -> tmpRect.set(cx - armW, cy - r * 0.90f, cx + armW, cy - armW)
                    else -> tmpRect.set(cx - armW, cy + armW, cx + armW, cy + r * 0.90f)
                }
                canvas.drawRoundRect(tmpRect, dp(4f), dp(4f), fillPaint)
            }
            textPaint.color = if (active) Color.WHITE else Color.argb((alphaInt * 0.9f).toInt(), 230, 238, 250)
            canvas.drawText(dpadArrowLabels[dirIdx], cx + dpadOffsetsX[dirIdx], cy + dpadOffsetsY[dirIdx] + textCenterOffset, textPaint)
        }
    }

    private fun drawStick(canvas: Canvas, geom: ControlGeometry, alphaInt: Int) {
        val r = geom.radius
        val cx = geom.cx
        val cy = geom.cy
        val active = activeStickIds.contains(geom.spec.id)
        val pos = if (active) stickPositions[geom.spec.id] else null
        val nx = pos?.x ?: 0f
        val ny = pos?.y ?: 0f

        // Outer ring
        fillPaint.color = Color.argb((alphaInt * 0.45f).toInt(), 16, 20, 30)
        canvas.drawCircle(cx, cy, r, fillPaint)
        strokePaint.color = if (active) {
            Color.argb(alphaInt.coerceAtLeast(180), 100, 181, 246)
        } else {
            Color.argb((alphaInt * 0.72f).toInt(), 210, 224, 248)
        }
        strokePaint.strokeWidth = dp(1.5f)
        canvas.drawCircle(cx, cy, r, strokePaint)

        // Subtle inner deadzone ring
        val travel = r * 0.68f
        val dzFrac = (profile.physical.deadzonePct / 100f).coerceIn(0.05f, 0.45f)
        strokePaint.color = Color.argb((alphaInt * 0.30f).toInt(), 255, 255, 255)
        strokePaint.strokeWidth = dp(1f)
        canvas.drawCircle(cx, cy, travel * dzFrac, strokePaint)

        // Thumb cap
        val kx = cx + nx * travel
        val ky = cy + ny * travel
        val knobR = r * 0.44f
        fillPaint.color = if (active) {
            Color.argb(alphaInt.coerceAtLeast(190), 56, 142, 230)
        } else {
            Color.argb((alphaInt * 0.80f).toInt(), 45, 56, 74)
        }
        canvas.drawCircle(kx, ky, knobR, fillPaint)
        strokePaint.color = Color.argb(alphaInt.coerceAtLeast(140), 235, 245, 255)
        strokePaint.strokeWidth = dp(1.4f)
        canvas.drawCircle(kx, ky, knobR, strokePaint)

        val stickLabel = resolveDisplayLabel(geom.spec)
        if (stickLabel.isNotBlank()) {
            subTextPaint.textSize = (r * 0.24f).coerceIn(dp(9f), dp(13f))
            subTextPaint.color = Color.argb((alphaInt * 0.85f).toInt(), 240, 246, 255)
            subTextPaint.getFontMetrics(tmpFm)
            canvas.drawText(stickLabel, kx, ky - (tmpFm.ascent + tmpFm.descent) * 0.5f, subTextPaint)
        }
    }

    private fun drawButton(canvas: Canvas, geom: ControlGeometry, alphaInt: Int) {
        val spec = geom.spec
        val isCtrlLatched = effectiveActionFor(spec).type == GamepadBridge.ACTION_CTRL_TOGGLE && ctrlToggleLatched
        val isCustomLatched = toggledLatchedIds.contains(spec.id) || isCtrlLatched
        val isPressed = pressedButtonIds.contains(spec.id) || isCustomLatched

        val bgColor = when {
            isCustomLatched -> Color.argb(alphaInt.coerceAtLeast(195), 31, 122, 69)
            isPressed -> Color.argb(alphaInt.coerceAtLeast(195), 53, 122, 214)
            else -> Color.argb((alphaInt * 0.72f).toInt(), 18, 23, 33)
        }
        val borderColor = when {
            isCustomLatched -> Color.argb(240, 129, 230, 165)
            isPressed -> Color.argb(240, 144, 202, 249)
            else -> Color.argb((alphaInt * 0.82f).toInt(), 215, 226, 242)
        }

        fillPaint.color = bgColor
        strokePaint.color = borderColor
        strokePaint.strokeWidth = if (isPressed) dp(2.0f) else dp(1.3f)

        if (spec.shape == VirtualButtonShape.CIRCLE) {
            canvas.drawCircle(geom.cx, geom.cy, geom.radius, fillPaint)
            canvas.drawCircle(geom.cx, geom.cy, geom.radius, strokePaint)
        } else {
            val cr = if (spec.shape == VirtualButtonShape.PILL) geom.halfH else dp(10f)
            tmpRect.set(geom.cx - geom.halfW, geom.cy - geom.halfH, geom.cx + geom.halfW, geom.cy + geom.halfH)
            canvas.drawRoundRect(tmpRect, cr, cr, fillPaint)
            canvas.drawRoundRect(tmpRect, cr, cr, strokePaint)
        }

        val label = resolveDisplayLabel(spec).ifBlank { "?" }
        val targetSize = if (spec.shape == VirtualButtonShape.PILL) {
            (geom.halfH * 0.76f).coerceIn(dp(7f), dp(15f))
        } else {
            (geom.radius * (if (label.length > 2) 0.54f else 0.78f)).coerceIn(dp(7f), dp(18f))
        }
        textPaint.textSize = targetSize
        textPaint.color = Color.argb(
            if (isPressed) 255 else alphaInt.coerceAtLeast(170),
            255, 255, 255
        )
        textPaint.getFontMetrics(tmpFm)
        canvas.drawText(label, geom.cx, geom.cy - (tmpFm.ascent + tmpFm.descent) * 0.5f, textPaint)
    }
}

/**
 * Lightweight on-screen virtual mouse cursor overlay driven by physical or virtual analog sticks.
 */
class VirtualCursorOverlayView(context: Context) : View(context) {
    private var normX = 0.5f
    private var normY = 0.5f
    private var cursorVisible = false
    private val density = resources.displayMetrics.density

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = 0xF5FFFFFF.toInt()
    }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 2.0f * density
        strokeJoin = Paint.Join.ROUND
        color = 0xDD111827.toInt()
    }
    private val ringPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 1.6f * density
        color = 0xAA4FC3F7.toInt()
    }
    private val arrowPath = Path()

    init {
        isClickable = false
        isFocusable = false
        visibility = GONE
    }

    fun updateFromPackedParam(param: Int) {
        val ix = param and 0x3FFF
        val iy = (param ushr 14) and 0x3FFF
        val vis = ((param ushr 28) and 1) != 0
        normX = (ix / 16383f).coerceIn(0f, 1f)
        normY = (iy / 16383f).coerceIn(0f, 1f)
        cursorVisible = vis
        visibility = if (vis) VISIBLE else GONE
        if (vis) invalidate()
    }

    fun hide() {
        cursorVisible = false
        visibility = GONE
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (!cursorVisible || width <= 0 || height <= 0) return
        val x = normX * (width - 1)
        val y = normY * (height - 1)
        val s = 18f * density

        canvas.drawCircle(x, y, 7f * density, ringPaint)

        arrowPath.reset()
        arrowPath.moveTo(x, y)
        arrowPath.lineTo(x, y + s)
        arrowPath.lineTo(x + s * 0.30f, y + s * 0.72f)
        arrowPath.lineTo(x + s * 0.52f, y + s * 1.10f)
        arrowPath.lineTo(x + s * 0.68f, y + s * 1.02f)
        arrowPath.lineTo(x + s * 0.46f, y + s * 0.64f)
        arrowPath.lineTo(x + s * 0.80f, y + s * 0.62f)
        arrowPath.close()

        canvas.drawPath(arrowPath, fillPaint)
        canvas.drawPath(arrowPath, strokePaint)
    }
}
