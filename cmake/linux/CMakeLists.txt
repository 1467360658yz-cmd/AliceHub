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
set(ALICEHUB_LINUX ON CACHE BOOL "Build AliceHub and bundled engines for Linux desktop" FORCE)
set(XSYSTEM35_SDL_VERSION "2" CACHE STRING "SDL major version (2 or 3)" FORCE)
set(ENABLE_DEBUGGER OFF CACHE BOOL "Disable xsystem35 built-in debugger" FORCE)
set(CGLM_SHARED OFF CACHE BOOL "Build cglm as a static library" FORCE)
set(CGLM_STATIC ON CACHE BOOL "Build cglm as a static library" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build fetched third-party dependencies statically" FORCE)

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
message(STATUS "AliceHub Linux version: ${ALICEHUB_APP_VERSION}")

# ---------------------------------------------------------------------------
# Minimal static third-party dependencies for a lean AppImage:
#   - libarchive (zip/7z/rar/rar5 with zlib + lzma + static bz2 + static zstd; no libxml2/icu/openssl)
#   - SDL2_mixer (wav + minimp3 + stb_vorbis + dr_flac; no fluidsynth/glib/mpg123/modplug)
#   - mbedTLS + HTTP/HTTPS-only libcurl (no openssl/gnutls/krb5/ldap/ssh/rtmp/idn2/psl)
# ---------------------------------------------------------------------------

# 1. Minimal static libarchive (matches Android/iOS tarball & minimal options,
#    preserving bzip2 and Zstd read support via static archives when available)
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
add_library(alicehub_libarchive_iface INTERFACE)
target_link_libraries(alicehub_libarchive_iface INTERFACE archive_static)
target_include_directories(alicehub_libarchive_iface INTERFACE "${alicehub_libarchive_SOURCE_DIR}/libarchive")
add_library(LibArchive::LibArchive ALIAS alicehub_libarchive_iface)

# 2. Minimal static SDL2_mixer (WAV + minimp3 + stb_vorbis + dr_flac; MIDI handled by TinySoundFont)
find_package(SDL2 REQUIRED)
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

# 3. Minimal static mbedTLS + HTTPS-only static libcurl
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

# Build AliceHub launcher and all 3 bundled AliceSoft engines.
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../switch/hub" hub)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem4" xsystem4)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem35" xsystem35)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../system3" system3)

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

# Generate catalog artwork using the shared Switch/Hub artwork packager.
set(ANDROID_MAIN_DIR "${REPO_ROOT}/project/app/src/main")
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

# Resolve third-party license texts matching Switch romfs:/support/*.txt.
function(alicehub_linux_find_license out_var fallback_name fallback_text)
  foreach(candidate IN LISTS ARGN)
    if(candidate AND EXISTS "${candidate}" AND NOT IS_DIRECTORY "${candidate}")
      set(${out_var} "${candidate}" PARENT_SCOPE)
      return()
    endif()
  endforeach()
  set(_fallback_path "${CMAKE_BINARY_DIR}/generated-licenses/${fallback_name}")
  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated-licenses")
  file(WRITE "${_fallback_path}" "${fallback_text}\n")
  set(${out_var} "${_fallback_path}" PARENT_SCOPE)
endfunction()

alicehub_linux_find_license(LIBOPUS_LICENSE_FILE "libopus.txt"
  "Opus / libopus is licensed under the 3-clause BSD License (https://opus-codec.org/license/)."
  "/usr/share/doc/libopus0/copyright"
  "/usr/share/doc/libopus-dev/copyright"
  "/usr/share/licenses/opus/COPYING"
  "/usr/share/licenses/libopus/COPYING")

alicehub_linux_find_license(MBEDTLS_LICENSE_FILE "mbedtls.txt"
  "Mbed TLS is dual-licensed under the Apache-2.0 or GPL-2.0-or-later License (https://github.com/Mbed-TLS/mbedtls)."
  "${ALICEHUB_MBEDTLS_LICENSE_FILE}")

# Stage complete Linux AppDir layout.
set(APPDIR "${CMAKE_BINARY_DIR}/AppDir")
set(APPDIR_BIN "${APPDIR}/usr/bin")
set(APPDIR_SHARE "${APPDIR}/usr/share/alicehub")
set(DESKTOP_SRC "${CMAKE_CURRENT_LIST_DIR}/alicehub.desktop")
set(ICON_SRC "${ANDROID_MAIN_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
set(ICON_ROUND_SRC "${ANDROID_MAIN_DIR}/res/mipmap-xxxhdpi/ic_launcher_round.png")
set(UNLOCK_ZIP "${ANDROID_MAIN_DIR}/res/raw/full_unlock_saves.zip")

add_custom_target(appdir ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory
    "${APPDIR_BIN}"
    "${APPDIR}/usr/share/applications"
    "${APPDIR}/usr/share/icons/hicolor/256x256/apps"
    "${APPDIR_SHARE}/artwork"
    "${APPDIR_SHARE}/fonts"
    "${APPDIR_SHARE}/soundfonts"
    "${APPDIR_SHARE}/save-unlock"
    "${APPDIR_SHARE}/support"
    "${APPDIR_SHARE}/xsystem4/shaders"
    "${APPDIR_SHARE}/system3/mda"
    "${APPDIR_SHARE}/system3/fonts"

  # Executables
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:AliceHub>" "${APPDIR_BIN}/AliceHub"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:xsystem4>" "${APPDIR_BIN}/xsystem4"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:xsystem35>" "${APPDIR_BIN}/xsystem35"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:system3>" "${APPDIR_BIN}/system3"

  # Desktop entry & freedesktop app icons
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DESKTOP_SRC}" "${APPDIR}/usr/share/applications/alicehub.desktop"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DESKTOP_SRC}" "${APPDIR}/alicehub.desktop"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ICON_SRC}" "${APPDIR}/usr/share/icons/hicolor/256x256/apps/alicehub.png"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ICON_SRC}" "${APPDIR}/alicehub.png"

  # Shared AliceHub UI icon & catalog artwork
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ICON_ROUND_SRC}" "${APPDIR_SHARE}/alicehub.png"
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/artwork"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${ARTWORK_OUT_DIR}/artwork" "${APPDIR_SHARE}/artwork"

  # Fonts (xsystem4 + xsystem35 + shared system3 MTLc3m.ttf)
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/VL-Gothic-Regular.ttf" "${APPDIR_SHARE}/fonts/VL-Gothic-Regular.ttf"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/VL-Gothic-Regular.license" "${APPDIR_SHARE}/fonts/VL-Gothic-Regular.license"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/HanaMinA.ttf" "${APPDIR_SHARE}/fonts/HanaMinA.ttf"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/fonts/HanaMinA.license" "${APPDIR_SHARE}/fonts/HanaMinA.license"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/fonts/MTLc3m.ttf" "${APPDIR_SHARE}/fonts/MTLc3m.ttf"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/fonts/mincho.ttf" "${APPDIR_SHARE}/fonts/mincho.ttf"

  # MIDI SoundFont (xsystem35)
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/soundfonts/TimGM6mb.sf2" "${APPDIR_SHARE}/soundfonts/TimGM6mb.sf2"

  # Full-unlock save presets
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/save-unlock"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${APPDIR_SHARE}/save-unlock"
  COMMAND "${Python3_EXECUTABLE}" -m zipfile -e "${UNLOCK_ZIP}" "${APPDIR_SHARE}/save-unlock"

  # Open-source license texts (matching Switch romfs:/support/*.txt)
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/COPYING" "${APPDIR_SHARE}/support/xsystem4.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem4/subprojects/libsys4/COPYING" "${APPDIR_SHARE}/support/libsys4.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/COPYING" "${APPDIR_SHARE}/support/xsystem35.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/licenses/MTLc3m.txt" "${APPDIR_SHARE}/support/MTLc3m.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/licenses/mincho.txt" "${APPDIR_SHARE}/support/mincho.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/licenses/nanojpeg.txt" "${APPDIR_SHARE}/support/nanojpeg.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REPO_ROOT}/xsystem35/licenses/microui.txt" "${APPDIR_SHARE}/support/microui.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBOPUS_LICENSE_FILE}" "${APPDIR_SHARE}/support/libopus.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MBEDTLS_LICENSE_FILE}" "${APPDIR_SHARE}/support/mbedtls.txt"

  # Engine runtime assets (xsystem4 shaders, system3 mda + deduplicated font symlink)
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/xsystem4/shaders"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${REPO_ROOT}/xsystem4/shaders" "${APPDIR_SHARE}/xsystem4/shaders"
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/system3/mda"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${SYSTEM3_SOURCE_DIR}/resources/mda" "${APPDIR_SHARE}/system3/mda"
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/system3/fonts"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${APPDIR_SHARE}/system3/fonts"
  COMMAND ${CMAKE_COMMAND} -E create_symlink "../../fonts/MTLc3m.ttf" "${APPDIR_SHARE}/system3/fonts/MTLc3m.ttf"

  DEPENDS
    AliceHub
    xsystem4
    xsystem35
    system3
    alicehub_linux_artwork
    "${DESKTOP_SRC}"
    "${ICON_SRC}"
    "${ICON_ROUND_SRC}"
    "${UNLOCK_ZIP}"
  COMMENT "Staging AliceHub Linux AppDir at ${APPDIR}"
  VERBATIM)
