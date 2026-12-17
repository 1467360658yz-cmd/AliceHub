cmake_minimum_required(VERSION 3.16)

# HarmonyOS NEXT (OpenHarmony) patch for sdl2-compat (release-2.32.76):
# - Treat OHOS like ANDROID so OUTPUT_NAME is "SDL2" (producing libSDL2.so directly
#   with DT_SONAME=libSDL2.so when built with -DCMAKE_PLATFORM_NO_VERSIONED_SONAME=1).
# - Skip the UNIX symlink install step that would otherwise try to symlink libSDL2.so
#   onto itself and leave a broken symlink in stage/lib.

if(NOT DEFINED SOURCE_DIR OR NOT EXISTS "${SOURCE_DIR}")
  message(FATAL_ERROR "SOURCE_DIR must point to the extracted sdl2-compat source tree")
endif()

function(sdl2compat_patch_exact file_path desc old_str new_str)
  if(NOT EXISTS "${file_path}")
    message(FATAL_ERROR "Missing sdl2-compat file for patch (${desc}): ${file_path}")
  endif()
  file(READ "${file_path}" content)
  string(FIND "${content}" "${new_str}" already_pos)
  if(NOT already_pos EQUAL -1)
    return()
  endif()
  string(FIND "${content}" "${old_str}" old_pos)
  if(old_pos EQUAL -1)
    message(FATAL_ERROR "Expected sdl2-compat pattern not found (${desc}) in ${file_path}:\n${old_str}")
  endif()
  string(REPLACE "${old_str}" "${new_str}" content "${content}")
  file(WRITE "${file_path}" "${content}")
endfunction()

set(cmakelists "${SOURCE_DIR}/CMakeLists.txt")

sdl2compat_patch_exact("${cmakelists}" "Use unversioned SDL2 OUTPUT_NAME on OHOS"
[=[elseif(UNIX AND NOT ANDROID)
  # !!! FIXME: check OUTPUT_NAME value
  set_target_properties(SDL2 PROPERTIES
    OUTPUT_NAME "SDL2-2.0"
    VERSION "${SDL_SO_VERSION}"
    SOVERSION "${SDL_SO_VERSION_MAJOR}"
  )]=]
[=[elseif(UNIX AND NOT ANDROID AND NOT OHOS)
  # !!! FIXME: check OUTPUT_NAME value
  set_target_properties(SDL2 PROPERTIES
    OUTPUT_NAME "SDL2-2.0"
    VERSION "${SDL_SO_VERSION}"
    SOVERSION "${SDL_SO_VERSION_MAJOR}"
  )]=])

sdl2compat_patch_exact("${cmakelists}" "Skip libSDL2.so symlink creation on OHOS"
[=[  if(UNIX AND NOT ANDROID)
    install(CODE "
      execute_process(COMMAND \"${CMAKE_COMMAND}\" -E create_symlink
        \"lib${SONAME}${SOPOSTFIX}${SOEXT}\" \"libSDL2${SOPOSTFIX}${SOEXT}\"
        WORKING_DIRECTORY \"${CMAKE_CURRENT_BINARY_DIR}\")")
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libSDL2${SOPOSTFIX}${SOEXT} DESTINATION "${CMAKE_INSTALL_LIBDIR}")
  endif()]=]
[=[  if(UNIX AND NOT ANDROID AND NOT OHOS)
    install(CODE "
      execute_process(COMMAND \"${CMAKE_COMMAND}\" -E create_symlink
        \"lib${SONAME}${SOPOSTFIX}${SOEXT}\" \"libSDL2${SOPOSTFIX}${SOEXT}\"
        WORKING_DIRECTORY \"${CMAKE_CURRENT_BINARY_DIR}\")")
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libSDL2${SOPOSTFIX}${SOEXT} DESTINATION "${CMAKE_INSTALL_LIBDIR}")
  endif()]=])
