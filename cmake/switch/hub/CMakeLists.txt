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
find_package(LibArchive REQUIRED)
if(ALICEHUB_LINUX)
  find_package(SDL2 REQUIRED)
  find_package(LibXml2 REQUIRED)
  find_package(CURL REQUIRED)
  find_package(Threads REQUIRED)
else()
  find_package(LibXml2 CONFIG REQUIRED)
endif()

add_executable(AliceHub app.c features.c install_transaction.c library.c details.c settings.c model.c progress.c
  support_files.c support_storage.c support_text.c support_ui.c ../picker_art.c)
if(ALICEHUB_LINUX)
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
target_include_directories(AliceHub PRIVATE "${xsystem4_dir}/include" "${libsys4_dir}/include" ${LIBXML2_INCLUDE_DIRS})
target_sources(AliceHub PRIVATE instance_actions.c instances.c)
add_library(AliceHub_save_codec STATIC save_codec.c "${xsystem4_dir}/src/savedata.c")
target_include_directories(AliceHub_save_codec PRIVATE "${xsystem4_dir}/include" "${libsys4_dir}/include")
target_compile_options(AliceHub_save_codec PRIVATE -ffunction-sections -fdata-sections)
target_compile_definitions(AliceHub_save_codec PRIVATE
  atomic_save_open=hub_codec_atomic_save_open
  atomic_save_commit=hub_codec_atomic_save_commit
  atomic_save_abort=hub_codec_atomic_save_abort)
target_link_libraries(AliceHub_save_codec PRIVATE ZLIB::ZLIB)
target_sources(AliceHub PRIVATE save_manager.c save_store.c)
target_link_options(AliceHub PRIVATE -Wl,--gc-sections)
target_link_libraries(AliceHub PRIVATE AliceHub_save_codec)
set_target_properties(AliceHub AliceHub_save_codec PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)

execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
  RESULT_VARIABLE git_status OUTPUT_VARIABLE git_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
string(LENGTH "${git_commit}" git_commit_length)
if(NOT git_status EQUAL 0 OR NOT git_commit_length EQUAL 40 OR NOT git_commit MATCHES "^[0-9a-f]+$")
  set(git_commit "unknown")
endif()
target_compile_definitions(AliceHub PRIVATE ALICEHUB_GIT_COMMIT="${git_commit}")
target_sources(AliceHub PRIVATE update_check.c update_screen.c)
target_sources(AliceHub PRIVATE fs_util.c)
target_sources(AliceHub PRIVATE import_screen.c local_import.c import_zip.c import_iso.c import_fdi.c)

set(online_root "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(online_android "${online_root}/project/app/src/main")
set(online_kotlin "${online_android}/java/io/github/kichikuou/xsystem4")
set(online_catalog "${CMAKE_CURRENT_BINARY_DIR}/online_catalog.inc")
add_custom_command(OUTPUT "${online_catalog}"
  COMMAND Python3::Interpreter "${CMAKE_CURRENT_LIST_DIR}/generate_online_catalog.py"
    "${online_root}" "${online_catalog}"
  DEPENDS generate_online_catalog.py "${online_kotlin}/GameCatalog.kt"
    "${online_kotlin}/OnlineInstaller.kt" "${online_android}/res/values/strings.xml"
  VERBATIM)
target_sources(AliceHub PRIVATE online.c online_download.c online_install.c online_manifest.c
  "${online_catalog}")
target_sources(AliceHub PRIVATE mods_screen.c mods_catalog.c mods_install.c)
target_include_directories(AliceHub PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

set(fonts "${CMAKE_CURRENT_LIST_DIR}/../../../xsystem4/fonts")
set(support_repo "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(unlock_zip "${CMAKE_CURRENT_LIST_DIR}/../../../project/app/src/main/res/raw/full_unlock_saves.zip")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${unlock_zip}")
include(../Artwork.cmake)

if(ALICEHUB_LINUX)
  target_compile_definitions(AliceHub PRIVATE
    ALICEHUB_LINUX
    ALICEHUB_HUB_APP
    ALICEHUB_APP_VERSION="${ALICEHUB_APP_VERSION}")
  if(TARGET SDL2::SDL2)
    set(hub_sdl2_target SDL2::SDL2)
  else()
    target_include_directories(AliceHub PRIVATE ${SDL2_INCLUDE_DIRS})
    set(hub_sdl2_target ${SDL2_LIBRARIES})
  endif()
  if(TARGET LibXml2::LibXml2)
    set(hub_xml2_target LibXml2::LibXml2)
  else()
    set(hub_xml2_target ${LIBXML2_LIBRARIES})
  endif()
  target_link_libraries(AliceHub PRIVATE
    ${hub_sdl2_target}
    Freetype::Freetype
    PNG::PNG
    JPEG::JPEG
    ${hub_xml2_target}
    CURL::libcurl
    LibArchive::LibArchive
    ZLIB::ZLIB
    Threads::Threads
    m)

  if(DEFINED ALICEHUB_LINUX_ASSETS_DIR)
    set(linux_assets "${ALICEHUB_LINUX_ASSETS_DIR}")
  else()
    set(linux_assets "${CMAKE_CURRENT_BINARY_DIR}/share/alicehub")
  endif()
  file(MAKE_DIRECTORY "${linux_assets}/fonts" "${linux_assets}/soundfonts" "${linux_assets}/support")
  foreach(asset VL-Gothic-Regular.ttf HanaMinA.ttf VL-Gothic-Regular.license HanaMinA.license)
    configure_file("${fonts}/${asset}" "${linux_assets}/fonts/${asset}" COPYONLY)
  endforeach()
  foreach(asset MTLc3m.ttf mincho.ttf)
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
  file(ARCHIVE_EXTRACT INPUT "${unlock_zip}" DESTINATION "${linux_assets}/save-unlock")
  configure_file("${support_repo}/xsystem4/COPYING" "${linux_assets}/support/xsystem4.txt" COPYONLY)
  configure_file("${support_repo}/xsystem4/subprojects/libsys4/COPYING" "${linux_assets}/support/libsys4.txt" COPYONLY)
  configure_file("${support_repo}/xsystem35/COPYING" "${linux_assets}/support/xsystem35.txt" COPYONLY)
  foreach(asset MTLc3m.txt mincho.txt nanojpeg.txt microui.txt)
    configure_file("${support_repo}/xsystem35/licenses/${asset}" "${linux_assets}/support/${asset}" COPYONLY)
  endforeach()
  foreach(doc /usr/share/doc/libxml2/copyright /usr/share/doc/libxml2-dev/copyright)
    if(EXISTS "${doc}")
      configure_file("${doc}" "${linux_assets}/support/libxml2.txt" COPYONLY)
      break()
    endif()
  endforeach()
  foreach(doc /usr/share/doc/libopus0/copyright /usr/share/doc/libopus-dev/copyright)
    if(EXISTS "${doc}")
      configure_file("${doc}" "${linux_assets}/support/libopus.txt" COPYONLY)
      break()
    endif()
  endforeach()
  alicehub_switch_artwork(AliceHub "${linux_assets}")
else()
  target_link_libraries(AliceHub PRIVATE Freetype::Freetype PNG::PNG JPEG::JPEG ${LIBXML2_LIBRARIES} ZLIB::ZLIB)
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
  configure_file("${CMAKE_CURRENT_LIST_DIR}/../../../project/app/src/main/res/mipmap-xxxhdpi/ic_launcher_round.png"
    "${romfs}/alicehub.png" COPYONLY)
  file(ARCHIVE_EXTRACT INPUT "${unlock_zip}" DESTINATION "${romfs}/save-unlock")
  configure_file("${support_repo}/xsystem4/COPYING" "${romfs}/support/xsystem4.txt" COPYONLY)
  configure_file("${support_repo}/xsystem4/subprojects/libsys4/COPYING" "${romfs}/support/libsys4.txt" COPYONLY)
  configure_file("${support_repo}/xsystem35/COPYING" "${romfs}/support/xsystem35.txt" COPYONLY)
  foreach(asset MTLc3m.txt mincho.txt nanojpeg.txt microui.txt)
    configure_file("${support_repo}/xsystem35/licenses/${asset}" "${romfs}/support/${asset}" COPYONLY)
  endforeach()
  configure_file("${LIBXML2_INSTALL_PREFIX}/share/doc/libxml2-${LIBXML2_VERSION_STRING}/Copyright"
    "${romfs}/support/libxml2.txt" COPYONLY)
  alicehub_switch_artwork(AliceHub "${romfs}")
  dkp_add_asset_target(AliceHub_romfs "${romfs}")
  dkp_track_assets(AliceHub_romfs FILES alicehub.png fonts/VL-Gothic-Regular.ttf
    fonts/VL-Gothic-Regular.license fonts/HanaMinA.ttf.gz fonts/HanaMinA.license
    save-unlock/GlobalSave.asd save-unlock/Collection.asd save-unlock/AFCGMode.asd save-unlock/AFBGMMode.asd
    support/xsystem4.txt support/libsys4.txt support/xsystem35.txt support/MTLc3m.txt
    support/mincho.txt support/nanojpeg.txt support/microui.txt support/libxml2.txt ${alicehub_artwork_assets})
  dkp_install_assets(AliceHub_romfs DESTINATION support TARGETS libopus_license)
  nx_generate_nacp(AliceHub.nacp NAME "AliceHub" AUTHOR "AliceHub" VERSION "1.0.0")
  nx_create_nro(AliceHub ICON "${alicehub_nro_icon}" NACP AliceHub.nacp ROMFS AliceHub_romfs)
  add_custom_target(AliceHub_artifact ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${artifacts}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/AliceHub.nro" "${artifacts}/AliceHub.nro"
    DEPENDS AliceHub_nro)
endif()
