package io.github.kichikuou.xsystem4

/** Compact engine-version label shown next to the status and translation capsules. */
internal fun GameEngine.versionBadgeLabel(): String = when (this) {
    GameEngine.SYSTEM4 -> "System 4"
    GameEngine.SYSTEM35 -> "System 3.5"
    GameEngine.SYSTEM13 -> "System 1-3"
}

/** Distinct engine capsule colors that never collide with status or translation tones: System 4 cyan, System 3.5 violet, System 1-3 rose-plum. */
internal fun GameEngine.versionBadgeTone(): UiKit.Tone = when (this) {
    GameEngine.SYSTEM4 -> UiKit.Tone.ENGINE_SYSTEM4
    GameEngine.SYSTEM35 -> UiKit.Tone.ENGINE_SYSTEM35
    GameEngine.SYSTEM13 -> UiKit.Tone.ENGINE_SYSTEM13
}
