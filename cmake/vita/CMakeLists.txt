cmake_minimum_required(VERSION 3.18)

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

project(AliceHubVita LANGUAGES C CXX)

if(NOT VITA)
  message(FATAL_ERROR "Configure with -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake")
endif()

include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
include(FetchContent)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

# Dead-strip unused sections to keep SELF binaries lean within Vita RAM budgets,
# wrap opendir() to fix VitaSDK newlib setting ENOTDIR on missing directories,
# wrap statvfs() to fix VitaSDK libc.a missing `return 0;` (which broke Online Install free-space checks),
# wrap getaddrinfo() to serialize VitaSDK's non-reentrant gethostbyname() across threads,
# wrap inet_pton() to return POSIX 0 (not -1) for hostnames so libcurl 8.17 sends TLS SNI,
# wrap pthread_rwlock_* with a zero-kernel-object C11 atomic RWLock so OpenSSL CA bundle
# parsing never exhausts PS Vita's per-process SceKernelSema cap (7 semaphores per rwlock in libpthread.a),
# and wrap newlib's printf cores to support C99 %z/%t/%j/%hh length modifiers.
add_compile_options(-ffunction-sections -fdata-sections)
add_compile_definitions(PATH_MAX=4096)
add_link_options(
  -Wl,--gc-sections
  -Wl,--wrap=opendir
  -Wl,--wrap=statvfs
  -Wl,--wrap=getaddrinfo
  -Wl,--wrap=inet_pton
  -Wl,--wrap=pthread_rwlock_init
  -Wl,--wrap=pthread_rwlock_destroy
  -Wl,--wrap=pthread_rwlock_rdlock
  -Wl,--wrap=pthread_rwlock_tryrdlock
  -Wl,--wrap=pthread_rwlock_wrlock
  -Wl,--wrap=pthread_rwlock_trywrlock
  -Wl,--wrap=pthread_rwlock_timedrdlock
  -Wl,--wrap=pthread_rwlock_timedwrlock
  -Wl,--wrap=pthread_rwlock_unlock
  -Wl,--wrap=_vfprintf_r
  -Wl,--wrap=_svfprintf_r)
set(THREADS_PREFER_PTHREAD_FLAG FALSE CACHE BOOL "" FORCE)

# Shared flags consumed by hub, xsystem4, xsystem35, and system3 subprojects.
set(ALICEHUB_VITA ON CACHE BOOL "Build AliceHub and bundled engines for PlayStation Vita" FORCE)
set(ALICEHUB_LINUX ON CACHE BOOL "Use SDL2 Hub/runtime path shared with Steam Deck" FORCE)
set(XSYSTEM35_SDL_VERSION "2" CACHE STRING "SDL major version" FORCE)
set(ENABLE_DEBUGGER OFF CACHE BOOL "Disable xsystem35 built-in debugger" FORCE)
set(CGLM_SHARED OFF CACHE BOOL "" FORCE)
set(CGLM_STATIC ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

set(VITA_APP_NAME "AliceHub")
set(VITA_TITLEID "ALHB00001")
set(VITA_VERSION "01.00")

set(ALICEHUB_APP_VERSION "" CACHE STRING "AliceHub application version string")
if(NOT ALICEHUB_APP_VERSION)
  execute_process(
    COMMAND git rev-parse --short=7 HEAD
    WORKING_DIRECTORY "${REPO_ROOT}"
    RESULT_VARIABLE _vita_git_rc
    OUTPUT_VARIABLE _vita_git_ver
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
  if(_vita_git_rc EQUAL 0 AND _vita_git_ver)
    set(ALICEHUB_APP_VERSION "${_vita_git_ver}" CACHE STRING "AliceHub application version string" FORCE)
  else()
    set(ALICEHUB_APP_VERSION "dev" CACHE STRING "AliceHub application version string" FORCE)
  endif()
endif()
message(STATUS "AliceHub PS Vita build version: ${ALICEHUB_APP_VERSION}")

# Resolve Mozilla CA bundle for HTTPS (libcurl + OpenSSL on PS Vita has no OS cert store)
set(VITA_CA_SRC "" CACHE FILEPATH "Path to Mozilla CA certificate bundle (cacert.pem) for PS Vita HTTPS/WebDAV")
if(NOT VITA_CA_SRC OR NOT EXISTS "${VITA_CA_SRC}")
  set(VITA_CA_SRC "")
  foreach(_ca_candidate
      "/etc/ssl/certs/ca-certificates.crt"
      "/etc/pki/tls/certs/ca-bundle.crt"
      "$ENV{VITASDK}/arm-vita-eabi/share/curl/cacert.pem")
    if(EXISTS "${_ca_candidate}")
      set(VITA_CA_SRC "${_ca_candidate}")
      break()
    endif()
  endforeach()
endif()
if(NOT VITA_CA_SRC OR NOT EXISTS "${VITA_CA_SRC}")
  message(FATAL_ERROR "No CA certificate bundle (cacert.pem) found for PS Vita HTTPS/WebDAV; install ca-certificates or pass -DVITA_CA_SRC=/path/to/cacert.pem")
endif()

set(VITA_EMBED_CACERT_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/embed_cacert.py")
set(VITA_CACERT_BUNDLE_C "${CMAKE_BINARY_DIR}/vita_cacert_bundle.c")
add_custom_command(
  OUTPUT "${VITA_CACERT_BUNDLE_C}"
  COMMAND "${Python3_EXECUTABLE}" "${VITA_EMBED_CACERT_SCRIPT}"
    --in "${VITA_CA_SRC}"
    --out "${VITA_CACERT_BUNDLE_C}"
  DEPENDS "${VITA_EMBED_CACERT_SCRIPT}" "${VITA_CA_SRC}"
  COMMENT "Embedding Mozilla CA bundle into AliceHub ELF (${VITA_CA_SRC})"
  VERBATIM)

add_library(AliceHub_vita_cacert STATIC "${VITA_CACERT_BUNDLE_C}")

# Stage Hub assets directly into vpk_stage/assets/
set(VPK_STAGE "${CMAKE_BINARY_DIR}/vpk_stage")
set(VPK_ASSETS "${VPK_STAGE}/assets")
set(VPK_SCE_SYS "${VPK_STAGE}/sce_sys")
set(ALICEHUB_LINUX_ASSETS_DIR "${VPK_ASSETS}" CACHE PATH "Staged asset dir for PS Vita VPK" FORCE)

# Subprojects (Hub + 3 engines)
add_subdirectory("${REPO_ROOT}/cmake/switch/hub" "${CMAKE_BINARY_DIR}/hub")
target_link_libraries(AliceHub PRIVATE AliceHub_vita_cacert)
target_compile_definitions(AliceHub PRIVATE ALICEHUB_VITA_EMBEDDED_CACERT=1)
add_subdirectory("${REPO_ROOT}/xsystem4" "${CMAKE_BINARY_DIR}/xsystem4")
add_subdirectory("${REPO_ROOT}/xsystem35" "${CMAKE_BINARY_DIR}/xsystem35")
add_subdirectory("${REPO_ROOT}/cmake/system3" "${CMAKE_BINARY_DIR}/system3")

# libvitaGL.a uses C++ stdlib; link all executables with arm-vita-eabi-g++ so libstdc++ trails all static libs.
set_target_properties(AliceHub xsystem4 xsystem35 system3 PROPERTIES LINKER_LANGUAGE CXX)

# Guarantee >= 64 KiB of virtual-address slack between PT_LOAD segment 0 and segment 1
# so vita-elf-create never hits "Cannot allocate N bytes for SCE data at end of segment 0;
# segment 1 overlaps" when code size lands near a 64 KiB page boundary.
set(VITA_SCE_GAP_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/make_sce_gap_ld.py")
set(VITA_SCE_GAP_LD "${CMAKE_BINARY_DIR}/vita_sce_gap.x")
set(_vita_ld "${CMAKE_LINKER}")
if(NOT _vita_ld OR NOT EXISTS "${_vita_ld}")
  set(_vita_ld "$ENV{VITASDK}/bin/arm-vita-eabi-ld")
endif()
execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${VITA_SCE_GAP_SCRIPT}"
    --ld "${_vita_ld}"
    --out "${VITA_SCE_GAP_LD}"
  RESULT_VARIABLE _vita_gap_rc
  OUTPUT_VARIABLE _vita_gap_out
  ERROR_VARIABLE _vita_gap_err)
if(NOT _vita_gap_rc EQUAL 0)
  message(FATAL_ERROR "Failed to generate PS Vita SCE headroom linker script (${_vita_ld}): ${_vita_gap_err}")
endif()
foreach(_vita_bin AliceHub xsystem4 xsystem35 system3)
  target_link_options(${_vita_bin} PRIVATE "-Wl,-T,${VITA_SCE_GAP_LD}")
endforeach()

# Intercept exit() and _exit() in bundled engines so exit() still runs all atexit() /
# __cxa_atexit handlers before chain-loading back to app0:/eboot.bin, even when C++
# static constructors fill newlib's 32-entry static atexit() table (e.g. system3).
foreach(_vita_eng xsystem4 xsystem35 system3)
  target_link_options(${_vita_eng} PRIVATE -Wl,--wrap=exit -Wl,--wrap=_exit)
endforeach()

# Convert all 4 ARM ELF executables into compressed UNSAFE Sony SELF binaries
# (UNSAFE grants ux0: full filesystem access and sceAppMgrLoadExec for multi-SELF launches).
# Done directly with VITA_ELF_CREATE / VITA_MAKE_FSELF so subdirectory target paths work reliably.
function(alicehub_vita_create_self out_name target)
  set(_velf "${CMAKE_BINARY_DIR}/${target}.velf")
  set(_self "${CMAKE_BINARY_DIR}/${out_name}")
  add_custom_command(
    OUTPUT "${_velf}"
    COMMAND "${VITA_ELF_CREATE}" "$<TARGET_FILE:${target}>" "${_velf}"
    DEPENDS "${target}"
    COMMENT "Converting ${target} ELF to ${_velf}"
    VERBATIM)
  add_custom_command(
    OUTPUT "${_self}"
    COMMAND "${VITA_MAKE_FSELF}" -c "${_velf}" "${_self}"
    DEPENDS "${_velf}"
    COMMENT "Creating UNSAFE compressed SELF ${out_name}"
    VERBATIM)
endfunction()

alicehub_vita_create_self(eboot.bin AliceHub)
alicehub_vita_create_self(xsystem4.self xsystem4)
alicehub_vita_create_self(xsystem35.self xsystem35)
alicehub_vita_create_self(system3.self system3)

# Locate system3 fetched resources (mda) for runtime staging
get_directory_property(SYSTEM3_SOURCE_DIR
  DIRECTORY "${REPO_ROOT}/cmake/system3"
  DEFINITION system3_source_SOURCE_DIR)

set(VITA_ICON_SRC "${REPO_ROOT}/project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png")
set(VITA_LIVEAREA_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/generate_livearea.py")

set(_stage_cmds
  COMMAND ${CMAKE_COMMAND} -E make_directory
    "${VPK_ASSETS}/fonts"
    "${VPK_ASSETS}/soundfonts"
    "${VPK_ASSETS}/support"
    "${VPK_ASSETS}/xsystem4/shaders"
    "${VPK_ASSETS}/system3/mda"
    "${VPK_SCE_SYS}/livearea/contents"

  # xsystem4 shaders
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${VPK_ASSETS}/xsystem4/shaders"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${REPO_ROOT}/xsystem4/shaders" "${VPK_ASSETS}/xsystem4/shaders"

  # system3 mda (fonts are shared from assets/fonts/MTLc3m.ttf via ALICEHUB_SYSTEM3_DATA_DIR)
  COMMAND ${CMAKE_COMMAND} -E remove_directory "${VPK_ASSETS}/system3/mda"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${SYSTEM3_SOURCE_DIR}/resources/mda" "${VPK_ASSETS}/system3/mda"

  # Generate LiveArea 8-bit indexed PNGs + template.xml
  COMMAND "${Python3_EXECUTABLE}" "${VITA_LIVEAREA_SCRIPT}"
    --icon "${VITA_ICON_SRC}"
    --out-dir "${VPK_SCE_SYS}"
)

list(APPEND _stage_cmds
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VITA_CA_SRC}" "${VPK_ASSETS}/cacert.pem")

# Also copy system3 fetched licenses into support/
set(_sys3_lic_dir "${CMAKE_BINARY_DIR}/system3/licenses")
foreach(_lic_pair
    "system3-sdl2;system3-sdl2.txt"
    "ymfm;ymfm.txt"
    "SDL2_ttf;SDL2_ttf.txt"
    "dr_mp3;dr_mp3.txt"
    "stb_vorbis;stb_vorbis.txt")
  list(GET _lic_pair 0 _src_lic)
  list(GET _lic_pair 1 _dst_lic)
  list(APPEND _stage_cmds
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_sys3_lic_dir}/${_src_lic}" "${VPK_ASSETS}/support/${_dst_lic}")
endforeach()

add_custom_target(vita_stage_assets
  ${_stage_cmds}
  DEPENDS AliceHub xsystem4 xsystem35 system3 "${VITA_LIVEAREA_SCRIPT}" "${VITA_ICON_SRC}"
  COMMENT "Staging PS Vita VPK assets and LiveArea artwork"
  VERBATIM)

# Generate param.sfo with ATTRIBUTE2=12 (enables ~109 MiB extended memory mode on PS Vita)
set(VITA_PARAM_SFO "${CMAKE_BINARY_DIR}/param.sfo")
add_custom_command(
  OUTPUT "${VITA_PARAM_SFO}"
  COMMAND "${VITA_MKSFOEX}"
    -d ATTRIBUTE2=12
    -s TITLE_ID=${VITA_TITLEID}
    -s APP_VER=${VITA_VERSION}
    "${VITA_APP_NAME}"
    "${VITA_PARAM_SFO}"
  DEPENDS "${CMAKE_BINARY_DIR}/eboot.bin"
  COMMENT "Generating PS Vita param.sfo (TITLE_ID=${VITA_TITLEID}, extended memory enabled)"
  VERBATIM)

# Pack single multi-SELF VPK containing eboot.bin + 3 engine SELFs + assets + LiveArea
set(VITA_VPK_OUT "${CMAKE_BINARY_DIR}/AliceHub.vpk")
add_custom_command(
  OUTPUT "${VITA_VPK_OUT}"
  COMMAND "${VITA_PACK_VPK}"
    -s "${VITA_PARAM_SFO}"
    -b "${CMAKE_BINARY_DIR}/eboot.bin"
    -a "${CMAKE_BINARY_DIR}/xsystem4.self=xsystem4.self"
    -a "${CMAKE_BINARY_DIR}/xsystem35.self=xsystem35.self"
    -a "${CMAKE_BINARY_DIR}/system3.self=system3.self"
    -a "${VPK_SCE_SYS}/icon0.png=sce_sys/icon0.png"
    -a "${VPK_SCE_SYS}/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png"
    -a "${VPK_SCE_SYS}/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png"
    -a "${VPK_SCE_SYS}/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml"
    -a "${VPK_ASSETS}=assets"
    "${VITA_VPK_OUT}"
  DEPENDS
    "${VITA_PARAM_SFO}"
    "${CMAKE_BINARY_DIR}/eboot.bin"
    "${CMAKE_BINARY_DIR}/xsystem4.self"
    "${CMAKE_BINARY_DIR}/xsystem35.self"
    "${CMAKE_BINARY_DIR}/system3.self"
    vita_stage_assets
  COMMENT "Packing multi-SELF PlayStation Vita VPK (${VITA_VPK_OUT})"
  VERBATIM)

add_custom_target(AliceHub_vpk ALL DEPENDS "${VITA_VPK_OUT}")
