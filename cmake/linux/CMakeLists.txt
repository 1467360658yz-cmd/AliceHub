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

# Flag consumed by hub, xsystem4, xsystem35, and system3 subprojects.
set(ALICEHUB_LINUX ON CACHE BOOL "Build AliceHub and bundled engines for Linux desktop" FORCE)
set(XSYSTEM35_SDL_VERSION "2" CACHE STRING "SDL major version (2 or 3)" FORCE)
set(ENABLE_DEBUGGER OFF CACHE BOOL "Disable xsystem35 built-in debugger" FORCE)
set(CGLM_SHARED OFF CACHE BOOL "Build cglm as a static library" FORCE)
set(CGLM_STATIC ON CACHE BOOL "Build cglm as a static library" FORCE)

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

# Build AliceHub launcher and all 3 bundled AliceSoft engines.
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../switch/hub" hub)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem4" xsystem4)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../xsystem35" xsystem35)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../system3" system3)

# Locate system3-sdl2 fetched source directory for bundled mda/ and fonts/.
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

file(GLOB _artwork_icons CONFIGURE_DEPENDS "${ANDROID_MAIN_DIR}/res/drawable-nodpi/ic_game_*.png")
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

alicehub_linux_find_license(LIBXML2_LICENSE_FILE "libxml2.txt"
  "libxml2 is licensed under the MIT License (https://gitlab.gnome.org/GNOME/libxml2)."
  "/usr/share/doc/libxml2/copyright"
  "/usr/share/doc/libxml2-dev/copyright"
  "/usr/share/licenses/libxml2/Copyright"
  "/usr/share/licenses/libxml2/LICENSE")

alicehub_linux_find_license(LIBOPUS_LICENSE_FILE "libopus.txt"
  "Opus / libopus is licensed under the 3-clause BSD License (https://opus-codec.org/license/)."
  "/usr/share/doc/libopus0/copyright"
  "/usr/share/doc/libopus-dev/copyright"
  "/usr/share/licenses/opus/COPYING"
  "/usr/share/licenses/libopus/COPYING")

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

  # Fonts (xsystem4 + xsystem35)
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
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBXML2_LICENSE_FILE}" "${APPDIR_SHARE}/support/libxml2.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LIBOPUS_LICENSE_FILE}" "${APPDIR_SHARE}/support/libopus.txt"

  # Engine runtime assets (xsystem4 shaders, system3 mda + fonts)
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/xsystem4/shaders"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${REPO_ROOT}/xsystem4/shaders" "${APPDIR_SHARE}/xsystem4/shaders"
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/system3/mda"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${SYSTEM3_SOURCE_DIR}/resources/mda" "${APPDIR_SHARE}/system3/mda"
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${APPDIR_SHARE}/system3/fonts"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${SYSTEM3_SOURCE_DIR}/resources/fonts" "${APPDIR_SHARE}/system3/fonts"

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
