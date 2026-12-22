if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.18)
  project(AliceHub LANGUAGES C)
endif()

if(NOT NINTENDO_SWITCH AND NOT DEFINED ALICEHUB_LINUX)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(ALICEHUB_LINUX ON)
  endif()
endif()

if(NOT DEFINED ALICEHUB_APP_VERSION)
  set(ALICEHUB_APP_VERSION "1.0.0")
endif()

find_package(Freetype REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(NOT TARGET LibArchive::LibArchive)
  find_package(LibArchive REQUIRED)
endif()
if(ALICEHUB_LINUX)
  if(ALICEHUB_VITA)
    find_package(PkgConfig REQUIRED)
    if(NOT TARGET SDL2::SDL2)
      pkg_check_modules(VITA_SDL2 REQUIRED IMPORTED_TARGET sdl2)
      add_library(SDL2::SDL2 ALIAS PkgConfig::VITA_SDL2)
    endif()
    if(NOT TARGET CURL::libcurl)
      find_library(VITA_CURL_LIB curl REQUIRED)
      add_library(CURL::libcurl INTERFACE IMPORTED)
      set_target_properties(CURL::libcurl PROPERTIES
        INTERFACE_LINK_LIBRARIES "${VITA_CURL_LIB};ssl;crypto;z;zstd;SceRtc_stub;SceNet_stub;SceNetCtl_stub;SceSysmodule_stub;pthread")
    endif()
  else()
    if(NOT TARGET SDL2::SDL2)
      find_package(SDL2 REQUIRED)
    endif()
    if(NOT TARGET CURL::libcurl)
      find_package(CURL REQUIRED)
    endif()
  endif()
  find_package(Threads REQUIRED)
endif()

add_executable(AliceHub app.c features.c install_transaction.c library.c details.c settings.c model.c progress.c
  support_files.c support_storage.c support_text.c support_ui.c ../picker_art.c)
if(ALICEHUB_WINDOWS)
  target_sources(AliceHub PRIVATE platform_win32.c)
elseif(ALICEHUB_VITA)
  target_sources(AliceHub PRIVATE platform_vita.c)
elseif(ALICEHUB_LINUX)
  target_sources(AliceHub PRIVATE platform_linux.c)
else()
  target_sources(AliceHub PRIVATE platform_switch.c)
endif()
set(xsystem4_dir "${CMAKE_CURRENT_LIST_DIR}/../../../xsystem4")
set(libsys4_dir "${xsystem4_dir}/subprojects/libsys4")
set(modifier_src "${xsystem4_dir}/src/modifier.c")
set_source_files_properties("${modifier_src}" PROPERTIES COMPILE_DEFINITIONS MODIFIER_OFFLINE_ONLY)
target_sources(AliceHub PRIVATE save_editor.c save_presets.c save_storage.c "${modifier_src}"
  "${xsystem4_dir}/src/cJSON.c")
foreach(source ain buffer file hashtable instructions mt19937int savefile string system utfsjis zlib)
  target_sources(AliceHub PRIVATE "${libsys4_dir}/src/${source}.c")
endforeach()
target_sources(AliceHub PRIVATE controller_editor.c controller_profile.c)
target_include_directories(AliceHub PRIVATE "${xsystem4_dir}/include" "${libsys4_dir}/include")
target_sources(AliceHub PRIVATE instance_actions.c instances.c)
add_library(AliceHub_save_codec STATIC save_codec.c "${xsystem4_dir}/src/savedata.c")
target_include_directories(AliceHub_save_codec PRIVATE "${xsystem4_dir}/include" "${libsys4_dir}/include")
target_compile_options(AliceHub_save_codec PRIVATE -ffunction-sections -fdata-sections)
target_compile_definitions(AliceHub_save_codec PRIVATE
  atomic_save_open=hub_codec_atomic_save_open
  atomic_save_commit=hub_codec_atomic_save_commit
  atomic_save_abort=hub_codec_atomic_save_abort)
target_link_libraries(AliceHub_save_codec PRIVATE ZLIB::ZLIB)
target_sources(AliceHub PRIVATE save_manager.c save_store.c allcg_saves.c)
target_compile_options(AliceHub PRIVATE -ffunction-sections -fdata-sections)
if(APPLE)
  target_link_options(AliceHub PRIVATE -Wl,-dead_strip)
else()
  target_link_options(AliceHub PRIVATE -Wl,--gc-sections)
endif()
target_link_libraries(AliceHub PRIVATE AliceHub_save_codec)
set_target_properties(AliceHub AliceHub_save_codec PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)

if(DEFINED ALICEHUB_GIT_COMMIT AND NOT ALICEHUB_GIT_COMMIT STREQUAL "")
  set(git_commit "${ALICEHUB_GIT_COMMIT}")
  set(git_status 0)
else()
  execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE git_status OUTPUT_VARIABLE git_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
string(LENGTH "${git_commit}" git_commit_length)
if(NOT git_status EQUAL 0 OR NOT git_commit_length EQUAL 40 OR NOT git_commit MATCHES "^[0-9a-f]+$")
  set(git_commit "unknown")
endif()
if(DEFINED ALICEHUB_GIT_TIMESTAMP AND ALICEHUB_GIT_TIMESTAMP MATCHES "^[0-9]+$")
  set(git_commit_ts "${ALICEHUB_GIT_TIMESTAMP}")
  set(git_ts_status 0)
else()
  execute_process(COMMAND git show -s --format=%ct HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE git_ts_status OUTPUT_VARIABLE git_commit_ts OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(NOT git_ts_status EQUAL 0 OR NOT git_commit_ts MATCHES "^[0-9]+$")
  set(git_commit_ts "0")
endif()
target_compile_definitions(AliceHub PRIVATE
  ALICEHUB_GIT_COMMIT="${git_commit}"
  ALICEHUB_GIT_TIMESTAMP=${git_commit_ts}LL)
target_sources(AliceHub PRIVATE update_check.c update_screen.c webdav_sync.c webdav_screen.c ai_translate.c ai_translate_screen.c)
target_sources(AliceHub PRIVATE fs_util.c)
target_sources(AliceHub PRIVATE import_screen.c local_import.c import_zip.c import_archive.c import_iso.c import_fdi.c)
target_compile_definitions(AliceHub PRIVATE ALICEHUB_HAS_LIBARCHIVE ALICEHUB_HAS_CURL)

set(online_root "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(online_android "${online_root}/project/app/src/main")
set(online_kotlin "${online_android}/java/io/github/kichikuou/xsystem4")
set(online_catalog "${CMAKE_CURRENT_BINARY_DIR}/online_catalog.inc")
add_custom_command(OUTPUT "${online_catalog}"
  COMMAND Python3::Interpreter "${CMAKE_CURRENT_LIST_DIR}/generate_online_catalog.py"
    "${online_root}" "${online_catalog}"
  DEPENDS generate_online_catalog.py "${online_kotlin}/GameCatalog.kt"
    "${online_kotlin}/OnlineInstaller.kt" "${online_android}/res/values/strings.xml"
    "${online_android}/res/values-zh/strings.xml" "${online_android}/res/values-ja/strings.xml"
  VERBATIM)
target_sources(AliceHub PRIVATE online.c online_download.c online_install.c online_manifest.c
  "${online_catalog}")
target_sources(AliceHub PRIVATE mods_screen.c mods_catalog.c mods_install.c)
target_sources(AliceHub PRIVATE official_store.c)
target_include_directories(AliceHub PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

set(fonts "${CMAKE_CURRENT_LIST_DIR}/../../../xsystem4/fonts")
get_filename_component(support_repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include(../Artwork.cmake)
include("${support_repo}/cmake/Licenses.cmake")

if(ALICEHUB_LINUX)
  target_compile_definitions(AliceHub PRIVATE
    ALICEHUB_LINUX
    ALICEHUB_HUB_APP
    ALICEHUB_APP_VERSION="${ALICEHUB_APP_VERSION}")
  if(ALICEHUB_WINDOWS)
    target_compile_definitions(AliceHub PRIVATE ALICEHUB_WINDOWS SDL_MAIN_HANDLED WIN32_LEAN_AND_MEAN NOMINMAX)
  elseif(ALICEHUB_VITA)
    target_compile_definitions(AliceHub PRIVATE ALICEHUB_VITA SDL_MAIN_HANDLED)
  endif()
  if(TARGET SDL2::SDL2)
    set(hub_sdl2_target SDL2::SDL2)
  else()
    target_include_directories(AliceHub PRIVATE ${SDL2_INCLUDE_DIRS})
    set(hub_sdl2_target ${SDL2_LIBRARIES})
  endif()
  target_link_libraries(AliceHub PRIVATE
    ${hub_sdl2_target}
    Freetype::Freetype
    PNG::PNG
    JPEG::JPEG
    CURL::libcurl
    LibArchive::LibArchive
    ZLIB::ZLIB
    Threads::Threads
    m)
  if(ALICEHUB_WINDOWS)
    target_link_libraries(AliceHub PRIVATE Iconv::Iconv shell32 ole32 uuid ws2_32 crypt32 bcrypt)
  elseif(ALICEHUB_VITA)
    target_link_libraries(AliceHub PRIVATE ssl crypto lzma bz2 zstd expat pthread)
  endif()

  if(DEFINED ALICEHUB_LINUX_ASSETS_DIR)
    set(linux_assets "${ALICEHUB_LINUX_ASSETS_DIR}")
  else()
    set(linux_assets "${CMAKE_CURRENT_BINARY_DIR}/share/alicehub")
  endif()
  file(MAKE_DIRECTORY "${linux_assets}/fonts" "${linux_assets}/soundfonts" "${linux_assets}/support")
  foreach(asset VL-Gothic-Regular.ttf HanaMinA.ttf VL-Gothic-Regular.license HanaMinA.license)
    configure_file("${fonts}/${asset}" "${linux_assets}/fonts/${asset}" COPYONLY)
  endforeach()
  foreach(asset MTLc3m.ttf)
    if(EXISTS "${support_repo}/xsystem35/fonts/${asset}")
      configure_file("${support_repo}/xsystem35/fonts/${asset}" "${linux_assets}/fonts/${asset}" COPYONLY)
    endif()
  endforeach()
  if(EXISTS "${support_repo}/xsystem35/soundfonts/TimGM6mb.sf2")
    configure_file("${support_repo}/xsystem35/soundfonts/TimGM6mb.sf2"
      "${linux_assets}/soundfonts/TimGM6mb.sf2" COPYONLY)
  endif()
  configure_file("${CMAKE_CURRENT_LIST_DIR}/../../../project/app/src/main/res/mipmap-xxxhdpi/ic_launcher_round.png"
    "${linux_assets}/alicehub.png" COPYONLY)
  alicehub_stage_common_repo_licenses("${support_repo}" "${linux_assets}/support" _hub_linux_common_licenses)
  set(_tp "${support_repo}/licenses/third_party")
  alicehub_resolve_license(_lic_sdl "${_tp}/SDL.txt" "${ALICEHUB_SDL2_LICENSE_FILE}" /usr/share/doc/libsdl2-2.0-0/copyright /usr/share/doc/libsdl2-dev/copyright)
  alicehub_resolve_license(_lic_sdl2_mixer "${_tp}/SDL2_mixer.txt" "${ALICEHUB_SDL2_MIXER_LICENSE_FILE}" /usr/share/doc/libsdl2-mixer-2.0-0/copyright /usr/share/doc/libsdl2-mixer-dev/copyright)
  alicehub_resolve_license(_lic_minimp3 "${_tp}/minimp3.txt" "${ALICEHUB_MINIMP3_LICENSE_FILE}")
  alicehub_resolve_license(_lic_dr_flac "${_tp}/dr_flac.txt" "${ALICEHUB_DR_FLAC_LICENSE_FILE}")
  alicehub_resolve_license(_lic_cglm "${_tp}/cglm.txt" /usr/share/doc/libcglm*/copyright)
  alicehub_resolve_license(_lic_freetype "${_tp}/freetype.txt" /usr/share/doc/libfreetype6/copyright /usr/share/doc/libfreetype-dev/copyright)
  alicehub_resolve_license(_lic_libarchive "${_tp}/libarchive.txt" "${ALICEHUB_LIBARCHIVE_LICENSE_FILE}" /usr/share/doc/libarchive*/copyright)
  alicehub_resolve_license(_lic_xz "${_tp}/xz.txt" /usr/share/doc/liblzma5/copyright /usr/share/doc/liblzma-dev/copyright)
  alicehub_resolve_license(_lic_zlib "${_tp}/zlib.txt" /usr/share/doc/zlib1g/copyright /usr/share/doc/zlib1g-dev/copyright)
  alicehub_resolve_license(_lic_bzip2 "${_tp}/bzip2.txt" /usr/share/doc/libbz2-1.0/copyright /usr/share/doc/libbz2-dev/copyright)
  alicehub_resolve_license(_lic_zstd "${_tp}/zstd.txt" /usr/share/doc/libzstd1/copyright /usr/share/doc/libzstd-dev/copyright)
  alicehub_resolve_license(_lic_curl "${_tp}/curl.txt" "${ALICEHUB_CURL_LICENSE_FILE}" /usr/share/doc/libcurl*/copyright)
  alicehub_resolve_license(_lic_libffi "${_tp}/libffi.txt" /usr/share/doc/libffi*/copyright)
  alicehub_resolve_license(_lic_jpeg "${_tp}/libjpeg-turbo.txt" /usr/share/doc/libturbojpeg0/copyright /usr/share/doc/libjpeg-turbo8/copyright /usr/share/doc/libjpeg62-turbo/copyright)
  alicehub_resolve_license(_lic_ogg "${_tp}/libogg.txt" /usr/share/doc/libogg0/copyright /usr/share/doc/libogg-dev/copyright)
  alicehub_resolve_license(_lic_opus "${_tp}/libopus.txt" /usr/share/doc/libopus0/copyright /usr/share/doc/libopus-dev/copyright)
  alicehub_resolve_license(_lic_png "${_tp}/libpng.txt" /usr/share/doc/libpng16-*/copyright /usr/share/doc/libpng-dev/copyright)
  alicehub_resolve_license(_lic_sndfile "${_tp}/libsndfile.txt" /usr/share/doc/libsndfile1/copyright /usr/share/doc/libsndfile1-dev/copyright)
  alicehub_resolve_license(_lic_vorbis "${_tp}/libvorbis.txt" /usr/share/doc/libvorbis0a/copyright /usr/share/doc/libvorbis-dev/copyright)
  alicehub_resolve_license(_lic_webp "${_tp}/libwebp.txt" /usr/share/doc/libwebp*/copyright)
  alicehub_resolve_license(_lic_flac "${_tp}/flac.txt" /usr/share/doc/libflac*/copyright)
  alicehub_resolve_license(_lic_brotli "${_tp}/brotli.txt" /usr/share/doc/libbrotli*/copyright)
  foreach(_pair
      "SDL.txt;${_lic_sdl}"
      "SDL2_mixer.txt;${_lic_sdl2_mixer}"
      "minimp3.txt;${_lic_minimp3}"
      "dr_flac.txt;${_lic_dr_flac}"
      "cglm.txt;${_lic_cglm}"
      "freetype.txt;${_lic_freetype}"
      "libarchive.txt;${_lic_libarchive}"
      "xz.txt;${_lic_xz}"
      "zlib.txt;${_lic_zlib}"
      "bzip2.txt;${_lic_bzip2}"
      "zstd.txt;${_lic_zstd}"
      "curl.txt;${_lic_curl}"
      "libffi.txt;${_lic_libffi}"
      "libjpeg-turbo.txt;${_lic_jpeg}"
      "libogg.txt;${_lic_ogg}"
      "libopus.txt;${_lic_opus}"
      "libpng.txt;${_lic_png}"
      "libsndfile.txt;${_lic_sndfile}"
      "libvorbis.txt;${_lic_vorbis}"
      "libwebp.txt;${_lic_webp}"
      "flac.txt;${_lic_flac}"
      "brotli.txt;${_lic_brotli}")
    list(GET _pair 0 _dst_name)
    list(GET _pair 1 _src_path)
    configure_file("${_src_path}" "${linux_assets}/support/${_dst_name}" COPYONLY)
  endforeach()
  if(DEFINED ALICEHUB_MBEDTLS_LICENSE_FILE AND EXISTS "${ALICEHUB_MBEDTLS_LICENSE_FILE}")
    configure_file("${ALICEHUB_MBEDTLS_LICENSE_FILE}" "${linux_assets}/support/mbedtls.txt" COPYONLY)
  endif()
  alicehub_switch_artwork(AliceHub "${linux_assets}")
else()
  target_link_libraries(AliceHub PRIVATE Freetype::Freetype PNG::PNG JPEG::JPEG ZLIB::ZLIB)
  target_compile_definitions(AliceHub PRIVATE ALICEHUB_SWITCH_HUB ALICEHUB_HUB_APP)
  target_link_libraries(AliceHub PRIVATE curl LibArchive::LibArchive bz2 lzma lz4 zstd expat ZLIB::ZLIB)

  set(romfs "${CMAKE_CURRENT_BINARY_DIR}/romfs")
  set(cjk "${fonts}/HanaMinA.ttf")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${cjk}")
  file(MAKE_DIRECTORY "${romfs}/fonts")
  file(SIZE "${cjk}" font_size)
  file(ARCHIVE_CREATE OUTPUT "${romfs}/fonts/HanaMinA.ttf.gz" PATHS "${cjk}" FORMAT raw COMPRESSION GZip)
  target_compile_definitions(AliceHub PRIVATE ALICEHUB_PICKER_COMPRESSED_FONT_SIZE=${font_size})
  foreach(asset VL-Gothic-Regular.ttf VL-Gothic-Regular.license HanaMinA.license)
    configure_file("${fonts}/${asset}" "${romfs}/fonts/${asset}" COPYONLY)
  endforeach()
  configure_file("${support_repo}/xsystem35/fonts/MTLc3m.ttf" "${romfs}/fonts/MTLc3m.ttf" COPYONLY)
  configure_file("${CMAKE_CURRENT_LIST_DIR}/../../../project/app/src/main/res/mipmap-xxxhdpi/ic_launcher_round.png"
    "${romfs}/alicehub.png" COPYONLY)

  alicehub_stage_common_repo_licenses("${support_repo}" "${romfs}/support" _switch_common_licenses)
  set(_switch_tracked_support "")
  foreach(_f IN LISTS _switch_common_licenses)
    list(APPEND _switch_tracked_support "support/${_f}")
  endforeach()

  set(_tp "${support_repo}/licenses/third_party")
  set(_dkp_port "$ENV{DEVKITPRO}/portlibs/switch/licenses")
  set(_dkp_root "$ENV{DEVKITPRO}/licenses")
  foreach(_spec
      "SDL.txt|${_tp}/SDL.txt|${_dkp_port}/SDL2/LICENSE*|${_dkp_port}/switch-sdl2/LICENSE*"
      "SDL2_mixer.txt|${_tp}/SDL2_mixer.txt|${_dkp_port}/SDL2_mixer/LICENSE*|${_dkp_port}/switch-sdl2_mixer/LICENSE*"
      "freetype.txt|${_tp}/freetype.txt|${_dkp_port}/freetype/FTL*|${_dkp_port}/freetype/LICENSE*|${_dkp_port}/switch-freetype/FTL*|${_dkp_port}/switch-freetype/LICENSE*"
      "libarchive.txt|${_tp}/libarchive.txt|${_dkp_port}/libarchive/COPYING*|${_dkp_port}/switch-libarchive/COPYING*"
      "xz.txt|${_tp}/xz.txt|${_dkp_port}/xz/COPYING*|${_dkp_port}/switch-xz/COPYING*"
      "zlib.txt|${_tp}/zlib.txt|${_dkp_port}/zlib/LICENSE*|${_dkp_port}/switch-zlib/LICENSE*"
      "bzip2.txt|${_tp}/bzip2.txt|${_dkp_port}/bzip2/LICENSE*|${_dkp_port}/switch-bzip2/LICENSE*"
      "zstd.txt|${_tp}/zstd.txt|${_dkp_port}/zstd/LICENSE*|${_dkp_port}/switch-zstd/LICENSE*"
      "curl.txt|${_tp}/curl.txt|${_dkp_port}/curl/COPYING*|${_dkp_port}/switch-curl/COPYING*"
      "libjpeg-turbo.txt|${_tp}/libjpeg-turbo.txt|${_dkp_port}/libjpeg-turbo/LICENSE*|${_dkp_port}/switch-libjpeg-turbo/LICENSE*"
      "libogg.txt|${_tp}/libogg.txt|${_dkp_port}/libogg/COPYING*|${_dkp_port}/switch-libogg/COPYING*"
      "libpng.txt|${_tp}/libpng.txt|${_dkp_port}/libpng/LICENSE*|${_dkp_port}/switch-libpng/LICENSE*"
      "libvorbis.txt|${_tp}/libvorbis.txt|${_dkp_port}/libvorbis/COPYING*|${_dkp_port}/switch-libvorbis/COPYING*"
      "libwebp.txt|${_tp}/libwebp.txt|${_dkp_port}/libwebp/COPYING*|${_dkp_port}/switch-libwebp/COPYING*"
      "libnx.txt|${_tp}/libnx.txt|$ENV{DEVKITPRO}/libnx/LICENSE.md|${_dkp_root}/libnx/LICENSE*"
      "lz4.txt|${_tp}/lz4.txt|${_dkp_port}/lz4/LICENSE*|${_dkp_port}/switch-lz4/LICENSE*"
      "expat.txt|${_tp}/expat.txt|${_dkp_port}/expat/COPYING*|${_dkp_port}/switch-expat/COPYING*"
      "harfbuzz.txt|${_tp}/harfbuzz.txt|${_dkp_port}/harfbuzz/COPYING*|${_dkp_port}/switch-harfbuzz/COPYING*"
      "mesa.txt|${_tp}/mesa.txt|${_dkp_port}/mesa/LICENSE*|${_dkp_port}/switch-mesa/LICENSE*")
    string(REPLACE "|" ";" _parts "${_spec}")
    list(GET _parts 0 _dst_name)
    list(GET _parts 1 _fallback)
    list(SUBLIST _parts 2 -1 _candidates)
    alicehub_resolve_license(_resolved "${_fallback}" ${_candidates})
    configure_file("${_resolved}" "${romfs}/support/${_dst_name}" COPYONLY)
    list(APPEND _switch_tracked_support "support/${_dst_name}")
  endforeach()

  alicehub_switch_artwork(AliceHub "${romfs}")
  dkp_add_asset_target(AliceHub_romfs "${romfs}")
  dkp_track_assets(AliceHub_romfs FILES alicehub.png fonts/VL-Gothic-Regular.ttf
    fonts/VL-Gothic-Regular.license fonts/HanaMinA.ttf.gz fonts/HanaMinA.license
    fonts/MTLc3m.ttf
    ${_switch_tracked_support} ${alicehub_artwork_assets})
  dkp_install_assets(AliceHub_romfs DESTINATION support TARGETS libopus_license)
  dkp_install_assets(AliceHub_romfs DESTINATION support TARGETS
    libffi_license libsndfile_license cglm_license
    system3_license ymfm_license sdl2_ttf_license dr_mp3_license stb_vorbis_license)
  nx_generate_nacp(AliceHub.nacp NAME "AliceHub" AUTHOR "AliceHub" VERSION "1.0.0")
  nx_create_nro(AliceHub ICON "${alicehub_nro_icon}" NACP AliceHub.nacp ROMFS AliceHub_romfs)
  add_custom_target(AliceHub_artifact ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${artifacts}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/AliceHub.nro" "${artifacts}/AliceHub.nro"
    DEPENDS AliceHub_nro)
endif()
