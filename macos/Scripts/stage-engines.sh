#!/bin/bash
set -euo pipefail
shopt -s nullglob
root=$(cd "$(dirname "$0")/../.." && pwd)
built="$root/build-macos/AliceHub-engine-assets/Contents"
if [[ ! -x "$built/MacOS/xsystem4" || ! -x "$built/MacOS/xsystem35" || ! -x "$built/MacOS/system3" ]]; then
  echo 'error: Build the engines first with macos/build.sh (see macos/README.md).'
  exit 1
fi
mkdir -p "$TARGET_BUILD_DIR/$EXECUTABLE_FOLDER_PATH" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH"
for engine in system3 xsystem35 xsystem4; do
  rm -f "$TARGET_BUILD_DIR/$EXECUTABLE_FOLDER_PATH/$engine"
  cp "$built/MacOS/$engine" "$TARGET_BUILD_DIR/$EXECUTABLE_FOLDER_PATH/$engine"
done
ditto "$built/Resources" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH"
for language in zh-Hans ja en; do
  if [[ -d "$root/ios/App/$language.lproj" ]]; then
    ditto "$root/ios/App/$language.lproj" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/$language.lproj"
  fi
done

# Reuse original high-resolution catalog artwork with upstream SwiftUI resource names.
ditto "$root/project/app/src/main/res/drawable-nodpi" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/drawable-nodpi"
ditto "$root/macos/Resources" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH"

cp "$root/project/app/src/main/res/raw/full_unlock_saves.zip" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/full_unlock_saves.zip"
mkdir -p "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/licenses"
for license in "$built/Resources/support/"*.txt; do
  name=$(basename "$license" .txt)
  cp "$license" "$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/licenses/$name"
done
