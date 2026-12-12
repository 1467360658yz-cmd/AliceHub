package io.github.kichikuou.xsystem4

import android.app.AlertDialog
import android.content.Context
import android.widget.TextView

internal fun targetFpsPicker(
    context: Context,
    gameKey: String? = null,
    onSaved: (DeveloperConfig.Config) -> Unit
): AlertDialog.Builder {
    val config = DeveloperConfig.load(context)
    val choices = DeveloperConfig.TARGET_FPS_OPTIONS
    val labels = choices.map { context.getString(R.string.target_fps_value, it) }.toMutableList()
    val selected = if (gameKey == null) {
        choices.indexOf(config.targetFps)
    } else {
        labels.add(0, context.getString(R.string.target_fps_global, config.targetFps))
        config.gameTargetFps[gameKey]?.let { choices.indexOf(it) + 1 } ?: 0
    }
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
                when {
                    gameKey == null -> current.copy(targetFps = choices[which])
                    which == 0 -> current.copy(gameTargetFps = current.gameTargetFps - gameKey)
                    else -> current.copy(gameTargetFps = current.gameTargetFps + (gameKey to choices[which - 1]))
                }
            }
            onSaved(saved)
            dialog.dismiss()
        }
        .setNegativeButton(R.string.cancel, null)
}
