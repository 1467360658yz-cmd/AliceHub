cmake_minimum_required(VERSION 3.18)

# Patch libsmb2 7.0.0 for MinGW-w64 (MSYS2 UCRT64) GCC builds:
# - libsmb2 checks _WINDOWS in libsmb2.h/compat.c/socket.c, which MSVC sets but MinGW does not;
# - compat.h declares C99 non-static inline writev/readv and redeclares getpid();
# - CMakeLists.txt adds MSVC ws2_32.lib and NEED_GETPID (MinGW already provides getpid()).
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

replace_exact("${SOURCE_DIR}/include/smb2/libsmb2.h"
  "#if defined(_WINDOWS)\n#ifdef __USE_WINSOCK__"
  "#if defined(_WINDOWS) || defined(__MINGW32__)\n#ifdef __USE_WINSOCK__")

replace_exact("${SOURCE_DIR}/include/smb2/libsmb2.h"
  "#if defined(_WINDOWS) || defined(_XBOX)\ntypedef SOCKET t_socket;"
  "#if defined(_WINDOWS) || defined(__MINGW32__) || defined(_XBOX)\ntypedef SOCKET t_socket;")

replace_exact("${SOURCE_DIR}/lib/compat.c"
  "#if defined(_WINDOWS) || defined(_XBOX)\n#include <errno.h>\n#include <stdlib.h>\n\n#ifdef _WINDOWS"
  "#if defined(_WINDOWS) || defined(__MINGW32__) || defined(_XBOX)\n#include <errno.h>\n#include <stdlib.h>\n\n#if defined(_WINDOWS) || defined(__MINGW32__)")

replace_exact("${SOURCE_DIR}/lib/compat.h"
  "\ninline int writev("
  "\nstatic inline int writev(")

replace_exact("${SOURCE_DIR}/lib/compat.h"
  "\ninline int readv("
  "\nstatic inline int readv(")

replace_exact("${SOURCE_DIR}/lib/compat.h"
  "int getlogin_r(char *buf, size_t size);\n\nint getpid();"
  "int getlogin_r(char *buf, size_t size);\n\n#ifndef __MINGW32__\nint getpid();\n#endif")

replace_exact("${SOURCE_DIR}/lib/socket.c"
  "#if defined(_WINDOWS) || defined(_XBOX)\n                if (err == WSANOTINITIALISED)"
  "#if defined(_WINDOWS) || defined(__MINGW32__) || defined(_XBOX)\n                if (err == WSANOTINITIALISED)")

replace_exact("${SOURCE_DIR}/lib/libsmb2.c"
  "#if defined(_WIN32) || defined(_XBOX) || defined(__AROS__)\n#include \"asprintf.h\""
  "#if (defined(_WIN32) && !defined(__MINGW32__)) || defined(_XBOX) || defined(__AROS__)\n#include \"asprintf.h\"")

replace_exact("${SOURCE_DIR}/CMakeLists.txt"
  "    if(CMAKE_SYSTEM_NAME MATCHES Windows)\n      list(APPEND CORE_LIBRARIES ws2_32.lib)\n      add_definitions(-DWIN32_LEAN_AND_MEAN -D_CRT_SECURE_NO_WARNINGS -DHAVE_LINGER -DNEED_GETLOGIN_R -DNEED_GETPID -DNEED_RANDOM -DNEED_SRANDOM)"
  "    if(CMAKE_SYSTEM_NAME MATCHES Windows)\n      if(MINGW)\n        list(APPEND CORE_LIBRARIES ws2_32)\n        add_definitions(-DWIN32_LEAN_AND_MEAN -D_CRT_SECURE_NO_WARNINGS -DHAVE_LINGER -DNEED_GETLOGIN_R -DNEED_RANDOM -DNEED_SRANDOM)\n      else()\n        list(APPEND CORE_LIBRARIES ws2_32.lib)\n        add_definitions(-DWIN32_LEAN_AND_MEAN -D_CRT_SECURE_NO_WARNINGS -DHAVE_LINGER -DNEED_GETLOGIN_R -DNEED_GETPID -DNEED_RANDOM -DNEED_SRANDOM)\n      endif()")
