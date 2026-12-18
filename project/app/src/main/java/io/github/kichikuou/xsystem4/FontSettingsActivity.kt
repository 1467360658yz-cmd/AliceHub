package io.github.kichikuou.xsystem4

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.text.InputType
import android.text.format.Formatter
import android.view.LayoutInflater
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ListView
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.atomic.AtomicInteger
import kotlin.concurrent.thread

/**
 * Lets the player pick the font used by one game. The list shows the shared font
 * library ("<storage>/fonts") plus a "system default" entry; fonts can be imported
 * from the storage access framework and deleted with a long press.
 */
class FontSettingsActivity : ThemedActivity(), GameAccentHost {
    companion object {
        const val EXTRA_GAME_KEY = "EXTRA_FONT_GAME_KEY"
        const val EXTRA_GAME_ID = "EXTRA_FONT_GAME_ID"
        const val EXTRA_GAME_TITLE = "EXTRA_FONT_GAME_TITLE"
        private const val STATE_GAME_KEY = "STATE_FONT_GAME_KEY"
        private const val REQ_IMPORT_FONTS = 61
    }

    private data class FontEntry(
        val file: File?,
        val title: String,
        val meta: String,
        val inUse: Boolean
    )

    private data class FontFileMeta(
        val file: File,
        val length: Long,
        val lastModified: Long
    )

    private data class RefreshSnapshot(
        val selectedName: String?,
        val fonts: List<FontFileMeta>,
        val library: File,
        val fontId: String,
        val fontSizePct: Int,
        val letterSpacingPct: Int,
        val lineSpacingPct: Int,
        val overflowGuard: Boolean
    )

    private class FontAdapter(
        private val activity: Activity,
        private var entries: List<FontEntry>
    ) : BaseAdapter() {
        private class ViewHolder(
            val title: TextView,
            val chip1: TextView?,
            val meta: TextView
        )

        private val inflater: LayoutInflater = LayoutInflater.from(activity)
        var accentColor: Int? = null

        override fun getCount(): Int = entries.size
        override fun getItem(position: Int): FontEntry = entries[position]
        override fun getItemId(position: Int): Long = position.toLong()

        fun update(newEntries: List<FontEntry>) {
            entries = newEntries
            notifyDataSetChanged()
        }

        override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
            val view: View
            val holder: ViewHolder
            if (convertView != null && convertView.tag is ViewHolder) {
                view = convertView
                holder = view.tag as ViewHolder
            } else {
                view = inflater.inflate(R.layout.list_item_entry, parent, false)
                holder = ViewHolder(
                    title = view.findViewById(R.id.title),
                    chip1 = view.findViewById(R.id.chip1),
                    meta = view.findViewById(R.id.meta)
                )
                view.tag = holder
            }
            val entry = entries[position]
            holder.title.text = entry.title
            UiKit.bindChips(
                view,
                if (entry.inUse) {
                    listOf(UiKit.Chip(activity.getString(R.string.font_settings_in_use), UiKit.Tone.PRIMARY))
                } else {
                    emptyList()
                }
            )
            // Match the save manager: the "in use" chip takes the game's accent color
            // instead of the theme primary.
            val customAccent = accentColor
            if (entry.inUse && customAccent != null) {
                holder.chip1?.let { UiKit.styleAccentChip(it, customAccent) }
            }
            holder.meta.text = entry.meta
            return view
        }
    }

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val refreshGen = AtomicInteger(0)
    private var refreshJob: Job? = null
    private var skipInitialResumeRefresh = false
    private var gameKey: String? = null
    private var activeFontId: String = FontAdjustments.DEFAULT_FONT_ID
    private var activeFontSizePct: Int = GameModifierBridge.DEFAULT_FONT_SCALE_PCT
    private var activeLetterSpacingPct: Int = GameModifierBridge.DEFAULT_LETTER_SPACING_PCT
    private var activeLineSpacingPct: Int = FontAdjustments.DEFAULT_LINE_SPACING_PCT
    private var activeOverflowGuard: Boolean = true
    private var accentColor: Int? = null
    private lateinit var adapter: FontAdapter
    private lateinit var headerView: View
    private var entries: List<FontEntry> = emptyList()
    private var importInProgress = false
    private val dateFormat = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.getDefault())

    override fun activeGameAccentColor(): Int? = accentColor

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_font_settings)
        actionBar?.setDisplayHomeAsUpEnabled(true)

        val gameId = intent.getStringExtra(EXTRA_GAME_ID)?.takeIf { it.isNotBlank() }
        gameKey = intent.getStringExtra(EXTRA_GAME_KEY)?.takeIf { it.isNotBlank() }
            ?: savedInstanceState?.getString(STATE_GAME_KEY)
            ?: gameId?.let { GameCatalog.descriptorFor(this, it).defaultDirName }
        val gameTitle = intent.getStringExtra(EXTRA_GAME_TITLE)?.takeIf { it.isNotBlank() }
            ?: gameId?.let { GameCatalog.descriptorFor(this, it).title }
            ?: gameKey
        title = if (gameTitle.isNullOrBlank()) {
            getString(R.string.action_font_settings)
        } else {
            "$gameTitle · ${getString(R.string.action_font_settings)}"
        }
        accentColor = gameId?.let { GameCatalog.descriptorFor(this, it).accentColor }
            ?: gameKey?.let {
                UiKit.resolveGameAccentColor(context = this, gameId = null, dirName = it)
            }

        adapter = FontAdapter(this, emptyList())
        val listView = findViewById<ListView>(R.id.font_file_list)
        // The info card and its buttons scroll with the list as its header, matching
        // the save manager screen. The header is only attached to the view tree during
        // layout, so keep the inflated view and query it directly.
        val header = layoutInflater.inflate(R.layout.font_settings_header, listView, false)
        headerView = header
        listView.addHeaderView(header, null, false)
        listView.adapter = adapter

        listView.setOnItemClickListener { _, _, position, _ ->
            val index = position - listView.headerViewsCount
            if (!importInProgress && index in entries.indices) {
                applyFont(entries[index].file)
            }
        }
        listView.setOnItemLongClickListener { _, _, position, _ ->
            val index = position - listView.headerViewsCount
            val file = entries.getOrNull(index)?.file
            if (!importInProgress && file != null) {
                confirmDeleteFont(file)
                true
            } else {
                false
            }
        }
        header.findViewById<View>(R.id.btn_import_font).setOnClickListener { startImportFonts() }
        header.findViewById<View>(R.id.btn_reset_font).setOnClickListener { resetFontAdjustments() }
        header.findViewById<View>(R.id.btn_font_size).setOnClickListener { showPercentDialog(0) }
        header.findViewById<View>(R.id.btn_font_spacing).setOnClickListener { showPercentDialog(1) }
        header.findViewById<View>(R.id.btn_font_line_spacing).setOnClickListener { showPercentDialog(2) }
        applyAccent()
        setAdjustmentActionsEnabled(false)
        refreshList()
        skipInitialResumeRefresh = true
    }

    override fun onResume() {
        super.onResume()
        if (skipInitialResumeRefresh) {
            skipInitialResumeRefresh = false
        } else {
            refreshList()
        }
    }

    override fun onDestroy() {
        refreshJob?.cancel()
        scope.cancel()
        super.onDestroy()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putString(STATE_GAME_KEY, gameKey)
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        if (item.itemId == android.R.id.home) {
            finish()
            return true
        }
        return super.onOptionsItemSelected(item)
    }

    private fun refreshList() {
        val gen = refreshGen.incrementAndGet()
        val appCtx = applicationContext
        val currentGameKey = gameKey
        refreshJob?.cancel()
        refreshJob = scope.launch {
            val snapshot = withContext(Dispatchers.IO) {
                val sel = GameFontSettings.getSelectedFontName(appCtx, currentGameKey)
                val list = GameFontSettings.listFonts(appCtx).map { file ->
                    FontFileMeta(file = file, length = file.length(), lastModified = file.lastModified())
                }
                val root = GameFontSettings.fontsRoot(appCtx)
                val selectedFile = sel?.let { name ->
                    File(root, name).takeIf { it.isFile && GameFontSettings.isSupportedFontName(it.name) }
                }
                val fontId = selectedFile?.let { FontAdjustments.md5(appCtx, it) } ?: FontAdjustments.DEFAULT_FONT_ID
                RefreshSnapshot(
                    selectedName = sel,
                    fonts = list,
                    library = root,
                    fontId = fontId,
                    fontSizePct = FontAdjustments.effectiveFontSizePercentForFontId(appCtx, currentGameKey, fontId),
                    letterSpacingPct = FontAdjustments.effectiveLetterSpacingPercentForFontId(appCtx, currentGameKey, fontId),
                    lineSpacingPct = FontAdjustments.effectiveLineSpacingPercentForFontId(appCtx, currentGameKey, fontId),
                    overflowGuard = FontAdjustments.effectiveOverflowGuardForFontId(appCtx, currentGameKey, fontId)
                )
            }
            if (isFinishing || isDestroyed || refreshGen.get() != gen) return@launch
            activeFontId = snapshot.fontId
            activeFontSizePct = snapshot.fontSizePct
            activeLetterSpacingPct = snapshot.letterSpacingPct
            activeLineSpacingPct = snapshot.lineSpacingPct
            activeOverflowGuard = snapshot.overflowGuard
            val selectedName = snapshot.selectedName
            val fonts = snapshot.fonts
            val library = snapshot.library
            entries = buildList {
                add(
                    FontEntry(
                        file = null,
                        title = getString(R.string.font_settings_default),
                        meta = getString(R.string.font_settings_default_desc),
                        inUse = selectedName == null
                    )
                )
                for (meta in fonts) {
                    val file = meta.file
                    val size = Formatter.formatShortFileSize(this@FontSettingsActivity, meta.length)
                    add(
                        FontEntry(
                            file = file,
                            title = file.name,
                            meta = getString(
                                R.string.font_file_meta, size, dateFormat.format(Date(meta.lastModified))
                            ),
                            inUse = selectedName == file.name
                        )
                    )
                }
            }
            adapter.update(entries)
            headerView.findViewById<TextView>(R.id.font_current_summary).text = getString(
                R.string.font_settings_summary,
                selectedName ?: getString(R.string.font_settings_default),
                library.absolutePath
            )
            headerView.findViewById<Button>(R.id.btn_font_size)?.text = getString(
                R.string.font_settings_font_size_value,
                snapshot.fontSizePct
            )
            headerView.findViewById<Button>(R.id.btn_font_spacing)?.text = getString(
                R.string.font_settings_font_spacing_value,
                snapshot.letterSpacingPct
            )
            headerView.findViewById<Button>(R.id.btn_font_line_spacing)?.text = getString(
                R.string.font_settings_line_spacing_value,
                snapshot.lineSpacingPct
            )
            headerView.findViewById<Switch>(R.id.switch_overflow_guard)?.let { sw ->
                sw.setOnCheckedChangeListener(null)
                sw.isChecked = snapshot.overflowGuard
                sw.setOnCheckedChangeListener { _, checked ->
                    if (!isFinishing && !isDestroyed) {
                        val targetKey = gameKey
                        val targetFontId = activeFontId
                        val targetCtx = applicationContext
                        activeOverflowGuard = checked
                        scope.launch {
                            withContext(Dispatchers.IO) {
                                FontAdjustments.setOverflowGuardForFontId(
                                    targetCtx,
                                    targetKey,
                                    targetFontId,
                                    checked
                                )
                            }
                            if (!isFinishing && !isDestroyed) {
                                Toast.makeText(
                                    this@FontSettingsActivity,
                                    R.string.font_settings_saved_restart,
                                    Toast.LENGTH_SHORT
                                ).show()
                            }
                        }
                    }
                }
            }
            setActionsEnabled(!importInProgress)
        }
    }

    private fun applyFont(file: File?) {
        GameFontSettings.setSelectedFont(this, gameKey, file?.name)
        setAdjustmentActionsEnabled(false)
        refreshList()
        val message = if (file == null) {
            getString(R.string.font_settings_default_font_selected)
        } else {
            getString(R.string.font_settings_applied, file.name)
        }
        Toast.makeText(this, message, Toast.LENGTH_SHORT).show()
        if (isCurrentGameRunning()) {
            Toast.makeText(this, R.string.font_settings_restart_hint, Toast.LENGTH_LONG).show()
        }
    }

    private fun isCurrentGameRunning(): Boolean {
        val state = GameCatalog.getRunningGameState(this)
        if (!state.running) return false
        val key = gameKey ?: return true
        val runningRoot = state.root ?: return true
        val runningKey = GameFontSettings.gameKey(this, File(runningRoot)) ?: File(runningRoot).name
        return runningKey.equals(key, ignoreCase = true)
    }

    /**
     * Mirrors the save manager: the header card and its buttons take the game's accent
     * color so the screen matches the other per-game pages.
     */
    private fun applyAccent() {
        val accent = accentColor ?: return
        adapter.accentColor = accent
        headerView.findViewById<View>(R.id.font_header_card)?.background =
            UiKit.accentCard(this, accent, R.dimen.ui_radius_card, clickable = false)
        listOf(R.id.btn_import_font, R.id.btn_reset_font, R.id.btn_font_size, R.id.btn_font_spacing, R.id.btn_font_line_spacing).forEach { id ->
            headerView.findViewById<Button>(id)?.let { UiKit.styleTonalAccentButton(it, accent) }
        }
        headerView.findViewById<Switch>(R.id.switch_overflow_guard)?.let { UiKit.tintSwitch(it, accent) }
    }

    private fun startImportFonts() {
        if (importInProgress) return
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        try {
            startActivityForResult(intent, REQ_IMPORT_FONTS)
        } catch (_: Throwable) {
            Toast.makeText(
                this, getString(R.string.font_settings_import_failed, getString(R.string.font_import_unsupported)),
                Toast.LENGTH_LONG
            ).show()
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != REQ_IMPORT_FONTS || resultCode != RESULT_OK || data == null) return
        val uris = mutableListOf<Uri>()
        val clipData = data.clipData
        if (clipData != null) {
            for (index in 0 until clipData.itemCount) {
                clipData.getItemAt(index)?.uri?.let { uris.add(it) }
            }
        } else {
            data.data?.let { uris.add(it) }
        }
        if (uris.isNotEmpty()) {
            importFonts(uris)
        }
    }

    private fun importFonts(uris: List<Uri>) {
        if (importInProgress) return
        importInProgress = true
        setActionsEnabled(false)
        val appContext = applicationContext
        thread(name = "font-import") {
            val imported = mutableListOf<File>()
            var error: String? = null
            for (uri in uris) {
                try {
                    imported.add(GameFontSettings.importFont(appContext, uri))
                } catch (e: IllegalArgumentException) {
                    error = e.message ?: getString(R.string.font_import_unsupported)
                } catch (e: Throwable) {
                    error = e.message ?: e.javaClass.simpleName
                }
            }
            runOnUiThread {
                importInProgress = false
                if (isFinishing || isDestroyed) return@runOnUiThread
                if (imported.isNotEmpty()) {
                    val chosen = imported.last()
                    GameFontSettings.setSelectedFont(this, gameKey, chosen.name)
                    refreshList()
                    Toast.makeText(
                        this,
                        getString(R.string.font_settings_import_done, chosen.name),
                        Toast.LENGTH_SHORT
                    ).show()
                    if (isCurrentGameRunning()) {
                        Toast.makeText(this, R.string.font_settings_restart_hint, Toast.LENGTH_LONG).show()
                    }
                } else {
                    refreshList()
                }
                error?.let {
                    Toast.makeText(
                        this, getString(R.string.font_settings_import_failed, it), Toast.LENGTH_LONG
                    ).show()
                }
            }
        }
    }

    private fun confirmDeleteFont(file: File) {
        val dialog = AlertDialog.Builder(this)
            .setTitle(R.string.font_delete_title)
            .setMessage(getString(R.string.font_delete_message, file.name))
            .setPositiveButton(R.string.ok) { _, _ -> deleteFont(file) }
            .setNegativeButton(R.string.cancel, null)
            .show()
        HighRefreshRate.apply(dialog)
        accentColor?.let { UiKit.tintAlertDialog(dialog, it) }
    }

    private fun deleteFont(file: File) {
        val currentGameKey = gameKey
        val appCtx = applicationContext
        setActionsEnabled(false)
        scope.launch {
            val (deleted, wasSelected) = withContext(Dispatchers.IO) {
                val selectedBefore = GameFontSettings.getSelectedFontName(appCtx, currentGameKey) == file.name
                val ok = GameFontSettings.deleteFont(appCtx, file)
                ok to selectedBefore
            }
            if (isFinishing || isDestroyed) return@launch
            if (!deleted) {
                setActionsEnabled(!importInProgress)
                Toast.makeText(this@FontSettingsActivity, R.string.font_delete_failed, Toast.LENGTH_SHORT).show()
                return@launch
            }
            if (wasSelected) {
                GameFontSettings.setSelectedFont(this@FontSettingsActivity, currentGameKey, null)
                Toast.makeText(this@FontSettingsActivity, R.string.font_delete_in_use, Toast.LENGTH_SHORT).show()
                if (isCurrentGameRunning()) {
                    Toast.makeText(this@FontSettingsActivity, R.string.font_settings_restart_hint, Toast.LENGTH_LONG).show()
                }
            }
            refreshList()
        }
    }

    /** Resets the font size, letter spacing, line spacing and overflow guard of the font selected now. */
    private fun resetFontAdjustments() {
        val currentKey = gameKey
        val currentFontId = activeFontId
        val appCtx = applicationContext
        setAdjustmentActionsEnabled(false)
        scope.launch {
            withContext(Dispatchers.IO) {
                FontAdjustments.resetForFontId(appCtx, currentKey, currentFontId)
            }
            if (isFinishing || isDestroyed) return@launch
            refreshList()
            Toast.makeText(this@FontSettingsActivity, R.string.font_settings_reset_done, Toast.LENGTH_SHORT).show()
        }
    }

    private fun setAdjustmentActionsEnabled(enabled: Boolean) {
        headerView.findViewById<View>(R.id.btn_reset_font).isEnabled = enabled
        headerView.findViewById<View>(R.id.btn_font_size).isEnabled = enabled
        headerView.findViewById<View>(R.id.btn_font_spacing).isEnabled = enabled
        headerView.findViewById<View>(R.id.btn_font_line_spacing).isEnabled = enabled
        headerView.findViewById<View>(R.id.switch_overflow_guard)?.isEnabled = enabled
    }

    private fun setActionsEnabled(enabled: Boolean) {
        headerView.findViewById<View>(R.id.btn_import_font).isEnabled = enabled
        setAdjustmentActionsEnabled(enabled)
    }

    /**
     * Font size, letter spacing and line spacing are independent per-font percentages
     * on top of the engine defaults (100 = default).
     */
    private fun showPercentDialog(kind: Int) {
        // kind: 0 = font size, 1 = letter spacing, 2 = line spacing
        val fontId = activeFontId
        val min = when (kind) {
            0 -> GameModifierBridge.MIN_FONT_SCALE_PCT
            1 -> GameModifierBridge.MIN_LETTER_SPACING_PCT
            else -> FontAdjustments.MIN_LINE_SPACING_PCT
        }
        val max = when (kind) {
            0 -> GameModifierBridge.MAX_FONT_SCALE_PCT
            1 -> GameModifierBridge.MAX_LETTER_SPACING_PCT
            else -> FontAdjustments.MAX_LINE_SPACING_PCT
        }
        val current = when (kind) {
            0 -> activeFontSizePct
            1 -> activeLetterSpacingPct
            else -> activeLineSpacingPct
        }
        val titleRes = when (kind) {
            0 -> R.string.font_setting_size_title
            1 -> R.string.font_setting_spacing_title
            else -> R.string.font_setting_line_spacing_title
        }
        val hintRes = when (kind) {
            0 -> R.string.font_setting_size_hint
            1 -> R.string.font_setting_spacing_hint
            else -> R.string.font_setting_line_spacing_hint
        }
        val appliedRes = when (kind) {
            0 -> R.string.font_setting_size_applied
            1 -> R.string.font_setting_spacing_applied
            else -> R.string.font_setting_line_spacing_applied
        }
        val padding = UiKit.dpInt(this, 20)
        val input = EditText(this).apply {
            inputType = InputType.TYPE_CLASS_NUMBER
            setText(current.toString())
            setSelection(text.length)
        }
        val container = FrameLayout(this).apply {
            setPadding(
                padding, 0,
                padding, UiKit.dpInt(this@FontSettingsActivity, 4)
            )
            addView(
                input,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT
                )
            )
        }
        val dialog = AlertDialog.Builder(this)
            .setTitle(titleRes)
            .setMessage(getString(hintRes, min, max))
            .setView(container)
            .setNeutralButton(R.string.font_setting_reset_default, null)
            .setPositiveButton(R.string.ok, null)
            .setNegativeButton(R.string.cancel, null)
            .create()
        dialog.setOnShowListener {
            dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener {
                val targetKey = gameKey
                val appCtx = applicationContext
                dialog.dismiss()
                setAdjustmentActionsEnabled(false)
                scope.launch {
                    withContext(Dispatchers.IO) {
                        when (kind) {
                            0 -> FontAdjustments.clearFontSizePercentForFontId(appCtx, targetKey, fontId)
                            1 -> FontAdjustments.clearLetterSpacingPercentForFontId(appCtx, targetKey, fontId)
                            else -> FontAdjustments.clearLineSpacingPercentForFontId(appCtx, targetKey, fontId)
                        }
                    }
                    if (isFinishing || isDestroyed) return@launch
                    refreshList()
                    Toast.makeText(this@FontSettingsActivity, R.string.font_setting_reset_done, Toast.LENGTH_SHORT).show()
                }
            }
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
                val parsed = input.text.toString().trim().toIntOrNull()
                if (parsed == null) {
                    Toast.makeText(this, R.string.font_setting_invalid, Toast.LENGTH_SHORT).show()
                    return@setOnClickListener
                }
                val pct: Int = when (kind) {
                    0 -> GameModifierBridge.clampFontScale(parsed)
                    1 -> GameModifierBridge.clampLetterSpacing(parsed)
                    else -> FontAdjustments.clampLineSpacing(parsed)
                }
                val targetKey = gameKey
                val appCtx = applicationContext
                dialog.dismiss()
                setAdjustmentActionsEnabled(false)
                scope.launch {
                    withContext(Dispatchers.IO) {
                        when (kind) {
                            0 -> FontAdjustments.setFontSizePercentForFontId(appCtx, targetKey, fontId, pct)
                            1 -> FontAdjustments.setLetterSpacingPercentForFontId(appCtx, targetKey, fontId, pct)
                            else -> FontAdjustments.setLineSpacingPercentForFontId(appCtx, targetKey, fontId, pct)
                        }
                    }
                    if (isFinishing || isDestroyed) return@launch
                    refreshList()
                    Toast.makeText(this@FontSettingsActivity, getString(appliedRes, pct), Toast.LENGTH_SHORT).show()
                }
            }
        }
        dialog.show()
        // The dialog message has a large bottom padding; tighten it so the input field
        // sits right below the description instead of leaving a big empty gap.
        dialog.findViewById<TextView>(android.R.id.message)?.let { message ->
            message.setPadding(message.paddingLeft, message.paddingTop, message.paddingRight, 0)
        }
        HighRefreshRate.apply(dialog)
        accentColor?.let { UiKit.tintAlertDialog(dialog, it) }
    }
}
