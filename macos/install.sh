#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
if [[ $# -eq 0 ]]; then
  bash "$root/macos/build.sh"
  source_app="$root/build-macos-native.noindex/Build/Products/Release/AliceHub.app"
else
  source_app="$1"
fi
python3 "$root/macos/Scripts/install-app.py" "$source_app"
