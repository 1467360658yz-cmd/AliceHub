#!/usr/bin/env bash
# Regenerates UI screenshots of every page, sub-page and dialog with sample data, offscreen.
#   tools/screenshots/make-screenshots.sh <alicehub-linux binary> <output dir>
# Sample data only: placeholder game folders (fake .ain / ALD / DAT, no game content), the
# Rance X full-unlock save pack shipped in the repo, a stub engine (stub_engine.py) that speaks the
# runtime / perf / translation protocols, and a local fake OpenAI-compatible server.
set -euo pipefail
BIN=$(readlink -f "$1"); OUT=$(readlink -m "$2")
HERE=$(cd "$(dirname "$0")" && pwd); REPO=$(cd "$HERE/../../.." && pwd)
WORK=$(mktemp -d /tmp/alicehub-shots-XXXXXX); ROOT="$WORK/root"; ENG="$WORK/engines"
mkdir -p "$OUT" "$ENG"
cleanup() { kill "$LLM" 2>/dev/null || true; pkill -f "$ENG/" 2>/dev/null || true; rm -rf "$WORK"; }
trap cleanup EXIT

game() { mkdir -p "$ROOT/$1/games/$2"; for f in "${@:3}"; do printf 'placeholder\n' > "$ROOT/$1/games/$2/$f"; done; }
game xsystem4 "Rance X" Rance10.ain Rance10.afa
game xsystem4 "Rance VI" Rance06.ain
game xsystem4 "Evenicle" Evenicle.ain
game xsystem4 "Sengoku Rance" Sengoku.ain
game xsystem4 "Daiteikoku" Daiteikoku.ain
game xsystem35 "Kichikuou Rance" xsystem35.gr GameSA.ALD
game xsystem35 "Toushin Toshi II" xsystem35.gr GameSA.ALD
game system3 "Alice no Yakata 3" ADISK.DAT ACG.DAT
mkdir -p "$ROOT/xsystem4/saves/Rance X"
unzip -qo "$REPO/project/app/src/main/res/raw/full_unlock_saves.zip" -d "$ROOT/xsystem4/saves/Rance X"
mkdir -p "$ROOT/fonts" "$ROOT/.online-v1/demo" "$ROOT/translation-cache/demo" "$ROOT/.cache"
cp /usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf "$ROOT/fonts/" 2>/dev/null || true
cp /usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc "$ROOT/fonts/" 2>/dev/null || true
head -c 3145728 /dev/zero > "$ROOT/.online-v1/demo/catalog.bin"; head -c 262144 /dev/zero > "$ROOT/translation-cache/demo/0001.txt"
echo '[]' > "$ROOT/desktop-downloads.json"
cat > "$ROOT/settings.json" <<'EOF'
{"Language":"zh","OnlineFeaturesEnabled":true,"OnboardingCompleted":true,"AutoCheckUpdates":false,
 "LinuxPerformanceOverlay":true,"LinuxPrivacyShortcut":"Ctrl+Alt+H","TargetFps":60,"AudioDriver":"pipewire",
 "FavoriteTitleKeys":["custom:xsystem4/Rance X"],
 "GameDisplayAudioOverrides":{"local:xsystem4:Rance X":{"TargetFps":120,"VsyncMode":"off"},"local:xsystem35:Kichikuou Rance":{"Renderer2D":"opengl","MidiMode":"soundfont","AudioDriver":"pulseaudio"}},
 "PerGameFonts":{"local:xsystem4:Rance X":"DroidSansFallbackFull.ttf"}}
EOF
cat > "$ROOT/translation.json" <<'EOF'
{"Endpoint":"http://127.0.0.1:18089/v1","Model":"demo-model","Target":"简体中文","TimeoutSeconds":20,"ContextTurns":3,
 "ShowOriginal":true,"Opacity":85,"Locked":false,"FontSize":22,
 "Games":{"local:xsystem4:Rance X":{"Mode":1,"Source":"ja","Target":"","Glossary":"ランス=兰斯\nシィル=希露","Instructions":"保留角色口癖"}}}
EOF
for e in system3 xsystem35 xsystem4; do ln -s "$HERE/stub_engine.py" "$ENG/$e"; done
python3 "$HERE/fake_llm.py" 18089 & LLM=$!

export QT_QPA_PLATFORM=offscreen ALICEHUB_NO_KEYRING=1 ALICEHUB_DATA_DIR="$ROOT" ALICEHUB_ENGINE_DIR="$ENG" \
       ALICEHUB_SKIP_AUDIO_PROBE=1 XDG_CONFIG_HOME="$WORK/config"
fail=0
shot() { # name delay size args...
    local name=$1 delay=$2 size=$3; shift 3
    if "$BIN" "$@" --size "$size" --screenshot-delay "$delay" --screenshot "$OUT/$name.png" >"$WORK/$name.log" 2>&1; then
        if grep -E 'alicehub[^ ]*\.qml:[0-9]+:[0-9]*:? *(TypeError|ReferenceError|.*is not a type|Cannot assign|Unable to assign)' "$WORK/$name.log"; then echo "QML error in $name"; fail=1; fi
        echo "ok $name"
    else echo "FAILED $name"; cat "$WORK/$name.log"; fail=1; fi
}
for p in library store downloads saves import developer help; do shot "$p" 2500 1280x800 --page "$p"; done
shot settings 2000 1280x3400 --page settings
shot game-detail-rance-x 2000 1280x2000 --game "xsystem4/Rance X"
shot game-detail-kichikuou 2000 1280x2000 --game "xsystem35/Kichikuou Rance"
shot runtime-rance-x 6000 1280x1500 --game "xsystem4/Rance X" --view runtime
shot runtime-rance-vi 5000 1280x1700 --game "xsystem4/Rance VI" --view runtime
shot runtime-kichikuou 5000 1280x1000 --game "xsystem35/Kichikuou Rance" --view runtime
shot mods-evenicle 6000 1280x800 --game "xsystem4/Evenicle" --view mods
shot mods-rance-x 6000 1280x800 --game "xsystem4/Rance X" --view mods
shot save-editor-rance-x 2500 1280x2200 --game "xsystem4/Rance X" --view saveeditor
shot input-global 2000 1280x1100 --page settings --view input
shot input-rance-x 2000 1280x1100 --game "xsystem4/Rance X" --view input
shot translation-global 2000 1280x1500 --page settings --view translation
shot translation-rance-x 2000 1280x1700 --game "xsystem4/Rance X" --view translation
shot dialog-onboarding 2000 1280x800 --view onboarding
shot dialog-migrate 2000 1280x800 --page settings --view migrate
shot dialog-cache 2000 1280x800 --page settings --view cache
shot dialog-terms 2000 1280x800 --page settings --view terms
shot dialog-diagnostics-export 2500 1280x800 --page developer --view export
shot dialog-delete-instance 2000 1280x800 --game "xsystem4/Daiteikoku" --view delete
exit $fail
