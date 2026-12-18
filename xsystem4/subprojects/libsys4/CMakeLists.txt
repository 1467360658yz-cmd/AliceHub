cmake_minimum_required(VERSION 3.14...4.0)
project(libsys4 LANGUAGES C)
set(CMAKE_C_STANDARD 11)

add_library(sys4 STATIC)

if(EMSCRIPTEN)
  if(CMAKE_STAGING_PREFIX)
    list(PREPEND CMAKE_PREFIX_PATH "${CMAKE_STAGING_PREFIX}")
    list(PREPEND CMAKE_FIND_ROOT_PATH "${CMAKE_STAGING_PREFIX}")
  endif()
  target_compile_options(sys4 PUBLIC -sUSE_ZLIB=1 -sUSE_LIBPNG=1 -sSUPPORT_LONGJMP=wasm)
  target_link_options(sys4 INTERFACE -sUSE_ZLIB=1 -sUSE_LIBPNG=1 -sSUPPORT_LONGJMP=wasm)
  set(ZLIB_DEP "")

  find_library(WASM_TURBOJPEG_LIB NAMES turbojpeg libturbojpeg REQUIRED)
  find_path(WASM_TURBOJPEG_INCLUDE NAMES turbojpeg.h REQUIRED)
  add_library(wasm_turbojpeg INTERFACE)
  target_include_directories(wasm_turbojpeg INTERFACE "${WASM_TURBOJPEG_INCLUDE}")
  target_link_libraries(wasm_turbojpeg INTERFACE "${WASM_TURBOJPEG_LIB}")
  set(TURBOJPEG_DEP wasm_turbojpeg)

  find_library(WASM_WEBP_LIB NAMES webp libwebp REQUIRED)
  find_library(WASM_SHARPYUV_LIB NAMES sharpyuv libsharpyuv)
  find_path(WASM_WEBP_INCLUDE NAMES webp/decode.h REQUIRED)
  add_library(wasm_webp INTERFACE)
  target_include_directories(wasm_webp INTERFACE "${WASM_WEBP_INCLUDE}")
  target_link_libraries(wasm_webp INTERFACE "${WASM_WEBP_LIB}")
  if(WASM_SHARPYUV_LIB)
    target_link_libraries(wasm_webp INTERFACE "${WASM_SHARPYUV_LIB}")
  endif()
  set(WEBP_DEP wasm_webp)
elseif(ALICEHUB_VITA)
  find_package(ZLIB REQUIRED)
  set(ZLIB_DEP ZLIB::ZLIB)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(VITA_WEBP REQUIRED IMPORTED_TARGET libwebp)
  set(WEBP_DEP PkgConfig::VITA_WEBP)
  find_library(VITA_TURBOJPEG_LIB NAMES turbojpeg REQUIRED)
  find_path(VITA_TURBOJPEG_INCLUDE NAMES turbojpeg.h REQUIRED)
  # VitaSDK's static libturbojpeg.a bundles a Z_PREFIX zlib whose z_errmsg collides with libz.a.
  set(VITA_TURBOJPEG_PATCHED "${CMAKE_CURRENT_BINARY_DIR}/libturbojpeg_vita.a")
  execute_process(
    COMMAND "${CMAKE_OBJCOPY}" --redefine-sym z_errmsg=tj_z_errmsg
      "${VITA_TURBOJPEG_LIB}" "${VITA_TURBOJPEG_PATCHED}"
    RESULT_VARIABLE _tj_rc)
  if(NOT _tj_rc EQUAL 0)
    message(FATAL_ERROR "Failed to patch libturbojpeg.a z_errmsg symbol for Vita (${_tj_rc})")
  endif()
  add_library(vita_turbojpeg INTERFACE)
  target_include_directories(vita_turbojpeg INTERFACE "${VITA_TURBOJPEG_INCLUDE}")
  target_link_libraries(vita_turbojpeg INTERFACE "${VITA_TURBOJPEG_PATCHED}")
  set(TURBOJPEG_DEP vita_turbojpeg)
elseif(ALICEHUB_LINUX AND NOT ALICEHUB_MACOS)
  find_package(ZLIB REQUIRED)
  set(ZLIB_DEP ZLIB::ZLIB)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(TURBOJPEG REQUIRED IMPORTED_TARGET libturbojpeg)
  set(TURBOJPEG_DEP PkgConfig::TURBOJPEG)
  pkg_check_modules(LINUX_WEBP REQUIRED IMPORTED_TARGET libwebp)
  set(WEBP_DEP PkgConfig::LINUX_WEBP)
else()
  find_package(ZLIB REQUIRED)
  find_package(libdeflate)
  if (libdeflate_FOUND)
    target_compile_definitions(sys4 PRIVATE HAVE_LIBDEFLATE)
    set(ZLIB_DEP libdeflate::libdeflate_static ZLIB::ZLIB)
  else()
    set(ZLIB_DEP ZLIB::ZLIB)
  endif()

  find_package(libjpeg-turbo REQUIRED)
  set(TURBOJPEG_DEP libjpeg-turbo::turbojpeg-static)
  if(NINTENDO_SWITCH)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SWITCH_WEBP REQUIRED IMPORTED_TARGET libwebp)
    add_library(WebP::webp ALIAS PkgConfig::SWITCH_WEBP)
  else()
    find_package(WebP REQUIRED)
  endif()
  set(WEBP_DEP WebP::webp)
endif()
if(NOT EMSCRIPTEN)
  find_package(PNG REQUIRED)
endif()

find_package(FLEX)
find_package(BISON)

target_compile_definitions(sys4 PRIVATE _DEFAULT_SOURCE)
if (ALICEHUB_OHOS)
  target_compile_definitions(sys4 PRIVATE ALICEHUB_OHOS)
  set_target_properties(sys4 PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
target_include_directories(sys4 PUBLIC include PRIVATE src)

target_sources(sys4 PRIVATE
  src/aar.c
  src/acx.c
  src/afa.c
  src/afa3.c
  src/ain.c
  src/ajp.c
  src/ald.c
  src/alk.c
  src/archive.c
  src/buffer.c
  src/cg.c
  src/dasm.c
  src/dcf.c
  src/dlf.c
  src/ex.c
  src/file.c
  src/flat.c
  src/fnl.c
  src/hashtable.c
  src/ini.c
  src/instructions.c
  src/jpeg.c
  src/mt19937int.c
  src/pcf.c
  src/pms.c
  src/png.c
  src/qnt.c
  src/rou.c
  src/savefile.c
  src/string.c
  src/system.c
  src/tga.c
  src/utfsjis.c
  src/webp.c
  src/zlib.c
  )

FLEX_TARGET(ini_lexer src/ini_lexer.l  ${CMAKE_CURRENT_BINARY_DIR}/ini_lexer.yy.c)
BISON_TARGET(ini_parser src/ini_parser.y ${CMAKE_CURRENT_BINARY_DIR}/ini_parser.tab.c
  DEFINES_FILE ${CMAKE_CURRENT_BINARY_DIR}/ini_parser.tab.h)
ADD_FLEX_BISON_DEPENDENCY(ini_lexer ini_parser)

target_include_directories(sys4 PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_sources(sys4 PRIVATE
  ${FLEX_ini_lexer_OUTPUTS}
  ${BISON_ini_parser_OUTPUTS}
  )

if(EMSCRIPTEN)
  target_link_libraries(sys4 PRIVATE m ${TURBOJPEG_DEP} ${WEBP_DEP})
else()
  target_link_libraries(sys4 PRIVATE
    m ${ZLIB_DEP} ${TURBOJPEG_DEP} ${WEBP_DEP} PNG::PNG)
endif()

if (ANDROID)
  target_link_libraries(sys4 PRIVATE log)
elseif (ALICEHUB_OHOS)
  target_link_libraries(sys4 PRIVATE hilog_ndk.z)
endif()
if (APPLE)
  target_link_libraries(sys4 PRIVATE "-framework CoreFoundation")
endif()
if (NOT WIN32 AND NOT ANDROID AND NOT APPLE AND NOT NINTENDO_SWITCH AND NOT EMSCRIPTEN AND NOT ALICEHUB_OHOS)
  find_package(Threads REQUIRED)
  target_link_libraries(sys4 PUBLIC Threads::Threads)
endif()
