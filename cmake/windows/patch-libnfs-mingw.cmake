cmake_minimum_required(VERSION 3.18)

# Patch libnfs 8.0.1 win32_compat.h for MinGW-w64 UCRT:
# MinGW <sys/types.h> already defines ssize_t, so avoid macro-aliasing ssize_t to SSIZE_T.
function(replace_exact file_path old_str new_str)
  file(READ "${file_path}" content)
  string(FIND "${content}" "${new_str}" already_pos)
  if(NOT already_pos EQUAL -1)
    return()
  endif()
  string(FIND "${content}" "${old_str}" old_pos)
  if(old_pos EQUAL -1)
    message(FATAL_ERROR "Expected pattern not found in ${file_path}:\n${old_str}")
  endif()
  string(REPLACE "${old_str}" "${new_str}" content "${content}")
  file(WRITE "${file_path}" "${content}")
endfunction()

replace_exact("${SOURCE_DIR}/include/win32/win32_compat.h"
  "#define MSG_DONTWAIT 0\n#define ssize_t SSIZE_T"
  "#define MSG_DONTWAIT 0\n#ifndef __MINGW32__\n#define ssize_t SSIZE_T\n#endif")
