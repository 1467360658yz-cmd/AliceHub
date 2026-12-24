# libalicehub-desktop-core: the UI-free modules of the shared C Hub (cmake/switch/hub) compiled
# as a static library for the Qt desktop client. Upstream sources are used in place, unmodified.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(PkgConfig REQUIRED)
find_package(CURL REQUIRED)
find_package(LibArchive REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)

set(HUB_DIR "${ALICEHUB_REPO_ROOT}/cmake/switch/hub")
set(XS4_DIR "${ALICEHUB_REPO_ROOT}/xsystem4")
set(LIBSYS4_DIR "${XS4_DIR}/subprojects/libsys4")
set(ANDROID_MAIN "${ALICEHUB_REPO_ROOT}/project/app/src/main")
set(KOTLIN_DIR "${ANDROID_MAIN}/java/io/github/kichikuou/xsystem4")

# Online catalog (same generator as the Switch/Linux hub)
set(ONLINE_CATALOG "${CMAKE_CURRENT_BINARY_DIR}/online_catalog.inc")
add_custom_command(OUTPUT "${ONLINE_CATALOG}"
  COMMAND Python3::Interpreter "${HUB_DIR}/generate_online_catalog.py" "${ALICEHUB_REPO_ROOT}" "${ONLINE_CATALOG}"
  DEPENDS "${HUB_DIR}/generate_online_catalog.py" "${KOTLIN_DIR}/GameCatalog.kt"
          "${KOTLIN_DIR}/OnlineInstaller.kt" "${ANDROID_MAIN}/res/values/strings.xml"
          "${ANDROID_MAIN}/res/values-zh/strings.xml" "${ANDROID_MAIN}/res/values-ja/strings.xml"
  VERBATIM)

# PC-compatible save codec (identical setup to cmake/switch/hub/CMakeLists.txt)
add_library(alicehub_desktop_save_codec STATIC "${HUB_DIR}/save_codec.c" "${XS4_DIR}/src/savedata.c")
target_include_directories(alicehub_desktop_save_codec PRIVATE "${HUB_DIR}" "${XS4_DIR}/include" "${LIBSYS4_DIR}/include")
target_compile_definitions(alicehub_desktop_save_codec PRIVATE ALICEHUB_LINUX
  atomic_save_open=hub_codec_atomic_save_open
  atomic_save_commit=hub_codec_atomic_save_commit
  atomic_save_abort=hub_codec_atomic_save_abort)
target_compile_options(alicehub_desktop_save_codec PRIVATE -ffunction-sections -fdata-sections -w)
target_link_libraries(alicehub_desktop_save_codec PRIVATE ZLIB::ZLIB)

set(HUB_CORE_SOURCES
  model.c fs_util.c instances.c install_transaction.c
  local_import.c import_zip.c import_iso.c import_fdi.c
  save_storage.c save_store.c save_presets.c allcg_saves.c
  online_manifest.c online_download.c online_install.c
  mods_catalog.c mods_install.c update_check.c webdav_sync.c
  controller_profile.c support_files.c support_text.c platform_linux.c)
list(TRANSFORM HUB_CORE_SOURCES PREPEND "${HUB_DIR}/")

set(LIBSYS4_SOURCES ain buffer file hashtable instructions mt19937int savefile string system utfsjis zlib)
list(TRANSFORM LIBSYS4_SOURCES PREPEND "${LIBSYS4_DIR}/src/")
list(TRANSFORM LIBSYS4_SOURCES APPEND ".c")

add_library(alicehub_desktop_libsys4 STATIC ${LIBSYS4_SOURCES} "${XS4_DIR}/src/cJSON.c")
target_include_directories(alicehub_desktop_libsys4 PUBLIC "${XS4_DIR}/include" "${LIBSYS4_DIR}/include")
target_compile_options(alicehub_desktop_libsys4 PRIVATE -ffunction-sections -fdata-sections -w)
target_link_libraries(alicehub_desktop_libsys4 PUBLIC ZLIB::ZLIB m)
target_link_libraries(alicehub_desktop_save_codec PUBLIC alicehub_desktop_libsys4)

set_source_files_properties("${XS4_DIR}/src/modifier.c" PROPERTIES COMPILE_DEFINITIONS "MODIFIER_OFFLINE_ONLY;ALICEHUB_DESKTOP_POSIX")

# Shared multi-protocol save sync transport (SMB2/3, SFTP, FTP/FTPS, NFSv3/v4)
add_subdirectory("${ALICEHUB_REPO_ROOT}/cmake/sync" "${CMAKE_CURRENT_BINARY_DIR}/sync_transport")

add_library(alicehub_desktop_core STATIC
  ${HUB_CORE_SOURCES}
  "${XS4_DIR}/src/modifier.c"
  "${ONLINE_CATALOG}" desktop_shim.c desktop_core.h)
set_target_properties(alicehub_desktop_core alicehub_desktop_save_codec alicehub_desktop_libsys4 PROPERTIES C_STANDARD 11 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON)
target_include_directories(alicehub_desktop_core
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${HUB_DIR}" "${XS4_DIR}/include" "${LIBSYS4_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${HUB_DIR}/.." "${XS4_DIR}/src")
# ALICEHUB_HUB_APP enables the hub-only half of platform_linux.c (sha256, CA bundle, locale, engine
# lookup); the three HubApp UI hooks it references are provided by desktop_shim.c.
target_compile_definitions(alicehub_desktop_core PUBLIC ALICEHUB_LINUX ALICEHUB_HAS_SYNC_TRANSPORT=1 PRIVATE ALICEHUB_HUB_APP _GNU_SOURCE
  ALICEHUB_APP_VERSION="${PROJECT_VERSION}" ALICEHUB_GIT_COMMIT="${ALICEHUB_GIT_COMMIT}" ALICEHUB_GIT_TIMESTAMP=0LL)
target_compile_options(alicehub_desktop_core PRIVATE -ffunction-sections -fdata-sections -w)
target_link_libraries(alicehub_desktop_core
  PUBLIC alicehub_desktop_save_codec alicehub_desktop_libsys4 alicehub_sync_transport CURL::libcurl LibArchive::LibArchive ZLIB::ZLIB Threads::Threads PkgConfig::SDL2 m)
target_link_options(alicehub_desktop_core INTERFACE -Wl,--gc-sections)
