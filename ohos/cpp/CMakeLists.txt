cmake_minimum_required(VERSION 3.16)
project(alicehub_ohos LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(ZLIB REQUIRED)

# Locate libarchive & liblzma from the OHOS staging prefix (built statically)
find_package(LibArchive QUIET)
set(ALICEHUB_ARCHIVE_LIBS "")
set(ALICEHUB_ARCHIVE_INCLUDES "")

if(LibArchive_FOUND AND TARGET LibArchive::LibArchive)
  list(APPEND ALICEHUB_ARCHIVE_LIBS LibArchive::LibArchive)
elseif(LibArchive_FOUND AND LibArchive_LIBRARIES)
  list(APPEND ALICEHUB_ARCHIVE_LIBS ${LibArchive_LIBRARIES})
  if(LibArchive_INCLUDE_DIRS)
    list(APPEND ALICEHUB_ARCHIVE_INCLUDES ${LibArchive_INCLUDE_DIRS})
  endif()
else()
  find_library(ALICEHUB_LIBARCHIVE_PATH
    NAMES archive libarchive.a
    HINTS "${CMAKE_PREFIX_PATH}/lib" "${CMAKE_STAGING_PREFIX}/lib")
  find_path(ALICEHUB_LIBARCHIVE_INCLUDE
    NAMES archive.h
    HINTS "${CMAKE_PREFIX_PATH}/include" "${CMAKE_STAGING_PREFIX}/include")
  if(NOT ALICEHUB_LIBARCHIVE_PATH)
    message(FATAL_ERROR "libarchive not found in CMAKE_PREFIX_PATH='${CMAKE_PREFIX_PATH}'")
  endif()
  list(APPEND ALICEHUB_ARCHIVE_LIBS "${ALICEHUB_LIBARCHIVE_PATH}")
  if(ALICEHUB_LIBARCHIVE_INCLUDE)
    list(APPEND ALICEHUB_ARCHIVE_INCLUDES "${ALICEHUB_LIBARCHIVE_INCLUDE}")
  endif()
endif()

# libarchive.a is built with -DENABLE_LZMA=ON -> link liblzma.a right after libarchive
find_library(ALICEHUB_LIBLZMA_PATH
  NAMES lzma liblzma.a
  HINTS "${CMAKE_PREFIX_PATH}/lib" "${CMAKE_STAGING_PREFIX}/lib")
if(ALICEHUB_LIBLZMA_PATH)
  list(APPEND ALICEHUB_ARCHIVE_LIBS "${ALICEHUB_LIBLZMA_PATH}")
else()
  find_package(LibLZMA QUIET)
  if(TARGET LibLZMA::LibLZMA)
    list(APPEND ALICEHUB_ARCHIVE_LIBS LibLZMA::LibLZMA)
  endif()
endif()

# Built-in CP932/Shift-JIS (s2utbl.h) and GBK (gbk_table.h) lookup tables from libsys4
# so HarmonyOS NEXT (musl libc, which lacks CJK iconv tables) decodes CJK archive names natively.
set(ALICEHUB_LIBSYS4_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../xsystem4/subprojects/libsys4/include")
set(ALICEHUB_LIBSYS4_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../xsystem4/subprojects/libsys4/src")
if(NOT EXISTS "${ALICEHUB_LIBSYS4_INCLUDE_DIR}/system4/s2utbl.h" OR
   NOT EXISTS "${ALICEHUB_LIBSYS4_SRC_DIR}/gbk_table.h")
  message(FATAL_ERROR "Missing libsys4 CJK tables (s2utbl.h / gbk_table.h) under xsystem4/subprojects/libsys4")
endif()

# Optional SDL2 header include dir for exact SDL_Event struct layout (symbols resolved via dlsym)
find_path(ALICEHUB_SDL2_INCLUDE_DIR
  NAMES SDL.h
  PATH_SUFFIXES SDL2
  HINTS "${CMAKE_PREFIX_PATH}/include" "${CMAKE_STAGING_PREFIX}/include")

set(ALICEHUB_SYNC_TLS_BACKEND "mbedTLS" CACHE STRING "" FORCE)
set(ALICEHUB_SYNC_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ALICEHUB_SYNC_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/sync" "${CMAKE_CURRENT_BINARY_DIR}/sync_transport")

add_library(alicehub_ohos SHARED
  alicehub_ohos_napi.cpp
  archive_ohos.c
  ohos_engine_platform.c
)

target_compile_definitions(alicehub_ohos PRIVATE
  ALICEHUB_OHOS
  SDL_MAIN_HANDLED
)

target_include_directories(alicehub_ohos PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${ALICEHUB_LIBSYS4_INCLUDE_DIR}"
  "${ALICEHUB_LIBSYS4_SRC_DIR}"
  ${ALICEHUB_ARCHIVE_INCLUDES}
)

if(ALICEHUB_SDL2_INCLUDE_DIR)
  target_include_directories(alicehub_ohos PRIVATE "${ALICEHUB_SDL2_INCLUDE_DIR}")
endif()

target_link_libraries(alicehub_ohos PRIVATE
  alicehub_sync_transport
  ${ALICEHUB_ARCHIVE_LIBS}
  ZLIB::ZLIB
  ace_napi.z
  hilog_ndk.z
  dl
  m
)

set_target_properties(alicehub_ohos PROPERTIES
  PREFIX "lib"
  OUTPUT_NAME "alicehub_ohos"
)

install(TARGETS alicehub_ohos LIBRARY DESTINATION lib)
