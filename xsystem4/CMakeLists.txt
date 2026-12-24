# CMakeLists.txt for Android build

cmake_minimum_required(VERSION 3.14)
project(xsystem4 LANGUAGES C)
set(CMAKE_C_STANDARD 11)
option(ALICEHUB_OHOS "Build xsystem4 shared library for HarmonyOS NEXT (OpenHarmony)" OFF)
option(ALICEHUB_VITA "Build xsystem4 executable for PlayStation Vita (VitaSDK)" OFF)

# Apply to the engine and its fetched SDL/cglm shared libraries. Some NDK
# toolchain modes ignore ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES.
if(ANDROID)
  add_link_options("LINKER:-z,max-page-size=16384")
endif()

if(NINTENDO_SWITCH OR ALICEHUB_VITA)
  add_compile_options(-ffunction-sections -fdata-sections)
endif()

include(FetchContent)
if(EMSCRIPTEN)
  add_compile_options(-sSUPPORT_LONGJMP=wasm)
  if(CMAKE_STAGING_PREFIX)
    list(PREPEND CMAKE_PREFIX_PATH "${CMAKE_STAGING_PREFIX}")
    list(PREPEND CMAKE_FIND_ROOT_PATH "${CMAKE_STAGING_PREFIX}")
  endif()

  add_library(wasm_emscripten_ports INTERFACE)
  target_compile_options(wasm_emscripten_ports INTERFACE
    -sUSE_SDL=2 -sUSE_FREETYPE=1 -sUSE_ZLIB=1 -sUSE_LIBPNG=1)
  target_link_options(wasm_emscripten_ports INTERFACE
    -sUSE_SDL=2 -sUSE_FREETYPE=1 -sUSE_ZLIB=1 -sUSE_LIBPNG=1)
  set(XSYS4_SDL2_TARGET wasm_emscripten_ports)

  find_library(WASM_CGLM_LIB NAMES cglm libcglm REQUIRED)
  find_path(WASM_CGLM_INCLUDE NAMES cglm/cglm.h REQUIRED)
  add_library(wasm_cglm INTERFACE)
  target_include_directories(wasm_cglm INTERFACE "${WASM_CGLM_INCLUDE}")
  target_compile_definitions(wasm_cglm INTERFACE CGLM_ALL_UNALIGNED)
  target_link_libraries(wasm_cglm INTERFACE "${WASM_CGLM_LIB}")
  set(XSYS4_CGLM_TARGET wasm_cglm)

  find_library(WASM_SNDFILE_LIB NAMES sndfile libsndfile REQUIRED)
  find_library(WASM_VORBISENC_LIB NAMES vorbisenc libvorbisenc REQUIRED)
  find_library(WASM_VORBIS_LIB NAMES vorbis libvorbis REQUIRED)
  find_library(WASM_OPUS_LIB NAMES opus libopus REQUIRED)
  find_library(WASM_OGG_LIB NAMES ogg libogg REQUIRED)
  find_path(WASM_SNDFILE_INCLUDE NAMES sndfile.h REQUIRED)
  add_library(wasm_sndfile INTERFACE)
  target_include_directories(wasm_sndfile INTERFACE "${WASM_SNDFILE_INCLUDE}")
  target_link_libraries(wasm_sndfile INTERFACE
    "${WASM_SNDFILE_LIB}"
    "${WASM_VORBISENC_LIB}"
    "${WASM_VORBIS_LIB}"
    "${WASM_OPUS_LIB}"
    "${WASM_OGG_LIB}")
  set(XSYS4_SNDFILE_TARGET wasm_sndfile)
  set(XSYS4_FFI_TARGET "")
elseif(ALICEHUB_MACOS)
  set(BUILD_SHARED_LIBS OFF)
  set(CGLM_SHARED OFF CACHE BOOL "" FORCE)
  set(CGLM_STATIC ON CACHE BOOL "" FORCE)
  FetchContent_Declare(cglm URL https://codeload.github.com/recp/cglm/tar.gz/refs/tags/v0.9.2
    URL_HASH SHA1=cb8472aa8c2ab67b66378dbaf10c2c7368d4e4c3)
  FetchContent_MakeAvailable(cglm)
  set(XSYS4_CGLM_TARGET cglm)
  find_library(MAC_FFI ffi REQUIRED)
  find_path(MAC_FFI_INCLUDE ffi.h PATH_SUFFIXES ffi REQUIRED)
  add_library(alicehub_ffi INTERFACE)
  target_include_directories(alicehub_ffi INTERFACE "${MAC_FFI_INCLUDE}")
  target_link_libraries(alicehub_ffi INTERFACE "${MAC_FFI}")
  set(XSYS4_FFI_TARGET alicehub_ffi)
  find_package(SDL2 CONFIG REQUIRED)
  set(XSYS4_SDL2_TARGET SDL2::SDL2)
  find_package(Freetype REQUIRED)
  find_package(SndFile REQUIRED)
  set(XSYS4_SNDFILE_TARGET SndFile::sndfile)
  find_package(PNG REQUIRED)
  find_package(ZLIB REQUIRED)
  find_package(Threads REQUIRED)
elseif(ALICEHUB_VITA)
  find_package(PkgConfig REQUIRED)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(CGLM_SHARED OFF CACHE BOOL "" FORCE)
  set(CGLM_STATIC ON CACHE BOOL "" FORCE)
  FetchContent_Declare(
    cglm
    URL https://codeload.github.com/recp/cglm/tar.gz/refs/tags/v0.9.2
    URL_HASH SHA1=cb8472aa8c2ab67b66378dbaf10c2c7368d4e4c3
  )
  FetchContent_MakeAvailable(cglm)
  target_compile_definitions(cglm PUBLIC CGLM_ALL_UNALIGNED)
  set(XSYS4_CGLM_TARGET cglm)

  pkg_check_modules(VITA_SDL2 REQUIRED IMPORTED_TARGET sdl2)
  set(XSYS4_SDL2_TARGET PkgConfig::VITA_SDL2)
  pkg_check_modules(VITA_SNDFILE REQUIRED IMPORTED_TARGET sndfile)
  pkg_check_modules(VITA_VORBISFILE REQUIRED IMPORTED_TARGET vorbisfile)
  pkg_check_modules(VITA_VORBISENC REQUIRED IMPORTED_TARGET vorbisenc)
  pkg_check_modules(VITA_VORBIS REQUIRED IMPORTED_TARGET vorbis)
  pkg_check_modules(VITA_OPUS REQUIRED IMPORTED_TARGET opus)
  pkg_check_modules(VITA_OGG REQUIRED IMPORTED_TARGET ogg)
  pkg_check_modules(VITA_FLAC REQUIRED IMPORTED_TARGET flac)
  add_library(vita_sndfile_bundle INTERFACE)
  target_link_libraries(vita_sndfile_bundle INTERFACE
    PkgConfig::VITA_SNDFILE
    PkgConfig::VITA_FLAC
    PkgConfig::VITA_VORBISENC
    PkgConfig::VITA_VORBISFILE
    PkgConfig::VITA_VORBIS
    PkgConfig::VITA_OPUS
    PkgConfig::VITA_OGG)
  set(XSYS4_SNDFILE_TARGET vita_sndfile_bundle)
  set(XSYS4_FFI_TARGET "")
  find_package(Freetype REQUIRED)
  find_package(PNG REQUIRED)
  find_package(ZLIB REQUIRED)
elseif(ALICEHUB_LINUX)
  include(CheckCSourceCompiles)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(CGLM IMPORTED_TARGET cglm)
  if(CGLM_FOUND)
    set(XSYS4_CGLM_TARGET PkgConfig::CGLM)
  else()
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(CGLM_SHARED OFF CACHE BOOL "" FORCE)
    set(CGLM_STATIC ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
      cglm
      URL https://codeload.github.com/recp/cglm/tar.gz/refs/tags/v0.9.2
      URL_HASH SHA1=cb8472aa8c2ab67b66378dbaf10c2c7368d4e4c3
    )
    FetchContent_MakeAvailable(cglm)
    target_compile_definitions(cglm PUBLIC CGLM_ALL_UNALIGNED)
    set(XSYS4_CGLM_TARGET cglm)
  endif()

  pkg_check_modules(FFI REQUIRED IMPORTED_TARGET libffi)
  set(XSYS4_FFI_TARGET PkgConfig::FFI)

  find_package(Freetype REQUIRED)
  if(NOT TARGET SDL2::SDL2)
    find_package(SDL2 QUIET)
  endif()
  if(TARGET SDL2::SDL2)
    set(XSYS4_SDL2_TARGET SDL2::SDL2)
  else()
    pkg_check_modules(LINUX_SDL2 REQUIRED IMPORTED_TARGET sdl2)
    set(XSYS4_SDL2_TARGET PkgConfig::LINUX_SDL2)
  endif()

  pkg_check_modules(SNDFILE REQUIRED IMPORTED_TARGET sndfile)
  set(XSYS4_SNDFILE_TARGET PkgConfig::SNDFILE)
  set(CMAKE_REQUIRED_INCLUDES ${SNDFILE_INCLUDE_DIRS})
  set(CMAKE_REQUIRED_LIBRARIES ${SNDFILE_LINK_LIBRARIES})
  check_c_source_compiles("
    #include <sndfile.h>
    int main(void) { return SF_FORMAT_OPUS == 0; }
  " LINUX_SNDFILE_HAS_OPUS)
  unset(CMAKE_REQUIRED_INCLUDES)
  unset(CMAKE_REQUIRED_LIBRARIES)
  if(NOT LINUX_SNDFILE_HAS_OPUS)
    message(WARNING "libsndfile headers do not declare SF_FORMAT_OPUS; Opus audio may be unavailable")
  endif()

  if(ALICEHUB_WINDOWS)
    find_package(OpenGL REQUIRED)
    pkg_check_modules(WINDOWS_GLEW REQUIRED IMPORTED_TARGET glew)
  else()
    pkg_check_modules(LINUX_GLES REQUIRED IMPORTED_TARGET glesv2)
  endif()
  find_package(PNG REQUIRED)
  find_package(ZLIB REQUIRED)
  find_package(Threads REQUIRED)
else()
  if(ALICEHUB_IOS OR NINTENDO_SWITCH OR ALICEHUB_OHOS)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(CGLM_SHARED OFF CACHE BOOL "" FORCE)
    set(CGLM_STATIC ON CACHE BOOL "" FORCE)
    if(ALICEHUB_OHOS)
      set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    endif()
  endif()

  FetchContent_Declare(
    cglm
    URL https://codeload.github.com/recp/cglm/tar.gz/refs/tags/v0.9.2
    URL_HASH SHA1=cb8472aa8c2ab67b66378dbaf10c2c7368d4e4c3
  )
  FetchContent_MakeAvailable(cglm)
  set(XSYS4_CGLM_TARGET cglm)

  add_library(ffi STATIC IMPORTED)
  set_target_properties(ffi PROPERTIES
    IMPORTED_LOCATION ${CMAKE_STAGING_PREFIX}/lib/libffi.a
    INTERFACE_INCLUDE_DIRECTORIES ${CMAKE_STAGING_PREFIX}/include)
  set(XSYS4_FFI_TARGET ffi)

  find_package(Freetype REQUIRED)
  find_package(SDL2 REQUIRED)
  set(XSYS4_SDL2_TARGET SDL2::SDL2)
  if(NINTENDO_SWITCH AND CMAKE_STAGING_PREFIX)
    list(PREPEND CMAKE_FIND_ROOT_PATH "${CMAKE_STAGING_PREFIX}")
  endif()
  find_package(SndFile REQUIRED)
  if(NOT SndFile_WITH_EXTERNAL_LIBS OR NOT SndFile_WITH_OPUS)
    message(FATAL_ERROR "libsndfile must be built with Ogg Vorbis and Ogg Opus support")
  endif()
  set(XSYS4_SNDFILE_TARGET SndFile::sndfile)
  find_package(ZLIB REQUIRED)
endif()

add_subdirectory(subprojects/libsys4)

if(ALICEHUB_IOS)
  enable_language(OBJC)
  add_library(xsystem4 STATIC)
  target_sources(xsystem4 PRIVATE ../ios/EnginePlatform.m src/http_apple.m)
  set_source_files_properties(../ios/EnginePlatform.m src/http_apple.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_include_directories(xsystem4 PRIVATE ../ios)
  target_compile_definitions(xsystem4 PRIVATE ALICEHUB_IOS SDL_MAIN_HANDLED)
elseif(ALICEHUB_OHOS)
  add_library(xsystem4 SHARED)
  target_compile_definitions(xsystem4 PRIVATE ALICEHUB_OHOS SDL_MAIN_HANDLED USE_GLES)
  set_target_properties(xsystem4 PROPERTIES C_VISIBILITY_PRESET default)
elseif(NINTENDO_SWITCH)
  add_executable(xsystem4)
  target_compile_definitions(xsystem4 PRIVATE
    ALICEHUB_SWITCH_XSYSTEM4
    ALICEHUB_RUNTIME_MENU
    ALICEHUB_CONTROLS
    SDL_MAIN_HANDLED
    XSYS4_DATA_DIR="romfs:")
  include(../cmake/switch/Packaging.cmake)
  set(romfs "${CMAKE_CURRENT_BINARY_DIR}/romfs")
  file(REMOVE_RECURSE "${romfs}/fonts")
  file(COPY shaders DESTINATION "${romfs}")
  alicehub_switch_package(xsystem4 "${romfs}")
  target_sources(xsystem4 PRIVATE ../cmake/switch/hub/runtime_menu_system4.c)
elseif(ALICEHUB_VITA)
  add_executable(xsystem4)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  file(GLOB XSYS4_HLL_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/hll/*.c")
  set(XSYS4_WASM_HLL_DISPATCH_INC "${CMAKE_CURRENT_BINARY_DIR}/wasm_hll_dispatch.inc")
  add_custom_command(
    OUTPUT "${XSYS4_WASM_HLL_DISPATCH_INC}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_wasm_hll_sigs.py"
      --src-dir "${CMAKE_CURRENT_SOURCE_DIR}"
      --out "${XSYS4_WASM_HLL_DISPATCH_INC}"
    DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_wasm_hll_sigs.py"
      ${XSYS4_HLL_SOURCES}
    COMMENT "Generating pure-C 32-bit static HLL signature dispatcher for PS Vita"
  )
  target_compile_definitions(xsystem4 PRIVATE
    ALICEHUB_VITA
    ALICEHUB_VITA_XSYSTEM4
    ALICEHUB_LINUX
    ALICEHUB_RUNTIME_MENU
    ALICEHUB_CONTROLS
    ALICEHUB_ENGINE="xsystem4"
    SDL_MAIN_HANDLED
    USE_GLES
    CGLM_ALL_UNALIGNED
    HAVE_OPUS=1
    XSYS4_DATA_DIR="app0:/assets/xsystem4")
  target_include_directories(xsystem4 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/switch"
    "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/switch/hub")
  target_sources(xsystem4 PRIVATE
    src/vita_glsl.c
    "${XSYS4_WASM_HLL_DISPATCH_INC}"
    ../cmake/vita/vita_engine_entry.c
    ../cmake/switch/hub/runtime_menu.c
    ../cmake/switch/hub/runtime_capture.c
    ../cmake/switch/hub/runtime_menu_system4.c
    ../cmake/switch/hub/controller_profile.c
    ../cmake/switch/hub/controller_runtime.c
    ../cmake/switch/hub/model.c
    ../cmake/switch/hub/platform_vita.c)
elseif(ALICEHUB_LINUX)
  add_executable(xsystem4)
  target_compile_definitions(xsystem4 PRIVATE
    ALICEHUB_LINUX
    ALICEHUB_RUNTIME_MENU
    ALICEHUB_CONTROLS
    ALICEHUB_ENGINE="xsystem4"
    CGLM_ALL_UNALIGNED
    XSYS4_DATA_DIR="share/alicehub/xsystem4")
  if(ALICEHUB_WINDOWS)
    target_compile_definitions(xsystem4 PRIVATE ALICEHUB_WINDOWS SDL_MAIN_HANDLED)
  endif()
  if(LINUX_SNDFILE_HAS_OPUS)
    target_compile_definitions(xsystem4 PRIVATE HAVE_OPUS=1)
  endif()
  target_include_directories(xsystem4 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/switch"
    "${CMAKE_CURRENT_SOURCE_DIR}/../cmake/switch/hub")
  target_sources(xsystem4 PRIVATE
    ../cmake/switch/hub/runtime_menu.c
    ../cmake/switch/hub/runtime_capture.c
    ../cmake/switch/hub/runtime_menu_system4.c
    ../cmake/switch/hub/controller_profile.c
    ../cmake/switch/hub/controller_runtime.c
    ../cmake/switch/hub/model.c)
  if(ALICEHUB_WINDOWS)
    target_sources(xsystem4 PRIVATE ../cmake/switch/hub/platform_win32.c)
  else()
    target_sources(xsystem4 PRIVATE ../cmake/switch/hub/platform_linux.c)
  endif()
elseif(EMSCRIPTEN)
  add_executable(xsystem4)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  file(GLOB XSYS4_HLL_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/hll/*.c")
  set(XSYS4_WASM_HLL_DISPATCH_INC "${CMAKE_CURRENT_BINARY_DIR}/wasm_hll_dispatch.inc")
  add_custom_command(
    OUTPUT "${XSYS4_WASM_HLL_DISPATCH_INC}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_wasm_hll_sigs.py"
      --src-dir "${CMAKE_CURRENT_SOURCE_DIR}"
      --out "${XSYS4_WASM_HLL_DISPATCH_INC}"
    DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_wasm_hll_sigs.py"
      ${XSYS4_HLL_SOURCES}
    COMMENT "Generating pure-C WASM32 HLL signature dispatcher"
  )
  target_sources(xsystem4 PRIVATE
    src/wasm_bridge.c
    "${XSYS4_WASM_HLL_DISPATCH_INC}"
  )
  target_compile_definitions(xsystem4 PRIVATE
    USE_GLES
    CGLM_ALL_UNALIGNED
    HAVE_OPUS=1
    XSYS4_DATA_DIR="/share/xsystem4"
  )
  set_target_properties(xsystem4 PROPERTIES SUFFIX ".js")
  # NOTE: Do NOT enable -sASYNCIFY_IGNORE_INDIRECT=1 for xsystem4:
  # wasm_hll_invoke() (ffi.c), libsys4 archive_ops vtables, and FreeType/libsndfile
  # stream callbacks reach emscripten_sleep() and wasi_snapshot_preview1.fd_read/fd_pread
  # through WASM call_indirect. Pass -O3/-O1 at link time so Binaryen optimizes the
  # Asyncify pass and strips unreachable code, and exclude SDL_Delay (xsystem4 calls
  # emscripten_sleep directly on __EMSCRIPTEN__).
  target_link_options(xsystem4 PRIVATE
    $<$<CONFIG:Release>:-O3>
    $<$<CONFIG:Debug>:-O1>
    -lidbfs.js
    -sUSE_SDL=2
    -sUSE_FREETYPE=1
    -sUSE_ZLIB=1
    -sUSE_LIBPNG=1
    -sMIN_WEBGL_VERSION=2
    -sMAX_WEBGL_VERSION=2
    -sFULL_ES3=1
    -sASYNCIFY=1
    -sASYNCIFY_STACK_SIZE=131072
    -sSUPPORT_LONGJMP=wasm
    -sASYNCIFY_REMOVE=SDL_Delay,ajp_extract,qnt_extract,pms_extract
    -sASYNCIFY_IMPORTS=wasi_snapshot_preview1.fd_read,wasi_snapshot_preview1.fd_pread,alicehub_wasm_wait_vsync
    -sENVIRONMENT=web
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=134217728
    -sSTACK_SIZE=4194304
    -sNO_EXIT_RUNTIME=1
    "SHELL:--embed-file ${CMAKE_CURRENT_SOURCE_DIR}/shaders@/share/xsystem4/shaders"
    -sEXPORTED_FUNCTIONS=_main,_malloc,_free
    -sEXPORTED_RUNTIME_METHODS=FS,IDBFS,ENV,Asyncify,callMain,HEAPU8,HEAP16,HEAP32,HEAPF32,UTF8ToString,stringToUTF8,stringToUTF8OnStack,getValue,addRunDependency,removeRunDependency,ccall,cwrap
  )
else()
  add_library(xsystem4 SHARED)
  if(ANDROID)
    target_sources(xsystem4 PRIVATE src/render_test.c src/movie_ffmpeg.c)
    target_compile_definitions(xsystem4 PRIVATE HAVE_FFMPEG_ASF)
    target_include_directories(xsystem4 PRIVATE "${CMAKE_STAGING_PREFIX}/include")
    foreach(lib avformat avcodec swscale avutil)
      target_link_libraries(xsystem4 PRIVATE "${CMAKE_STAGING_PREFIX}/lib/lib${lib}.a")
    endforeach()
  endif()
endif()

target_compile_definitions(xsystem4 PRIVATE
  _DEFAULT_SOURCE
  $<$<NOT:$<OR:$<BOOL:${ALICEHUB_MACOS}>,$<BOOL:${ALICEHUB_WINDOWS}>>>:USE_GLES>
  )

target_include_directories(xsystem4 PRIVATE include)

execute_process(
  COMMAND git rev-parse --short HEAD
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  OUTPUT_VARIABLE VCS_TAG
  OUTPUT_STRIP_TRAILING_WHITESPACE)
configure_file(src/version.h.in version.h)
include_directories(${CMAKE_CURRENT_BINARY_DIR})

target_sources(xsystem4 PRIVATE
  src/audio.c
  src/audio_meta.c
  src/audio_mixer.c
  src/asset_manager.c
  src/base64.c
  src/cJSON.c
  src/draw.c
  src/effect.c
  src/ffi.c
  src/font_freetype.c
  src/font_fnl.c
  src/format.c
  src/hacks.c
  src/escalayer_reboot_cn_ui.c
  src/heap.c
  src/icon.c
  src/id_pool.c
  src/input.c
  src/json.c
  src/message_layout.c
  src/movie_plmpeg.c
  src/modifier.c
  src/msgqueue.c
  src/page.c
  src/quicksave.c
  src/resume.c
  src/savedata.c
  src/scene.c
  src/screenshot.c
  src/shader_cache.c
  src/sprite.c
  src/swf.c
  src/system4.c
  src/text.c
  src/util.c
  src/video.c
  src/vm.c
  src/vm_v12.c

  src/3d/collision.c
  src/3d/debug.c
  src/3d/model.c
  src/3d/mpr.c
  src/3d/parser.c
  src/3d/particle.c
  src/3d/reign.c
  src/3d/renderer.c
  src/3d/s3de.c

  src/dungeon/dgn.c
  src/dungeon/dtx.c
  src/dungeon/dungeon.c
  src/dungeon/generator.c
  src/dungeon/map.c
  src/dungeon/mtrand43.c
  src/dungeon/polyobj.c
  src/dungeon/renderer.c
  src/dungeon/skybox.c
  src/dungeon/tes.c

  src/parts/activity.c
  src/parts/widgets.c
  src/parts/scrollbar.c
  src/parts/message_window.c
  src/parts/construction.c
  src/parts/debug.c
  src/parts/flash.c
  src/parts/flat.c
  src/parts/input.c
  src/parts/layoutbox.c
  src/parts/message.c
  src/parts/motion.c
  src/parts/parts.c
  src/parts/texture.c
  src/parts/render.c
  src/parts/text.c
  src/parts/save.c

  src/hll/ACXLoader.c
  src/hll/ADVSYS.c
  src/hll/AFAFactory.c
  src/hll/AliceLogo.c
  src/hll/AliceLogo2.c
  src/hll/AliceLogo3.c
  src/hll/AliceLogo4.c
  src/hll/AliceLogo5.c
  src/hll/AnteaterADVEngine.c
  src/hll/AnteaterADVLogList.c
  src/hll/Array.c
  src/hll/BanMisc.c
  src/hll/Bitarray.c
  src/hll/CalcTable.c
  src/hll/CGManager.c
  src/hll/CharSpriteManager.c
  src/hll/ChipmunkSpriteEngine.c
  src/hll/ChrLoader.c
  src/hll/CommonSystemData.c
  src/hll/Confirm.c
  src/hll/Confirm2.c
  src/hll/Confirm3.c
  src/hll/CrayfishLogViewer.c
  src/hll/Cursor.c
  src/hll/DALKDemo.c
  src/hll/DALKEDemo.c
  src/hll/Data.c
  src/hll/DataFile.c
  src/hll/Discord.c
  src/hll/DrawDungeon.c
  src/hll/DrawEffect.c
  src/hll/DrawGraph.c
  src/hll/DrawMovie.c
  src/hll/DrawNumeral.c
  src/hll/DrawPluginManager.c
  src/hll/DrawRain.c
  src/hll/DrawRipple.c
  src/hll/DrawSimpleText.c
  src/hll/DrawSnow.c
  src/hll/File.c
  src/hll/File2.c
  src/hll/FileOperation.c
  src/hll/FillAngle.c
  src/hll/GoatGUIEngine.c
  src/hll/Gpx2Plus.c
  src/hll/GUIEngine.c
  src/hll/HashMap.c
  src/hll/HTTPDownloader.c
  src/hll/iarray.c
  src/hll/IbisInputEngine.c
  src/hll/InputDevice.c
  src/hll/InputString.c
  src/hll/KiwiSoundEngine.c
  src/hll/KiwiSoundEngine_v12.c
  src/hll/LoadCG.c
  src/hll/MADLoader.c
  src/hll/MainEXFile.c
  src/hll/MainEXFile_v12.c
  src/hll/MainSurface.c
  src/hll/MamanyoDemo.c
  src/hll/MamanyoSDemo.c
  src/hll/MarmotModelEngine.c
  src/hll/Math.c
  src/hll/MapLoader.c
  src/hll/MenuMsg.c
  src/hll/MonsterInfo.c
  src/hll/MsgLogManager.c
  src/hll/MsgLogViewer.c
  src/hll/MsgSkip.c
  src/hll/MusicSystem.c
  src/hll/NewFont.c
  src/hll/OutputLog.c
  src/hll/P3MapSprite.c
  src/hll/P3SquareSprite.c
  src/hll/PassRegister.c
  src/hll/PastelChime2.c
  src/hll/PartsEngine.c
  src/hll/PixelRestore.c
  src/hll/PlayDemo.c
  src/hll/PlayMovie.c
  src/hll/ReignEngine.c
  src/hll/SACT2.c
  src/hll/SengokuRanceFont.c
  src/hll/SoundFilePlayer.c
  src/hll/Sound2ex.c
  src/hll/StoatSpriteEngine.c
  src/hll/StretchHelper.c
  src/hll/SystemService.c
  src/hll/Sys43VM.c
  src/hll/SystemServiceEx.c
  src/hll/TextSurfaceManager.c
  src/hll/Timer.c
  src/hll/Toushin3Loader.c
  src/hll/vmAnime.c
  src/hll/vmArray.c
  src/hll/vmCG.c
  src/hll/vmChrLoader.c
  src/hll/vmCursor.c
  src/hll/vmDalkGaiden.c
  src/hll/vmData.c
  src/hll/vmDialog.c
  src/hll/vmDrawGauge.c
  src/hll/vmDrawMsg.c
  src/hll/vmDrawNumber.c
  src/hll/vmFile.c
  src/hll/vmGraph.c
  src/hll/vmGraphQuake.c
  src/hll/vmKey.c
  src/hll/vmMapLoader.c
  src/hll/vmMsgLog.c
  src/hll/vmMusic.c
  src/hll/vmSound.c
  src/hll/vmSprite.c
  src/hll/vmString.c
  src/hll/vmSurface.c
  src/hll/vmSystem.c
  src/hll/vmTimer.c
  src/hll/ValueEncryption.c
  src/hll/VSFile.c
  )

if(EMSCRIPTEN)
  target_link_libraries(xsystem4 PRIVATE
    m ${XSYS4_SDL2_TARGET} ${XSYS4_CGLM_TARGET} ${XSYS4_SNDFILE_TARGET} sys4)
else()
  target_link_libraries(xsystem4 PRIVATE
    m ZLIB::ZLIB ${XSYS4_SDL2_TARGET} Freetype::Freetype ${XSYS4_FFI_TARGET} ${XSYS4_CGLM_TARGET} ${XSYS4_SNDFILE_TARGET} sys4)
endif()
if(EMSCRIPTEN)
  # WebGL 2.0 and Emscripten ports are configured via target_link_options above.
elseif(ALICEHUB_IOS)
  target_link_libraries(xsystem4 PRIVATE "-framework OpenGLES" "-framework Foundation")
  install(TARGETS sys4 cglm)
  install(FILES include/xsystem4_main.h include/modifier_api.h DESTINATION include)
elseif(ALICEHUB_OHOS)
  target_link_libraries(xsystem4 PRIVATE GLESv3 hilog_ndk.z)
elseif(NINTENDO_SWITCH)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SWITCH_GLES REQUIRED IMPORTED_TARGET glesv2)
  target_link_libraries(xsystem4 PRIVATE PkgConfig::SWITCH_GLES EGL glapi drm_nouveau stdc++)
  pkg_check_modules(SWITCH_CURL IMPORTED_TARGET libcurl)
  if(SWITCH_CURL_FOUND)
    target_compile_definitions(xsystem4 PRIVATE HAVE_LIBCURL=1)
    target_link_libraries(xsystem4 PRIVATE PkgConfig::SWITCH_CURL ZLIB::ZLIB)
  endif()
elseif(ALICEHUB_MACOS)
  enable_language(OBJC)
  target_sources(xsystem4 PRIVATE src/http_apple.m)
  set_source_files_properties(src/http_apple.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
  target_link_libraries(xsystem4 PRIVATE "-framework OpenGL" "-framework Foundation" PNG::PNG Threads::Threads)
elseif(ALICEHUB_WINDOWS)
  target_link_libraries(xsystem4 PRIVATE
    OpenGL::GL
    PkgConfig::WINDOWS_GLEW
    PNG::PNG
    Iconv::Iconv
    Threads::Threads
    shell32
    ole32
    uuid
    winhttp
    ws2_32)
  install(DIRECTORY fonts shaders DESTINATION share/alicehub/xsystem4)
elseif(ALICEHUB_VITA)
  find_package(Threads REQUIRED)
  target_link_options(xsystem4 PRIVATE -Wl,--gc-sections)
  target_link_libraries(xsystem4 PRIVATE PNG::PNG bz2 ZLIB::ZLIB Threads::Threads m)
elseif(ALICEHUB_LINUX)
  target_link_libraries(xsystem4 PRIVATE PkgConfig::LINUX_GLES PNG::PNG Threads::Threads ${CMAKE_DL_LIBS})
  if(TARGET CURL::libcurl)
    target_compile_definitions(xsystem4 PRIVATE HAVE_LIBCURL=1)
    target_link_libraries(xsystem4 PRIVATE CURL::libcurl)
  endif()
  install(DIRECTORY fonts shaders DESTINATION share/alicehub/xsystem4)
else()
  target_link_libraries(xsystem4 PRIVATE GLESv3)
endif()

target_compile_definitions(xsystem4 PRIVATE HAVE_SDL_CLIPBOARD=1)
target_compile_options(xsystem4 PRIVATE -Wno-unused-parameter)

if(ALICEHUB_OHOS)
  install(TARGETS xsystem4 LIBRARY DESTINATION lib)
else()
  install(TARGETS xsystem4)
endif()
