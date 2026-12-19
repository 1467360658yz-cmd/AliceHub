package io.github.kichikuou.xsystem4

import android.app.AlertDialog
import android.content.Context
import android.widget.TextView

internal fun targetFpsPicker(
    context: Context,
    onSaved: (DeveloperConfig.Config) -> Unit
): AlertDialog.Builder {
    val config = DeveloperConfig.load(context)
    val choices = DeveloperConfig.TARGET_FPS_OPTIONS
    val labels = choices.map { context.getString(R.string.target_fps_value, it) }
    val selected = choices.indexOf(config.targetFps)
    val hint = TextView(context).apply {
        setText(R.string.target_fps_desc)
        setTextColor(context.getColor(R.color.ui_text_secondary))
        textSize = 13f
        val side = UiKit.dp(context, 24f).toInt()
        setPadding(side, UiKit.dp(context, 8f).toInt(), side, 0)
    }
    return AlertDialog.Builder(context)
        .setTitle(R.string.target_fps_title)
        .setView(hint)
        .setSingleChoiceItems(labels.toTypedArray(), selected) { dialog, which ->
            val saved = DeveloperConfig.update(context) { current ->
                current.copy(targetFps = choices[which])
            }
            onSaved(saved)
            if (saved.targetFps != config.targetFps) {
                GameRestartHint.showIfGameRunning(context)
            }
            dialog.dismiss()
        }
        .setNegativeButton(R.string.cancel, null)
}
