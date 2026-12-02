function(alicehub_switch_package target romfs)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/launcher.c"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hub/model.c"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hub/fs_util.c"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hub/controller_profile.c"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hub/controller_runtime.c"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hub/runtime_capture.c"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/hub/runtime_menu.c"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/picker_art.c")
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
  target_compile_definitions(${target} PRIVATE ALICEHUB_ENGINE="${target}")
  target_compile_options(${target} PRIVATE -ffunction-sections -fdata-sections)
  target_link_options(${target} PRIVATE -Wl,--gc-sections)
  find_package(PNG REQUIRED)
  find_package(JPEG REQUIRED)
  target_link_libraries(${target} PRIVATE PNG::PNG JPEG::JPEG)

  # Engine NROs do not duplicate AliceHub.nro's shared fonts or catalog artwork;
  # generate only the 256x256 NRO header icon and embed the tiny alicehub.png logo.
  get_filename_component(icon
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../project/app/src/main/res/mipmap-xxxhdpi/ic_launcher_round.png"
    ABSOLUTE)
  get_filename_component(artwork_script
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/generate_artwork.py"
    ABSOLUTE)
  set(nro_icon "${CMAKE_CURRENT_BINARY_DIR}/alicehub-icon.jpg")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${artwork_script}")
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" -c
      "import sys; from pathlib import Path; sys.path.insert(0, sys.argv[1]); import generate_artwork; generate_artwork.render(Path(sys.argv[2]), Path(sys.argv[3]), (256, 256), 12)"
      "${CMAKE_CURRENT_FUNCTION_LIST_DIR}" "${icon}" "${nro_icon}"
    RESULT_VARIABLE icon_result)
  if(NOT icon_result STREQUAL "0")
    message(FATAL_ERROR "Could not generate Switch NRO icon (Python Pillow is required)")
  endif()

  file(REMOVE_RECURSE "${romfs}/artwork")
  configure_file("${icon}" "${romfs}/alicehub.png" COPYONLY)
  dkp_add_asset_target(${target}_romfs "${romfs}")
  dkp_track_assets(${target}_romfs FILES alicehub.png)
  nx_generate_nacp(${target}.nacp NAME "AliceHub - ${target}" AUTHOR "AliceHub" VERSION "1.0.0")
  nx_create_nro(${target} ICON "${nro_icon}" NACP ${target}.nacp ROMFS ${target}_romfs)
endfunction()
