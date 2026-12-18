package io.github.kichikuou.xsystem4

/** Compact engine-version label shown next to the status and translation capsules. */
internal fun GameEngine.versionBadgeLabel(): String = when (this) {
    GameEngine.SYSTEM4 -> "System 4"
    GameEngine.SYSTEM35 -> "System 3.5"
    GameEngine.SYSTEM13 -> "System 1-3"
}

/** Distinct capsule colors: System 4 blue, System 3.5 green, System 1-3 orange. */
internal fun GameEngine.versionBadgeTone(): UiKit.Tone = when (this) {
    GameEngine.SYSTEM4 -> UiKit.Tone.INFO
    GameEngine.SYSTEM35 -> UiKit.Tone.SUCCESS
    GameEngine.SYSTEM13 -> UiKit.Tone.WARNING
}
