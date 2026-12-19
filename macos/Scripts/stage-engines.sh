#!/bin/bash
set -euo pipefail
shopt -s nullglob
root=$(cd "$(dirname "$0")/../.." && pwd)
build_dir=${ALICEHUB_MAC_BUILD_DIR:-"$root/build-macos"}
built="$build_dir/AliceHub-engine-assets/Contents"
if [[ ! -x "$built/MacOS/xsystem4" || ! -x "$built/MacOS/xsystem35" || ! -x "$built/MacOS/system3" ]]; then
  echo 'error: Build the engines first with macos/build.sh (see macos/README.md).'
  exit 1
fi
expected_archs=${ARCHS:-${ALICEHUB_MAC_ARCH:-$(uname -m)}}
mkdir -p "$TARGET_BUILD_DIR/$EXECUTABLE_FOLDER_PATH" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH"
for engine in system3 xsystem35 xsystem4; do
  for expected_arch in $expected_archs; do
    if ! lipo "$built/MacOS/$engine" -verify_arch "$expected_arch" 2>/dev/null; then
      echo "error: Engine '$engine' does not contain required architecture '$expected_arch' (found: $(lipo -archs "$built/MacOS/$engine" 2>/dev/null || echo unknown)). Run ALICEHUB_MAC_ARCH=$expected_arch bash macos/build.sh --rebuild-engines." >&2
      exit 1
    fi
  done
  dest="$TARGET_BUILD_DIR/$EXECUTABLE_FOLDER_PATH/$engine"
  rm -f "$dest"
  cp "$built/MacOS/$engine" "$dest"
  strip -x "$dest"
  codesign --force --sign "${EXPANDED_CODE_SIGN_IDENTITY:--}" "$dest"
done
rm -rf "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/system3/fonts"
ditto "$built/Resources" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH"
for language in zh-Hans ja en; do
  if [[ -d "$root/ios/App/$language.lproj" ]]; then
    ditto "$root/ios/App/$language.lproj" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/$language.lproj"
  fi
done

# Reuse original high-resolution catalog artwork with upstream SwiftUI resource names,
# excluding Android-only QR codes and render test assets.
rm -rf "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi"
ditto "$root/project/app/src/main/res/drawable-nodpi" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi"
rm -f \
  "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi/telegram_qr.webp" \
  "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi/qq_group_qr.webp" \
  "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi/qq_group_qr.jpg" \
  "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi/discord_qr.webp" \
  "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi/render_test_scene.webp"
ditto "$root/macos/Resources" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH"

mkdir -p "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/licenses"
for license in "$built/Resources/support/"*.txt; do
  name=$(basename "$license" .txt)
  cp "$license" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/licenses/$name"
done
rm -rf \
  "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/support" \
  "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/artwork"
rm -f "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/fonts/mincho.ttf"

commit_epoch=$(git -C "$root" show -s --format=%ct HEAD 2>/dev/null || true)
if [[ "$commit_epoch" =~ ^[0-9]+$ && "$commit_epoch" -gt 0 ]]; then
  printf '%s\n' "$commit_epoch" > "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/commit-epoch.txt"
else
  rm -f "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/commit-epoch.txt"
fi
