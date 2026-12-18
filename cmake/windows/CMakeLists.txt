cmake_minimum_required(VERSION 3.18...4.0)
project(AliceHubWindows LANGUAGES C CXX)

if(NOT WIN32)
  message(FATAL_ERROR "cmake/windows/CMakeLists.txt must be configured for Windows (e.g. MSYS2 UCRT64).")
endif()

set(ALICEHUB_LINUX ON CACHE BOOL "Enable desktop Hub/engine runtime integration" FORCE)
set(ALICEHUB_WINDOWS ON CACHE BOOL "Build native Windows x64 AliceHub" FORCE)
set(XSYSTEM35_SDL_VERSION 2 CACHE STRING "SDL major version for xsystem35" FORCE)
set(ENABLE_DEBUGGER OFF CACHE BOOL "Disable xsystem35 debugger in desktop bundle" FORCE)
option(ALICEHUB_BUILD_SDL_HUB "Build SDL desktop hub" ON)

# Enable 64-bit off_t / stat / fseeko / ftello on MinGW-w64 so >2 GiB game archives import cleanly.
add_compile_definitions(_FILE_OFFSET_BITS=64)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(Freetype REQUIRED)
if(ALICEHUB_BUILD_SDL_HUB)
  find_package(CURL REQUIRED)
endif()
find_package(LibArchive REQUIRED)
find_package(OpenGL REQUIRED)
find_package(Iconv REQUIRED)

find_package(SDL2 QUIET)
if(NOT TARGET SDL2::SDL2)
  pkg_check_modules(WIN_SDL2 REQUIRED IMPORTED_TARGET sdl2)
  add_library(SDL2::SDL2 ALIAS PkgConfig::WIN_SDL2)
endif()

# Prepare the Win32 resource script embedding UTF-8 + PerMonitorV2 DPI manifest
# (and alicehub.ico when building the SDL desktop hub).
set(alicehub_manifest "${CMAKE_CURRENT_LIST_DIR}/alicehub.manifest")
set(alicehub_engine_rc "${CMAKE_CURRENT_BINARY_DIR}/alicehub_engine.rc")
file(WRITE "${alicehub_engine_rc}"
  "1 24 \"${alicehub_manifest}\"\n")

if(ALICEHUB_BUILD_SDL_HUB)
  set(alicehub_icon_png "${CMAKE_CURRENT_LIST_DIR}/../../project/app/src/main/res/mipmap-xxxhdpi/ic_launcher_round.png")
  set(alicehub_icon_ico "${CMAKE_CURRENT_BINARY_DIR}/alicehub.ico")
  set(alicehub_rc "${CMAKE_CURRENT_BINARY_DIR}/alicehub.rc")

  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/make-ico.py"
      "${alicehub_icon_png}" "${alicehub_icon_ico}"
    RESULT_VARIABLE ico_rc)
  if(NOT ico_rc EQUAL 0)
    message(FATAL_ERROR "Failed to generate ${alicehub_icon_ico} from ${alicehub_icon_png}")
  endif()

  file(WRITE "${alicehub_rc}"
    "1 ICON \"${alicehub_icon_ico}\"\n"
    "1 24 \"${alicehub_manifest}\"\n")
endif()

# Build the Hub (when enabled) and all three native engines into a unified install tree.
if(ALICEHUB_BUILD_SDL_HUB)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../switch/hub" "${CMAKE_CURRENT_BINARY_DIR}/hub")
endif()
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem4" "${CMAKE_CURRENT_BINARY_DIR}/xsystem4")
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem35" "${CMAKE_CURRENT_BINARY_DIR}/xsystem35")
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../system3" "${CMAKE_CURRENT_BINARY_DIR}/system3")

# Embed icon + UTF-8/DPI manifest into AliceHub (when enabled), and UTF-8/DPI manifest into
# engines (xsystem35 already compiles its own win/resources.rc).
if(ALICEHUB_BUILD_SDL_HUB)
  target_sources(AliceHub PRIVATE "${alicehub_rc}")
endif()
target_sources(xsystem4 PRIVATE "${alicehub_engine_rc}")
target_sources(system3 PRIVATE "${alicehub_engine_rc}")

# Session-local Win32 runtime control & modifier IPC mailbox for System 4, System 3.5, and System 1-3.
foreach(engine xsystem4 xsystem35 system3)
  target_sources(${engine} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/game_modifier_win32.c")
endforeach()
target_sources(system3 PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}/game_modifier_system3_bridge.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/../../xsystem35/src/cJSON.c")
target_compile_definitions(xsystem4 PRIVATE ALICEHUB_MODIFIER_SYSTEM4)
target_compile_definitions(xsystem35 PRIVATE ALICEHUB_MODIFIER_SYSTEM35)
target_compile_definitions(system3 PRIVATE ALICEHUB_MODIFIER_SYSTEM3)

# Build GUI executables without flashing a console window when launched from Explorer.
set(_win32_gui_targets xsystem4 xsystem35 system3)
if(ALICEHUB_BUILD_SDL_HUB)
  list(APPEND _win32_gui_targets AliceHub)
endif()
set_target_properties(${_win32_gui_targets} PROPERTIES
  WIN32_EXECUTABLE TRUE)

# Ensure AliceHub (when enabled), shared runtime assets, and xsystem4 are installed into the portable tree.
if(ALICEHUB_BUILD_SDL_HUB)
  install(TARGETS AliceHub xsystem4 RUNTIME DESTINATION bin)
  install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/hub/share/alicehub/"
    DESTINATION share/alicehub
    PATTERN "mincho.ttf" EXCLUDE)
else()
  get_filename_component(_win_repo_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
  include("${_win_repo_root}/cmake/Licenses.cmake")
  set(_win_staged_share "${CMAKE_CURRENT_BINARY_DIR}/staged-share/alicehub")
  file(MAKE_DIRECTORY
    "${_win_staged_share}/fonts"
    "${_win_staged_share}/soundfonts"
    "${_win_staged_share}/support")
  foreach(_asset VL-Gothic-Regular.ttf HanaMinA.ttf VL-Gothic-Regular.license HanaMinA.license)
    configure_file("${_win_repo_root}/xsystem4/fonts/${_asset}" "${_win_staged_share}/fonts/${_asset}" COPYONLY)
  endforeach()
  configure_file("${_win_repo_root}/xsystem35/fonts/MTLc3m.ttf" "${_win_staged_share}/fonts/MTLc3m.ttf" COPYONLY)
  configure_file("${_win_repo_root}/xsystem35/soundfonts/TimGM6mb.sf2" "${_win_staged_share}/soundfonts/TimGM6mb.sf2" COPYONLY)
  alicehub_stage_common_repo_licenses("${_win_repo_root}" "${_win_staged_share}/support" _win_common_licenses)
  set(_tp "${_win_repo_root}/licenses/third_party")
  foreach(_lic
      SDL.txt SDL2_mixer.txt minimp3.txt dr_flac.txt cglm.txt freetype.txt
      libarchive.txt xz.txt zlib.txt bzip2.txt zstd.txt libffi.txt
      libjpeg-turbo.txt libogg.txt libopus.txt libpng.txt libsndfile.txt
      libvorbis.txt libwebp.txt flac.txt brotli.txt)
    configure_file("${_tp}/${_lic}" "${_win_staged_share}/support/${_lic}" COPYONLY)
  endforeach()
  install(TARGETS xsystem4 RUNTIME DESTINATION bin)
  install(DIRECTORY "${_win_staged_share}/"
    DESTINATION share/alicehub
    PATTERN "mincho.ttf" EXCLUDE)
endif()

# Isolated Windows integration test binary (excluded from default install/package).
set(hub_src_dir "${CMAKE_CURRENT_LIST_DIR}/../switch/hub")
add_executable(test_windows_ops EXCLUDE_FROM_ALL
  test-windows-ops.c
  test-windows-input.c
  "${hub_src_dir}/controller_profile.c"
  "${hub_src_dir}/controller_runtime.c"
  "${hub_src_dir}/fs_util.c"
  "${hub_src_dir}/platform_win32.c"
  "${hub_src_dir}/install_transaction.c"
  "${hub_src_dir}/local_import.c"
  "${hub_src_dir}/import_zip.c"
  "${hub_src_dir}/import_iso.c"
  "${hub_src_dir}/import_fdi.c"
  "${hub_src_dir}/model.c"
  "${hub_src_dir}/online_install.c"
  "${hub_src_dir}/online_manifest.c"
  "${hub_src_dir}/update_check.c"
  "${CMAKE_CURRENT_LIST_DIR}/../../xsystem4/src/cJSON.c")
target_compile_definitions(test_windows_ops PRIVATE
  ALICEHUB_LINUX
  ALICEHUB_WINDOWS
  SDL_MAIN_HANDLED
  WIN32_LEAN_AND_MEAN
  NOMINMAX)
target_include_directories(test_windows_ops PRIVATE
  "${hub_src_dir}"
  "${CMAKE_CURRENT_LIST_DIR}/../switch"
  "${CMAKE_CURRENT_LIST_DIR}/../../xsystem4/include"
  "${CMAKE_CURRENT_LIST_DIR}/../../xsystem4/subprojects/libsys4/include")
target_link_libraries(test_windows_ops PRIVATE
  SDL2::SDL2
  LibArchive::LibArchive
  ZLIB::ZLIB
  Iconv::Iconv
  Threads::Threads
  shell32 ole32 uuid ws2_32 crypt32 bcrypt)
set_target_properties(test_windows_ops PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
