package io.github.kichikuou.xsystem4

import android.Manifest
import android.animation.ValueAnimator
import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.transition.ChangeBounds
import android.transition.Fade
import android.transition.TransitionManager
import android.transition.TransitionSet
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.animation.DecelerateInterpolator
import android.widget.Button
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast

internal const val STORAGE_PERMISSION_REQUEST = 33

internal fun Activity.requestSharedStorageAccess(): Boolean {
    if (AppStorage.hasPermission(this)) return false
    if (Build.VERSION.SDK_INT < 30) {
        requestPermissions(arrayOf(Manifest.permission.READ_EXTERNAL_STORAGE, Manifest.permission.WRITE_EXTERNAL_STORAGE),
            STORAGE_PERMISSION_REQUEST)
        return true
    }
    return try {
        startActivityForResult(
            Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:$packageName")),
            STORAGE_PERMISSION_REQUEST
        )
        true
    } catch (_: ActivityNotFoundException) {
        Toast.makeText(this, R.string.public_storage_settings_unavailable, Toast.LENGTH_LONG).show()
        false
    }
}

internal fun Activity.createStorageOptions(
    publicSelected: Boolean,
    onSelection: (Boolean) -> Unit = {},
    onEditPublicDirectory: (() -> Unit)? = null
): View =
    (layoutInflater.inflate(R.layout.storage_options, null) as ViewGroup).apply {
        val group = findViewById<RadioGroup>(R.id.storage_options)
        val benefits = findViewById<View>(R.id.storage_public_benefits)
        val drawbacks = findViewById<View>(R.id.storage_private_drawbacks)
        val publicPath = findViewById<TextView>(R.id.storage_public_path)
        publicPath.text =
            getString(R.string.storage_path_directory, AppStorage.sharedStoragePath(this@createStorageOptions))
        findViewById<TextView>(R.id.storage_private_path).text =
            getString(
                R.string.storage_path_games_and_saves,
                AppStorage.privateGamesPath(this@createStorageOptions),
                AppStorage.privateSavesPath(this@createStorageOptions)
            )
        fun showDetails(usePublic: Boolean) {
            benefits.visibility = if (usePublic) View.VISIBLE else View.GONE
            drawbacks.visibility = if (usePublic) View.GONE else View.VISIBLE
            publicPath.isEnabled = usePublic && onEditPublicDirectory != null
            publicPath.alpha = if (publicPath.isEnabled) 1f else 0.45f
        }
        publicPath.setOnClickListener { onEditPublicDirectory?.invoke() }
        group.check(
            if (publicSelected) R.id.storage_option_public else R.id.storage_option_private
        )
        showDetails(publicSelected)
        group.setOnCheckedChangeListener { _, id ->
            val usePublic = id == R.id.storage_option_public
            if (ValueAnimator.areAnimatorsEnabled() && isLaidOut) {
                TransitionManager.beginDelayedTransition(
                    this,
                    TransitionSet().addTransition(ChangeBounds()).addTransition(Fade()).setDuration(250)
                )
            }
            showDetails(usePublic)
            onSelection(usePublic)
        }
    }

class OnboardingActivity : ThemedActivity() {
    private var page = 0
    private var publicSelected = true
    private var onlineEnabled = false
    private var awaitingPermission = false
    private var pendingPublicStorageDirectoryAfterPermission = false
    private val publicStorageDirectoryDialogs = mutableListOf<AlertDialog>()
    private var disclaimer: AlertDialog? = null
    private var welcomeAnimation: ValueAnimator? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (AppSettings.isOnboardingComplete(this)) {
            setResult(RESULT_OK)
            finish()
            return
        }
        actionBar?.hide()
        setContentView(R.layout.activity_onboarding)
        page = savedInstanceState?.getInt("page") ?: 0
        publicSelected = savedInstanceState?.getBoolean("public_selected") ?: true
        onlineEnabled = savedInstanceState?.getBoolean("online_enabled") ?: AppSettings.isOnlineInstallEnabled(this)
        awaitingPermission = savedInstanceState?.getBoolean("awaiting_permission") ?: false
        pendingPublicStorageDirectoryAfterPermission =
            savedInstanceState?.getBoolean("pending_directory_editor") ?: false
        showPage()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        outState.putInt("page", page)
        outState.putBoolean("public_selected", publicSelected)
        outState.putBoolean("online_enabled", onlineEnabled)
        outState.putBoolean("awaiting_permission", awaitingPermission)
        outState.putBoolean("pending_directory_editor", pendingPublicStorageDirectoryAfterPermission)
    }

    override fun onDestroy() {
        welcomeAnimation?.cancel()
        SharedStorageMigration.detach(this)
        for (dialog in publicStorageDirectoryDialogs) {
            if (dialog.isShowing) runCatching { dialog.dismiss() }
        }
        publicStorageDirectoryDialogs.clear()
        disclaimer?.dismiss()
        super.onDestroy()
    }

    @Deprecated("Deprecated in Java")
    @Suppress("DEPRECATION")
    override fun onBackPressed() {
        if (page == 0) super.onBackPressed()
        else if (!awaitingPermission) {
            page--
            showPage(backward = true)
        }
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == PublicStorageDirectoryUi.REQUEST_CODE && resultCode == RESULT_OK) {
            val uri = data?.data ?: return
            PublicStorageDirectoryUi.handlePickedTreeUri(
                activity = this,
                uri = uri,
                onTrackDialog = { publicStorageDirectoryDialogs.add(it) },
                onApplied = { if (!isFinishing && !isDestroyed) showPage() }
            )
            return
        }
        if (requestCode == STORAGE_PERMISSION_REQUEST && awaitingPermission) {
            handleStoragePermissionResult()
        }
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == STORAGE_PERMISSION_REQUEST && awaitingPermission) {
            handleStoragePermissionResult()
        }
    }

    override fun onResume() {
        super.onResume()
        if (awaitingPermission && AppStorage.hasPermission(this)) handleStoragePermissionResult()
    }

    private fun handleStoragePermissionResult() {
        if (!awaitingPermission) return
        if (!pendingPublicStorageDirectoryAfterPermission) {
            finishStorageSelection()
            return
        }
        pendingPublicStorageDirectoryAfterPermission = false
        awaitingPermission = false
        showPage()
        if (AppStorage.hasPermission(this)) showPublicStorageDirectoryOptions()
    }

    private fun editPublicStorageDirectory() {
        if (isFinishing || isDestroyed) return
        if (!AppStorage.hasPermission(this)) {
            pendingPublicStorageDirectoryAfterPermission = true
            awaitingPermission = true
            findViewById<Button>(R.id.onboarding_next)?.isEnabled = false
            if (!requestSharedStorageAccess()) {
                pendingPublicStorageDirectoryAfterPermission = false
                awaitingPermission = false
                findViewById<Button>(R.id.onboarding_next)?.isEnabled = true
            }
            return
        }
        showPublicStorageDirectoryOptions()
    }

    private fun showPublicStorageDirectoryOptions() {
        if (isFinishing || isDestroyed) return
        PublicStorageDirectoryUi.showOptions(
            activity = this,
            onTrackDialog = { publicStorageDirectoryDialogs.add(it) },
            onApplied = { if (!isFinishing && !isDestroyed) showPage() }
        )
    }

    private fun finishStorageSelection() {
        if (publicSelected &&
            LauncherActivity.showStorageMigration(this, onComplete = ::showOnlinePage)
        ) return
        ErrorReportKit.markExistingCrashesSeen(this)
        showOnlinePage()
    }

    private fun showOnlinePage() {
        awaitingPermission = false
        page = 2
        showPage()
    }

    private fun showPage(backward: Boolean = false) {
        welcomeAnimation?.cancel()
        welcomeAnimation = null
        val host = findViewById<FrameLayout>(R.id.onboarding_page)
        host.removeAllViews()
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(20), 0, dp(20))
        }
        host.addView(content, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
        findViewById<ScrollView>(R.id.onboarding_scroll).scrollTo(0, 0)
        findViewById<TextView>(R.id.onboarding_step).text = getString(R.string.onboarding_step, page + 1, 3)
        findViewById<ProgressBar>(R.id.onboarding_progress).setProgress(page + 1, true)
        findViewById<Button>(R.id.onboarding_back).apply {
            visibility = if (page == 0) View.INVISIBLE else View.VISIBLE
            isEnabled = !awaitingPermission
            @Suppress("DEPRECATION")
            setOnClickListener { onBackPressed() }
        }
        val next = findViewById<Button>(R.id.onboarding_next)
        next.isEnabled = !awaitingPermission
        when (page) {
            0 -> {
                showIntro(content)
                next.setText(R.string.onboarding_next)
                next.setOnClickListener { page = 1; showPage() }
            }
            1 -> {
                content.addPageIcon(R.drawable.ic_folder_open)
                content.addHeading(R.string.storage_location, R.string.onboarding_storage_intro)
                content.addView(createStorageOptions(
                    publicSelected,
                    onSelection = { publicSelected = it },
                    onEditPublicDirectory = { editPublicStorageDirectory() }
                ))
                next.setText(R.string.ok)
                next.setOnClickListener { confirmStorageSelection(next) }
            }
            else -> {
                showOnline(content)
                next.setText(R.string.onboarding_finish)
                next.setOnClickListener {
                    AppSettings.completeOnboarding(this, onlineEnabled)
                    setResult(RESULT_OK)
                    finish()
                }
            }
        }
        if (page != 0 && ValueAnimator.areAnimatorsEnabled()) {
            content.alpha = 0f
            content.translationX = dp(if (backward) -20 else 20).toFloat()
            content.animate().alpha(1f).translationX(0f).setDuration(220).start()
        }
    }

    private fun confirmStorageSelection(next: Button) {
        AppSettings.setPublicStorage(this, publicSelected)
        awaitingPermission = publicSelected
        next.isEnabled = !awaitingPermission
        if (!awaitingPermission || !requestSharedStorageAccess()) finishStorageSelection()
    }

    private fun showIntro(content: LinearLayout) {
        val icon = AliceHubLogoView(this).apply {
            importantForAccessibility = View.IMPORTANT_FOR_ACCESSIBILITY_NO
        }
        content.addView(icon, LinearLayout.LayoutParams(dp(170), dp(170)).apply {
            gravity = Gravity.CENTER_HORIZONTAL
            bottomMargin = dp(8)
        })
        val (title, subtitle) = content.addHeading(R.string.onboarding_welcome, R.string.onboarding_intro, center = true)
        val ease = DecelerateInterpolator()
        val textOffset = dp(16)
        fun reveal(view: View, time: Float, start: Float, end: Float) {
            val fraction = ease.getInterpolation(AliceHubLogoView.phase(time, start, end))
            view.alpha = fraction
            view.translationY = textOffset * (1f - fraction)
        }
        welcomeAnimation = icon.startIntroAnimation { time ->
            reveal(title, time, 1110f, 1510f)
            reveal(subtitle, time, 1300f, AliceHubLogoView.INTRO_DURATION_MS.toFloat())
        }
    }

    private fun LinearLayout.addPageIcon(drawable: Int) {
        val accent = UiKit.primaryColor(this@OnboardingActivity)
        val badge = ImageView(this@OnboardingActivity).apply {
            setImageResource(drawable)
            imageTintList = ColorStateList.valueOf(accent)
            importantForAccessibility = View.IMPORTANT_FOR_ACCESSIBILITY_NO
            background = GradientDrawable().apply {
                cornerRadius = dp(16).toFloat()
                setColor(withOpacity(accent, 32))
            }
            val inset = dp(11)
            setPadding(inset, inset, inset, inset)
        }
        addView(badge, LinearLayout.LayoutParams(dp(48), dp(48)).apply { bottomMargin = dp(14) })
    }

    private fun showOnline(content: LinearLayout) {
        content.addPageIcon(R.drawable.ic_cloud_download)
        content.addHeading(R.string.settings_online_install, R.string.onboarding_online_intro)
        val toggle = Switch(this).apply {
            setBackgroundResource(R.drawable.bg_card)
            setPadding(dp(16), dp(10), dp(16), dp(10))
            minHeight = dp(60)
            setText(R.string.settings_online_install)
            textSize = 16f
            isChecked = onlineEnabled
        }
        toggle.setOnCheckedChangeListener { _, enabled ->
            if (!enabled) {
                onlineEnabled = false
            } else if (!onlineEnabled) {
                toggle.isChecked = false
                disclaimer = AlertDialog.Builder(this)
                    .setTitle(R.string.online_disclaimer_title)
                    .setMessage(buildOnlineDisclaimerText())
                    .setNegativeButton(R.string.cancel, null)
                    .setPositiveButton(R.string.online_disclaimer_agree) { _, _ ->
                        onlineEnabled = true
                        toggle.isChecked = true
                    }
                    .show()
                    .applyOnlineDisclaimerTypography()
                    .also { HighRefreshRate.apply(it) }
            }
        }
        content.addView(toggle)
    }

    private fun LinearLayout.addHeading(title: Int, subtitle: Int, center: Boolean = false): Pair<TextView, TextView> {
        val heading = TextView(this@OnboardingActivity).apply {
            setText(title)
            setTextColor(getColor(R.color.ui_text_primary))
            typeface = android.graphics.Typeface.create("sans-serif-medium", 0)
            textSize = 28f
            if (Build.VERSION.SDK_INT >= 28) isAccessibilityHeading = true
            if (center) gravity = Gravity.CENTER
        }
        val description = TextView(this@OnboardingActivity).apply {
            setText(subtitle)
            setTextColor(getColor(R.color.ui_text_secondary))
            textSize = 16f
            if (center) gravity = Gravity.CENTER
            setPadding(0, dp(10), 0, dp(22))
        }
        addView(heading)
        addView(description)
        return heading to description
    }

    private fun withOpacity(color: Int, alpha: Int): Int =
        Color.argb(alpha, Color.red(color), Color.green(color), Color.blue(color))

    private fun dp(value: Int): Int = (value * resources.displayMetrics.density + if (value >= 0) 0.5f else -0.5f).toInt()
}
