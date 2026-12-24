#!/bin/sh
set -eu

build_dir=${1:?build directory required}
dest_dir=${2:?destination directory required}
platform=${3:-}
source_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

if [ -z "$platform" ]; then
  case "$build_dir:$dest_dir" in
    *iphone*|*/ios/*) platform=ios ;;
    *) platform=android ;;
  esac
fi

rm -rf "$dest_dir"
mkdir -p "$dest_dir"

# Core application & bundled game engines
cp "$source_dir/LICENSE" "$dest_dir/AliceHub"
cp "$source_dir/xsystem4/COPYING" "$dest_dir/xsystem4"
cp "$source_dir/xsystem4/subprojects/libsys4/COPYING" "$dest_dir/libsys4"
cp "$source_dir/xsystem35/COPYING" "$dest_dir/xsystem35"
cp "$build_dir"/stage/share/system3/licenses/* "$dest_dir/"

# External native dependencies built from source
cp "$build_dir/libogg-prefix/src/libogg/COPYING" "$dest_dir/libogg"
cp "$build_dir/libvorbis-prefix/src/libvorbis/COPYING" "$dest_dir/libvorbis"
cp "$build_dir/libopus-prefix/src/libopus/COPYING" "$dest_dir/libopus"
cp "$build_dir/libjpeg-turbo-prefix/src/libjpeg-turbo/LICENSE.md" "$dest_dir/libjpeg-turbo"
cp "$build_dir/libwebp-prefix/src/libwebp/COPYING" "$dest_dir/libwebp"
cp "$build_dir/libpng-prefix/src/libpng/LICENSE" "$dest_dir/libpng"
cp "$build_dir/libffi-prefix/src/libffi/LICENSE" "$dest_dir/libffi"
cp "$build_dir/libsndfile-prefix/src/libsndfile/COPYING" "$dest_dir/libsndfile"
cp "$build_dir/libdeflate-prefix/src/libdeflate/COPYING" "$dest_dir/libdeflate"
if [ -f "$build_dir/xz-prefix/src/xz/COPYING.0BSD" ]; then
  {
    cat "$build_dir/xz-prefix/src/xz/COPYING"
    printf '\n========================================================================\n\n'
    cat "$build_dir/xz-prefix/src/xz/COPYING.0BSD"
  } > "$dest_dir/xz"
else
  cp "$build_dir/xz-prefix/src/xz/COPYING" "$dest_dir/xz"
fi
cp "$build_dir/libarchive-prefix/src/libarchive/COPYING" "$dest_dir/libarchive"
if [ -f "$build_dir/mbedtls-prefix/src/mbedtls/LICENSE" ]; then
  cp "$build_dir/mbedtls-prefix/src/mbedtls/LICENSE" "$dest_dir/mbedtls"
fi
cp "$source_dir/licenses/third_party/libsmb2.txt" "$dest_dir/libsmb2"
cp "$source_dir/licenses/third_party/libnfs.txt" "$dest_dir/libnfs"
cp "$source_dir/licenses/third_party/libssh2.txt" "$dest_dir/libssh2"

xsystem4_deps_dir=$build_dir/xsystem4-prefix/src/xsystem4-build/_deps
cp "$xsystem4_deps_dir/cglm-src/LICENSE" "$dest_dir/cglm"
if [ -f "$build_dir/SDL2-prefix/src/SDL2/LICENSE.txt" ]; then
  cp "$build_dir/SDL2-prefix/src/SDL2/LICENSE.txt" "$dest_dir/SDL"
elif [ -f "$xsystem4_deps_dir/sdl-src/LICENSE.txt" ]; then
  cp "$xsystem4_deps_dir/sdl-src/LICENSE.txt" "$dest_dir/SDL"
else
  cp "$source_dir/licenses/third_party/SDL.txt" "$dest_dir/SDL"
fi
if [ -f "$build_dir/SDL2_mixer-prefix/src/SDL2_mixer/LICENSE.txt" ]; then
  cp "$build_dir/SDL2_mixer-prefix/src/SDL2_mixer/LICENSE.txt" "$dest_dir/SDL2_mixer"
else
  cp "$source_dir/licenses/third_party/SDL2_mixer.txt" "$dest_dir/SDL2_mixer"
fi
if [ -f "$build_dir/SDL2_mixer-prefix/src/SDL2_mixer/src/codecs/minimp3/LICENSE" ]; then
  cp "$build_dir/SDL2_mixer-prefix/src/SDL2_mixer/src/codecs/minimp3/LICENSE" "$dest_dir/minimp3"
else
  cp "$source_dir/licenses/third_party/minimp3.txt" "$dest_dir/minimp3"
fi
if [ -f "$xsystem4_deps_dir/freetype-src/docs/GPLv2.TXT" ]; then
  cp "$xsystem4_deps_dir/freetype-src/docs/GPLv2.TXT" "$dest_dir/freetype"
elif [ -f "$build_dir/freetype-prefix/src/freetype/docs/GPLv2.TXT" ]; then
  cp "$build_dir/freetype-prefix/src/freetype/docs/GPLv2.TXT" "$dest_dir/freetype"
elif [ -f "$xsystem4_deps_dir/freetype-src/docs/FTL.TXT" ]; then
  cp "$xsystem4_deps_dir/freetype-src/docs/FTL.TXT" "$dest_dir/freetype"
elif [ -f "$build_dir/freetype-prefix/src/freetype/docs/FTL.TXT" ]; then
  cp "$build_dir/freetype-prefix/src/freetype/docs/FTL.TXT" "$dest_dir/freetype"
else
  cp "$source_dir/licenses/third_party/freetype.txt" "$dest_dir/freetype"
fi
cp "$source_dir/licenses/third_party/zlib.txt" "$dest_dir/zlib"

# In-tree vendored components
cp "$source_dir/licenses/vendored/cJSON.txt" "$dest_dir/cJSON"
cp "$source_dir/licenses/vendored/pl_mpeg.txt" "$dest_dir/pl_mpeg"
cp "$source_dir/licenses/vendored/sts_mixer.txt" "$dest_dir/sts_mixer"
cp "$source_dir/licenses/vendored/kvec.txt" "$dest_dir/kvec"
cp "$source_dir/licenses/vendored/GARbro.txt" "$dest_dir/GARbro"
cp "$source_dir/licenses/vendored/MT19937.txt" "$dest_dir/MT19937"
cp "$source_dir/licenses/vendored/base64.txt" "$dest_dir/base64"
cp "$source_dir/licenses/vendored/bsd-queue.txt" "$dest_dir/bsd-queue"
cp "$source_dir/xsystem35/licenses/nanojpeg.txt" "$dest_dir/nanojpeg"
cp "$source_dir/xsystem35/licenses/microui.txt" "$dest_dir/microui"

# Bundled fonts
cp "$source_dir/xsystem4/fonts/VL-Gothic-Regular.license" "$dest_dir/VL-Gothic-Regular"
cp "$source_dir/xsystem4/fonts/HanaMinA.license" "$dest_dir/HanaMinA"
cp "$source_dir/xsystem35/licenses/MTLc3m.txt" "$dest_dir/MTLc3m"
cp "$source_dir/xsystem35/licenses/mincho.txt" "$dest_dir/mincho"

# Platform-specific components
case "$platform" in
  android)
    cp "$build_dir/ffmpeg-prefix/src/ffmpeg/COPYING.LGPLv2.1" "$dest_dir/FFmpeg"
    cp "$source_dir/licenses/third_party/kotlin.txt" "$dest_dir/kotlin"
    cp "$source_dir/licenses/third_party/commonmark.txt" "$dest_dir/commonmark"
    ;;
  ios)
    cp "$source_dir/xsystem35/vendor/tinysoundfont/LICENSE" "$dest_dir/TinySoundFont"
    {
      cat "$source_dir/xsystem35/soundfonts/README.md"
      printf '\n========================================================================\n\n'
      cat "$source_dir/xsystem35/soundfonts/COPYING"
    } > "$dest_dir/TimGM6mb"
    ;;
  *)
    echo "Unknown platform: $platform (expected android or ios)" >&2
    exit 2
    ;;
esac
