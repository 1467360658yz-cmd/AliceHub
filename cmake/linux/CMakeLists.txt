cmake_minimum_required(VERSION 3.18)

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

project(AliceHubLinux LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(FetchContent)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

# Dead-strip unused code from statically linked minimal dependencies.
add_compile_options(-ffunction-sections -fdata-sections)
add_link_options(-Wl,--gc-sections)

# Flag consumed by hub, xsystem4, xsystem35, and system3 subprojects.
set(ALICEHUB_LINUX ON CACHE BOOL "Build the AliceHub Steam Deck (SDL / gamepad AppImage) hub and bundled engines" FORCE)
set(XSYSTEM35_SDL_VERSION "2" CACHE STRING "SDL major version (2 or 3)" FORCE)
set(ENABLE_DEBUGGER OFF CACHE BOOL "Disable xsystem35 built-in debugger" FORCE)
set(CGLM_SHARED OFF CACHE BOOL "Build cglm as a static library" FORCE)
set(CGLM_STATIC ON CACHE BOOL "Build cglm as a static library" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build fetched third-party dependencies statically" FORCE)
option(ALICEHUB_BUILD_SDL_HUB "Build the Steam Deck SDL Hub launcher and its JPEG artwork" ON)

set(ALICEHUB_APP_VERSION "" CACHE STRING "AliceHub application version string")
if(NOT ALICEHUB_APP_VERSION)
  execute_process(
    COMMAND git describe --tags --always
    WORKING_DIRECTORY "${REPO_ROOT}"
    RESULT_VARIABLE _alicehub_git_rc
    OUTPUT_VARIABLE _alicehub_git_ver
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
  if(_alicehub_git_rc EQUAL 0 AND _alicehub_git_ver)
    set(ALICEHUB_APP_VERSION "${_alicehub_git_ver}" CACHE STRING "AliceHub application version string" FORCE)
  else()
    set(ALICEHUB_APP_VERSION "dev" CACHE STRING "AliceHub application version string" FORCE)
  endif()
endif()
message(STATUS "AliceHub Steam Deck version: ${ALICEHUB_APP_VERSION}")

# ---------------------------------------------------------------------------
# Minimal static third-party dependencies for a lean AppImage:
#   - libarchive (zip/7z/rar/rar5 with zlib + lzma + static bz2 + static zstd; no libxml2/icu/openssl)
#   - SDL2_mixer (wav + minimp3 + stb_vorbis + dr_flac; no fluidsynth/glib/mpg123/modplug)
#   - mbedTLS + HTTP/HTTPS-only libcurl (no openssl/gnutls/krb5/ldap/ssh/rtmp/idn2/psl)
# ---------------------------------------------------------------------------

# 1. Minimal static libarchive (matches Android/iOS tarball & minimal options,
#    preserving bzip2 and Zstd read support via static archives when available;
#    only needed by the SDL Hub binary, not by the three native engines)
if(ALICEHUB_BUILD_SDL_HUB)
set(ENABLE_LIBXML2 OFF CACHE BOOL "" FORCE)
set(ENABLE_OPENSSL OFF CACHE BOOL "" FORCE)
set(ENABLE_EXPAT OFF CACHE BOOL "" FORCE)
set(ENABLE_CNG OFF CACHE BOOL "" FORCE)
set(ENABLE_NETTLE OFF CACHE BOOL "" FORCE)
set(ENABLE_MBEDTLS OFF CACHE BOOL "" FORCE)
set(ENABLE_LIBB2 OFF CACHE BOOL "" FORCE)
find_library(_alicehub_bzip2_static NAMES libbz2.a)
if(_alicehub_bzip2_static)
  set(BZIP2_LIBRARY_RELEASE "${_alicehub_bzip2_static}" CACHE FILEPATH "" FORCE)
  set(BZIP2_LIBRARIES "${_alicehub_bzip2_static}" CACHE STRING "" FORCE)
endif()
set(ENABLE_BZip2 ON CACHE BOOL "" FORCE)
set(ENABLE_LZ4 OFF CACHE BOOL "" FORCE)
set(ENABLE_LZO OFF CACHE BOOL "" FORCE)
find_library(_alicehub_zstd_static NAMES libzstd.a)
if(_alicehub_zstd_static)
  set(ZSTD_LIBRARY "${_alicehub_zstd_static}" CACHE FILEPATH "" FORCE)
endif()
set(ENABLE_ZSTD ON CACHE BOOL "" FORCE)
set(ENABLE_PCREPOSIX OFF CACHE BOOL "" FORCE)
set(ENABLE_PCRE2POSIX OFF CACHE BOOL "" FORCE)
set(ENABLE_CAT OFF CACHE BOOL "" FORCE)
set(ENABLE_CPIO OFF CACHE BOOL "" FORCE)
set(ENABLE_TAR OFF CACHE BOOL "" FORCE)
set(ENABLE_UNZIP OFF CACHE BOOL "" FORCE)
set(ENABLE_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_ACL OFF CACHE BOOL "" FORCE)
set(ENABLE_XATTR OFF CACHE BOOL "" FORCE)
set(ENABLE_ICONV OFF CACHE BOOL "" FORCE)
set(ENABLE_ZLIB ON CACHE BOOL "" FORCE)
set(ENABLE_LZMA ON CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  alicehub_libarchive
  URL https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz
  URL_HASH SHA256=a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2
)
FetchContent_MakeAvailable(alicehub_libarchive)
set(ALICEHUB_LIBARCHIVE_LICENSE_FILE "${alicehub_libarchive_SOURCE_DIR}/COPYING" CACHE FILEPATH "" FORCE)
add_library(alicehub_libarchive_iface INTERFACE)
target_link_libraries(alicehub_libarchive_iface INTERFACE archive_static)
target_include_directories(alicehub_libarchive_iface INTERFACE "${alicehub_libarchive_SOURCE_DIR}/libarchive")
add_library(LibArchive::LibArchive ALIAS alicehub_libarchive_iface)
endif()

# 2. Portable shared SDL2 2.32 (dynamically dlopen()s host X11/Wayland/PipeWire/PulseAudio/ALSA
#    so AppDir never bundles conflicting host display/audio/systemd/dbus libraries)
#    + minimal static SDL2_mixer (WAV + minimp3 + stb_vorbis + dr_flac; MIDI handled by TinySoundFont)
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_LOADSO ON CACHE BOOL "" FORCE)
set(SDL_X11_SHARED ON CACHE BOOL "" FORCE)
set(SDL_WAYLAND_SHARED ON CACHE BOOL "" FORCE)
set(SDL_WAYLAND_LIBDECOR_SHARED ON CACHE BOOL "" FORCE)
set(SDL_PULSEAUDIO_SHARED ON CACHE BOOL "" FORCE)
set(SDL_PIPEWIRE_SHARED ON CACHE BOOL "" FORCE)
set(SDL_ALSA_SHARED ON CACHE BOOL "" FORCE)
set(SDL_KMSDRM_SHARED ON CACHE BOOL "" FORCE)
set(SDL_JACK OFF CACHE BOOL "" FORCE)
set(SDL_SNDIO OFF CACHE BOOL "" FORCE)
set(SDL_ARTS OFF CACHE BOOL "" FORCE)
set(SDL_ESD OFF CACHE BOOL "" FORCE)
set(SDL_NAS OFF CACHE BOOL "" FORCE)
set(SDL_FUSIONSOUND OFF CACHE BOOL "" FORCE)
set(SDL_DIRECTFB OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  alicehub_sdl2
  URL https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
  URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
)
FetchContent_MakeAvailable(alicehub_sdl2)
set(ALICEHUB_SDL2_LICENSE_FILE "${alicehub_sdl2_SOURCE_DIR}/LICENSE.txt" CACHE FILEPATH "" FORCE)
if(NOT TARGET SDL2::SDL2-static)
  add_library(alicehub_sdl2_static_shim INTERFACE)
  target_link_libraries(alicehub_sdl2_static_shim INTERFACE SDL2::SDL2)
  add_library(SDL2::SDL2-static ALIAS alicehub_sdl2_static_shim)
endif()

set(SDL2MIXER_VENDORED OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_DEPS_SHARED OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_SAMPLES OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_FLAC ON CACHE BOOL "" FORCE)
set(SDL2MIXER_FLAC_DRFLAC ON CACHE BOOL "" FORCE)
set(SDL2MIXER_FLAC_LIBFLAC OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_GME OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_MOD OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_MIDI OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_OPUS OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_WAVPACK OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_MP3 ON CACHE BOOL "" FORCE)
set(SDL2MIXER_MP3_MINIMP3 ON CACHE BOOL "" FORCE)
set(SDL2MIXER_MP3_MPG123 OFF CACHE BOOL "" FORCE)
set(SDL2MIXER_VORBIS "STB" CACHE STRING "" FORCE)
FetchContent_Declare(
  alicehub_sdl2_mixer
  URL https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.1/SDL2_mixer-2.8.1.tar.gz
  URL_HASH SHA1=b38a337de10b04c51053ca0d17b57c31f5dcdd96
)
FetchContent_MakeAvailable(alicehub_sdl2_mixer)
set(ALICEHUB_SDL2_MIXER_LICENSE_FILE "${alicehub_sdl2_mixer_SOURCE_DIR}/LICENSE.txt" CACHE FILEPATH "" FORCE)
set(ALICEHUB_MINIMP3_LICENSE_FILE "${alicehub_sdl2_mixer_SOURCE_DIR}/src/codecs/minimp3/LICENSE" CACHE FILEPATH "" FORCE)
set(ALICEHUB_DR_FLAC_LICENSE_FILE "${alicehub_sdl2_mixer_SOURCE_DIR}/src/codecs/dr_libs/LICENSE" CACHE FILEPATH "" FORCE)
# SDL2_mixer's static build transitively links SDL2::SDL2-static; swap it to
# shared SDL2::SDL2 so xsystem35 shares libSDL2-2.0.so.0 with the other binaries.
get_target_property(_sdl2_mixer_iface_libs SDL2_mixer INTERFACE_LINK_LIBRARIES)
if(_sdl2_mixer_iface_libs)
  string(REPLACE "SDL2::SDL2-static" "SDL2::SDL2" _sdl2_mixer_iface_libs "${_sdl2_mixer_iface_libs}")
  set_target_properties(SDL2_mixer PROPERTIES INTERFACE_LINK_LIBRARIES "${_sdl2_mixer_iface_libs}")
endif()
add_library(sdl_mixer INTERFACE)
target_link_libraries(sdl_mixer INTERFACE SDL2_mixer::SDL2_mixer-static)
target_include_directories(sdl_mixer INTERFACE "${alicehub_sdl2_mixer_SOURCE_DIR}/include")
# Provide a minimal pkg-config descriptor so xsystem35's pkg_check_modules(SDL2_mixer)
# succeeds even when system libsdl2-mixer-dev is not installed (xsystem35 links target `sdl_mixer`).
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/pkgconfig")
file(WRITE "${CMAKE_BINARY_DIR}/pkgconfig/SDL2_mixer.pc"
  "Name: SDL2_mixer\n"
  "Description: Minimal static SDL2_mixer for AliceHub Linux\n"
  "Version: 2.8.1\n"
  "Cflags: -I${alicehub_sdl2_mixer_SOURCE_DIR}/include\n")
if(DEFINED ENV{PKG_CONFIG_PATH} AND NOT "$ENV{PKG_CONFIG_PATH}" STREQUAL "")
  set(ENV{PKG_CONFIG_PATH} "${CMAKE_BINARY_DIR}/pkgconfig:$ENV{PKG_CONFIG_PATH}")
else()
  set(ENV{PKG_CONFIG_PATH} "${CMAKE_BINARY_DIR}/pkgconfig")
endif()

# 3. Minimal static mbedTLS + HTTPS-only static libcurl (only needed by the SDL Hub binary)
if(ALICEHUB_BUILD_SDL_HUB)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  alicehub_mbedtls
  URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.3/mbedtls-3.6.3.tar.bz2
  URL_HASH SHA256=64cd73842cdc05e101172f7b437c65e7312e476206e1dbfd644433d11bc56327
)
FetchContent_MakeAvailable(alicehub_mbedtls)
set(ALICEHUB_MBEDTLS_LICENSE_FILE "${alicehub_mbedtls_SOURCE_DIR}/LICENSE" CACHE FILEPATH "" FORCE)

set(MBEDTLS_INCLUDE_DIR "${alicehub_mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)

set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(CURL_ENABLE_EXPORT_TARGET OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_WEBSOCKETS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_NTLM ON CACHE BOOL "" FORCE)
set(CURL_USE_PKGCONFIG OFF CACHE BOOL "" FORCE)
set(HTTP_ONLY ON CACHE BOOL "" FORCE)
set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_GNUTLS OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
set(CURL_USE_GSSAPI OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
set(ENABLE_ARES OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAPS ON CACHE BOOL "" FORCE)
set(CURL_ZLIB ON CACHE BOOL "" FORCE)
set(CURL_CA_BUNDLE "/etc/ssl/certs/ca-certificates.crt" CACHE STRING "" FORCE)
set(CURL_CA_PATH "none" CACHE STRING "" FORCE)
FetchContent_Declare(
  alicehub_curl
  URL https://github.com/curl/curl/releases/download/curl-8_13_0/curl-8.13.0.tar.xz
  URL_HASH SHA256=4a093979a3c2d02de2fbc00549a32771007f2e78032c6faa5ecd2f7a9e152025
)
FetchContent_MakeAvailable(alicehub_curl)
set(ALICEHUB_CURL_LICENSE_FILE "${alicehub_curl_SOURCE_DIR}/COPYING" CACHE FILEPATH "" FORCE)
endif()

# Build AliceHub launcher (when enabled) and all 3 bundled AliceSoft engines.
set(CMAKE_BUILD_RPATH "$ORIGIN/../lib")
if(ALICEHUB_BUILD_SDL_HUB)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../switch/hub" hub)
endif()
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem4" xsystem4)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem35" xsystem35)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../system3" system3)

# Runtime-control mailbox and translation socket for the KDE desktop client
# (linux-desktop/). Inert unless the launcher sets ALICEHUB_RUNTIME_IPC_DIR or
# ALICEHUB_TRANSLATION_PIPE, so the AppImage hub is unaffected.
option(ALICEHUB_DESKTOP_POSIX_IPC "Build the POSIX runtime-control/translation IPC into the engines" ON)
if(ALICEHUB_DESKTOP_POSIX_IPC)
  find_package(Threads REQUIRED)
  foreach(engine xsystem4 xsystem35 system3)
    target_sources(${engine} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/game_modifier_posix.c")
    target_compile_definitions(${engine} PRIVATE ALICEHUB_DESKTOP_POSIX)
    target_link_libraries(${engine} PRIVATE Threads::Threads)
  endforeach()
  target_sources(system3 PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../windows/game_modifier_system3_bridge.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../xsystem35/src/cJSON.c")
  target_compile_definitions(xsystem4 PRIVATE ALICEHUB_MODIFIER_SYSTEM4)
  if(TARGET sys4)
    target_compile_definitions(sys4 PRIVATE ALICEHUB_DESKTOP_POSIX)
  endif()
  target_compile_definitions(xsystem35 PRIVATE ALICEHUB_MODIFIER_SYSTEM35)
  target_compile_definitions(system3 PRIVATE ALICEHUB_MODIFIER_SYSTEM3)
endif()

# Locate system3-sdl2 fetched source directory for bundled mda/.
FetchContent_GetProperties(system3_source SOURCE_DIR SYSTEM3_SOURCE_DIR)
if(NOT SYSTEM3_SOURCE_DIR)
  get_directory_property(SYSTEM3_SOURCE_DIR
    DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/../system3"
    DEFINITION system3_source_SOURCE_DIR)
endif()
if(NOT SYSTEM3_SOURCE_DIR OR NOT EXISTS "${SYSTEM3_SOURCE_DIR}/resources")
  message(FATAL_ERROR "Could not locate system3_source resources directory (got '${SYSTEM3_SOURCE_DIR}')")
endif()

# Generate catalog artwork using the shared Switch/Hub artwork packager (SDL Hub only).
set(ANDROID_MAIN_DIR "${REPO_ROOT}/project/app/src/main")
if(ALICEHUB_BUILD_SDL_HUB)
  set(ARTWORK_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/../switch/generate_artwork.py")
  set(ARTWORK_OUT_DIR "${CMAKE_BINARY_DIR}/generated-artwork")
  set(ARTWORK_STAMP "${ARTWORK_OUT_DIR}/artwork_index.inc")

  file(GLOB _artwork_icons CONFIGURE_DEPENDS
    "${ANDROID_MAIN_DIR}/res/drawable-nodpi/ic_game_*.webp"
    "${ANDROID_MAIN_DIR}/res/drawable-nodpi/ic_game_*.png")
  file(GLOB _artwork_strings CONFIGURE_DEPENDS "${ANDROID_MAIN_DIR}/res/values*/strings.xml")

  add_custom_command(
    OUTPUT "${ARTWORK_STAMP}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${ARTWORK_OUT_DIR}"
    COMMAND ${CMAKE_COMMAND} -E remove_directory "${ARTWORK_OUT_DIR}/artwork"
    COMMAND "${Python3_EXECUTABLE}" "${ARTWORK_SCRIPT}"
      "${ANDROID_MAIN_DIR}"
      "${ARTWORK_OUT_DIR}"
      "${ARTWORK_OUT_DIR}"
    DEPENDS
      "${ARTWORK_SCRIPT}"
      "${ANDROID_MAIN_DIR}/java/io/github/kichikuou/xsystem4/GameCatalog.kt"
      "${ANDROID_MAIN_DIR}/java/io/github/kichikuou/xsystem4/OnlineInstaller.kt"
      ${_artwork_icons}
      ${_artwork_strings}
    COMMENT "Generating AliceHub catalog artwork for Linux AppDir"
    VERBATIM)

  add_custom_target(alicehub_linux_artwork DEPENDS "${ARTWORK_STAMP}")
endif()

# Resolve and stage all open-source license texts matching support_ui.c (romfs:/support/*.txt).
include("${REPO_ROOT}/cmake/Licenses.cmake")
set(STAGED_SUPPORT_DIR "${CMAKE_BINARY_DIR}/staged-support")
file(REMOVE_RECURSE "${STAGED_SUPPORT_DIR}")
alicehub_stage_common_repo_licenses("${REPO_ROOT}" "${STAGED_SUPPORT_DIR}" _linux_common_licenses)

FetchContent_GetProperties(cglm SOURCE_DIR CGLM_SOURCE_DIR)
if(NOT CGLM_SOURCE_DIR)
  get_directory_property(CGLM_SOURCE_DIR
    DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/../../xsystem4"
    DEFINITION cglm_SOURCE_DIR)
endif()

set(_tp "${REPO_ROOT}/licenses/third_party")
set(_sys3_lic_dir "${CMAKE_BINARY_DIR}/system3/licenses")
set(_linux_fetched_licenses
  "system3-sdl2.txt|${_sys3_lic_dir}/system3-sdl2"
  "ymfm.txt|${_sys3_lic_dir}/ymfm"
  "SDL2_ttf.txt|${_sys3_lic_dir}/SDL2_ttf"
  "dr_mp3.txt|${_sys3_lic_dir}/dr_mp3"
  "stb_vorbis.txt|${_sys3_lic_dir}/stb_vorbis")
if(ALICEHUB_BUILD_SDL_HUB)
  list(APPEND _linux_fetched_licenses "mbedtls.txt|${ALICEHUB_MBEDTLS_LICENSE_FILE}")
endif()
foreach(_pair IN LISTS _linux_fetched_licenses)
  string(REPLACE "|" ";" _pair_parts "${_pair}")
  list(GET _pair_parts 0 _dst_name)
  list(GET _pair_parts 1 _src_path)
  if(NOT EXISTS "${_src_path}")
    message(FATAL_ERROR "Missing fetched license file for Linux AppDir: '${_src_path}'")
  endif()
  configure_file("${_src_path}" "${STAGED_SUPPORT_DIR}/${_dst_name}" COPYONLY)
endforeach()

foreach(_spec
    "SDL.txt|${_tp}/SDL.txt|${ALICEHUB_SDL2_LICENSE_FILE}|/usr/share/doc/libsdl2-2.0-0/copyright|/usr/share/doc/libsdl2-dev/copyright|/usr/share/licenses/sdl2/LICENSE*"
    "SDL2_mixer.txt|${_tp}/SDL2_mixer.txt|${ALICEHUB_SDL2_MIXER_LICENSE_FILE}"
    "minimp3.txt|${_tp}/minimp3.txt|${ALICEHUB_MINIMP3_LICENSE_FILE}"
    "dr_flac.txt|${_tp}/dr_flac.txt|${ALICEHUB_DR_FLAC_LICENSE_FILE}"
    "cglm.txt|${_tp}/cglm.txt|${CGLM_SOURCE_DIR}/LICENSE|/usr/share/doc/libcglm*/copyright|/usr/share/licenses/cglm/LICENSE*"
    "freetype.txt|${_tp}/freetype.txt|/usr/share/doc/libfreetype6/copyright|/usr/share/doc/libfreetype-dev/copyright|/usr/share/licenses/freetype2/LICENSE*"
    "libarchive.txt|${_tp}/libarchive.txt|${ALICEHUB_LIBARCHIVE_LICENSE_FILE}"
    "xz.txt|${_tp}/xz.txt|/usr/share/doc/liblzma5/copyright|/usr/share/doc/liblzma-dev/copyright|/usr/share/licenses/xz/COPYING*"
    "zlib.txt|${_tp}/zlib.txt|/usr/share/doc/zlib1g/copyright|/usr/share/doc/zlib1g-dev/copyright|/usr/share/licenses/zlib/LICENSE*"
    "bzip2.txt|${_tp}/bzip2.txt|/usr/share/doc/libbz2-1.0/copyright|/usr/share/doc/libbz2-dev/copyright|/usr/share/licenses/bzip2/LICENSE*"
    "zstd.txt|${_tp}/zstd.txt|/usr/share/doc/libzstd1/copyright|/usr/share/doc/libzstd-dev/copyright|/usr/share/licenses/zstd/LICENSE*"
    "curl.txt|${_tp}/curl.txt|${ALICEHUB_CURL_LICENSE_FILE}"
    "libffi.txt|${_tp}/libffi.txt|/usr/share/doc/libffi*/copyright|/usr/share/licenses/libffi/LICENSE*"
    "libjpeg-turbo.txt|${_tp}/libjpeg-turbo.txt|/usr/share/doc/libturbojpeg0/copyright|/usr/share/doc/libjpeg-turbo8/copyright|/usr/share/doc/libjpeg62-turbo/copyright|/usr/share/licenses/libjpeg-turbo/LICENSE*"
    "libogg.txt|${_tp}/libogg.txt|/usr/share/doc/libogg0/copyright|/usr/share/doc/libogg-dev/copyright|/usr/share/licenses/libogg/COPYING*"
    "libopus.txt|${_tp}/libopus.txt|/usr/share/doc/libopus0/copyright|/usr/share/doc/libopus-dev/copyright|/usr/share/licenses/opus/COPYING|/usr/share/licenses/libopus/COPYING"
    "libpng.txt|${_tp}/libpng.txt|/usr/share/doc/libpng16-*/copyright|/usr/share/doc/libpng-dev/copyright|/usr/share/licenses/libpng/LICENSE*"
    "libsndfile.txt|${_tp}/libsndfile.txt|/usr/share/doc/libsndfile1/copyright|/usr/share/doc/libsndfile1-dev/copyright|/usr/share/licenses/libsndfile/COPYING*"
    "libvorbis.txt|${_tp}/libvorbis.txt|/usr/share/doc/libvorbis0a/copyright|/usr/share/doc/libvorbis-dev/copyright|/usr/share/licenses/libvorbis/COPYING*"
    "libwebp.txt|${_tp}/libwebp.txt|/usr/share/doc/libwebp*/copyright|/usr/share/licenses/libwebp/COPYING*"
    "flac.txt|${_tp}/flac.txt|/usr/share/doc/libflac*/copyright|/usr/share/licenses/flac/COPYING*"
    "brotli.txt|${_tp}/brotli.txt|/usr/share/doc/libbrotli*/copyright|/usr/share/licenses/brotli/LICENSE*")
  string(REPLACE "|" ";" _parts "${_spec}")
  list(GET _parts 0 _dst_name)
  list(GET _parts 1 _fallback)
  list(SUBLIST _parts 2 -1 _candidates)
  alicehub_resolve_license(_resolved "${_fallback}" ${_candidates})
  configure_file("${_resolved}" "${STAGED_SUPPORT_DIR}/${_dst_name}" COPYONLY)
endforeach()

# Stage complete Linux AppDir layout.
set(APPDIR "${CMAKE_BINARY_DIR}/AppDir")
set(APPDIR_BIN "${APPDIR}/usr/bin")
set(APPDIR_LIB "${APPDIR}/usr/lib")
set(APPDIR_SHARE "${APPDIR}/usr/share/alicehub")
set(DESKTOP_SRC "${CMAKE_CURRENT_LIST_DIR}/alicehub-steamdeck.desktop")
set(ICON_SRC "${ANDROID_MAIN_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
set(ICON_ROUND_SRC "${ANDROID_MAIN_DIR}/res/mipmap-xxxhdpi/ic_launcher_round.png")

set(_appdir_commands
  COMMAND ${CMAKE_COMMAND} -E make_directory
    "${APPDIR_BIN}"
    "${APPDIR_LIB}"
    "${APPDIR_SHARE}/fonts"
    "${APPDIR_SHARE}/soundfonts"
    "${APPDIR_SHARE}/support"
    "${APPDIR_SHARE}/xsystem4/shaders"
    "${APPDIR_SHARE}/system3/mda"
    "${APPDIR_SHARE}/system3/fonts"

  # Executables & bundled portable SDL2 shared library
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:xsystem4>" "${APPDIR_BIN}/xsystem4"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:xsystem35>" "${APPDIR_BIN}/xsystem35"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:system3>" "${APPDIR_BIN}/system3"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL2>" "${APPDIR_LIB}/$<TARGET_SONAME_FILE_NAME:SDL2>"

  # Fonts (xsystem4 + xsystem35 + shared system3 MTLc3m.ttf; mincho.ttf omitted because launchers fall back to HanaMinA.ttf)
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/VL-Gothic-Regular.ttf" "${APPDIR_SHARE}/fonts/VL-Gothic-Regular.ttf"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/VL-Gothic-Regular.license" "${APPDIR_SHARE}/fonts/VL-Gothic-Regular.license"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/HanaMinA.ttf" "${APPDIR_SHARE}/fonts/HanaMinA.ttf"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/HanaMinA.license" "${APPDIR_SHARE}/fonts/HanaMinA.license"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/fonts/MTLc3m.ttf" "${APPDIR_SHARE}/fonts/MTLc3m.ttf"
  COMMAND ${CMAKE_COMMAND} -E rm -f "${APPDIR_SHARE}/fonts/mincho.ttf"

  # MIDI SoundFont (xsystem35)
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/soundfonts/TimGM6mb.sf2" "${APPDIR_SHARE}/soundfonts/TimGM6mb.sf2"

  # Open-source license texts (matching Switch romfs:/support/*.txt)
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/support"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${STAGED_SUPPORT_DIR}" "${APPDIR_SHARE}/support"

  # Engine runtime assets (xsystem4 shaders, system3 mda + deduplicated font symlink)
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/xsystem4/shaders"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${REPO_ROOT}/xsystem4/shaders" "${APPDIR_SHARE}/xsystem4/shaders"
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/system3/mda"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${SYSTEM3_SOURCE_DIR}/resources/mda" "${APPDIR_SHARE}/system3/mda"
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/system3/fonts"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${APPDIR_SHARE}/system3/fonts"
  COMMAND ${CMAKE_COMMAND} -E create_symlink "../../fonts/MTLc3m.ttf" "${APPDIR_SHARE}/system3/fonts/MTLc3m.ttf"
)
set(_appdir_depends
  xsystem4
  xsystem35
  system3
  SDL2
)
if(ALICEHUB_BUILD_SDL_HUB)
  list(APPEND _appdir_commands
    COMMAND ${CMAKE_COMMAND} -E make_directory
      "${APPDIR}/usr/share/applications"
      "${APPDIR}/usr/share/icons/hicolor/256x256/apps"
      "${APPDIR_SHARE}/artwork"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:AliceHub>" "${APPDIR_BIN}/AliceHub"
    # Desktop entry & freedesktop app icons
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DESKTOP_SRC}" "${APPDIR}/usr/share/applications/alicehub-steamdeck.desktop"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DESKTOP_SRC}" "${APPDIR}/alicehub-steamdeck.desktop"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ICON_SRC}" "${APPDIR}/usr/share/icons/hicolor/256x256/apps/alicehub.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ICON_SRC}" "${APPDIR}/alicehub.png"
    # Shared AliceHub UI icon & catalog artwork
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ICON_ROUND_SRC}" "${APPDIR_SHARE}/alicehub.png"
    COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/artwork"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${ARTWORK_OUT_DIR}/artwork" "${APPDIR_SHARE}/artwork"
  )
  list(APPEND _appdir_depends
    AliceHub
    alicehub_linux_artwork
    "${DESKTOP_SRC}"
    "${ICON_SRC}"
    "${ICON_ROUND_SRC}"
  )
else()
  list(APPEND _appdir_commands
    COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/artwork"
    COMMAND ${CMAKE_COMMAND} -E rm -f "${APPDIR_BIN}/AliceHub" "${APPDIR_SHARE}/alicehub.png"
  )
endif()

add_custom_target(appdir ALL
  ${_appdir_commands}
  DEPENDS ${_appdir_depends}
  COMMENT "Staging AliceHub Linux AppDir at ${APPDIR}"
  VERBATIM)
