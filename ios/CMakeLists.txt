cmake_minimum_required(VERSION 3.24)
project(alicehub-ios LANGUAGES C CXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  message(FATAL_ERROR "Use build-native.sh to select an iOS SDK")
endif()
include(ExternalProject)
set(stage "${CMAKE_BINARY_DIR}/stage")
set(common
  -DCMAKE_SYSTEM_NAME=iOS
  -DCMAKE_SYSTEM_PROCESSOR=arm64
  -DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}
  -DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}
  -DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}
  -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
  -DCMAKE_INSTALL_PREFIX=${stage}
  -DCMAKE_STAGING_PREFIX=${stage}
  -DCMAKE_PREFIX_PATH=${stage}
  -DCMAKE_FIND_ROOT_PATH=${stage}
  -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY
  -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DBUILD_SHARED_LIBS=OFF
  -DBUILD_TESTING=OFF
  "-DCMAKE_C_FLAGS_INIT=-ffunction-sections -fdata-sections"
  "-DCMAKE_CXX_FLAGS_INIT=-ffunction-sections -fdata-sections")
function(dependency name url hash)
  ExternalProject_Add(${name} URL ${url} URL_HASH ${hash}
    CMAKE_ARGS ${common} ${ARGN})
endfunction()
dependency(libogg https://github.com/xiph/ogg/releases/download/v1.3.5/libogg-1.3.5.tar.xz SHA1=5a368421a636f7faa4c2f662857cb507dffd7c99)
dependency(xz https://github.com/tukaani-project/xz/releases/download/v5.8.4/xz-5.8.4.tar.xz SHA256=4ce24038fd4221e0d13bc1a2de7a4db56e90b92b3bf75321f6c14be73f65de4b
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF
  -DXZ_TOOL_LZMAINFO=OFF -DXZ_TOOL_SCRIPTS=OFF -DXZ_DOC=OFF -DXZ_NLS=OFF)
dependency(libarchive https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz SHA256=a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF
  -DENABLE_TEST=OFF -DENABLE_OPENSSL=OFF -DENABLE_NETTLE=OFF -DENABLE_MBEDTLS=OFF
  -DENABLE_LIBB2=OFF -DENABLE_LZ4=OFF -DENABLE_LZO=OFF -DENABLE_ZSTD=OFF
  -DENABLE_BZip2=OFF -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF
  -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF -DENABLE_ICONV=OFF
  -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_LZMA=ON -DENABLE_ZLIB=ON)
ExternalProject_Add_StepDependencies(libarchive configure xz)
dependency(mbedtls https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.3/mbedtls-3.6.3.tar.bz2 SHA256=64cd73842cdc05e101172f7b437c65e7312e476206e1dbfd644433d11bc56327
  -DCMAKE_INSTALL_LIBDIR=lib
  -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF
  -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DUSE_STATIC_MBEDTLS_LIBRARY=ON
  -DMBEDTLS_FATAL_WARNINGS=OFF)
dependency(libsmb2 https://github.com/sahlberg/libsmb2/archive/refs/tags/libsmb2-7.0.0.tar.gz SHA256=494c238c7b067781d5ceaa89bb588add88d3e6ad3733fb1f65d296ac23fc5590
  -DLIB_SUFFIX= -DENABLE_EXAMPLES=OFF -DENABLE_UTILS=OFF
  -DENABLE_LIBKRB5=OFF -DENABLE_GSSAPI=OFF -DENABLE_LIBDCERPC=OFF
  -DENABLE_LIBQUIC=OFF -DENABLE_RDMA=OFF -DENABLE_OPENSSL=OFF)
dependency(libnfs https://github.com/sahlberg/libnfs/archive/refs/tags/libnfs-8.0.1.tar.gz SHA256=03653086471ceddd846077151adc6fda9ebc47118010a196e27f4f2e3e5e32f0
  -DCMAKE_INSTALL_LIBDIR=lib -DENABLE_TESTS=OFF -DENABLE_DOCUMENTATION=OFF
  -DENABLE_UTILS=OFF -DENABLE_EXAMPLES=OFF -DENABLE_MULTITHREADING=OFF
  -DENABLE_NFS4_2=ON -DENABLE_TLS=OFF -DCMAKE_DISABLE_FIND_PACKAGE_GSSAPI=TRUE)
dependency(libssh2 https://github.com/libssh2/libssh2/releases/download/libssh2-1.11.1/libssh2-1.11.1.tar.xz SHA256=9954cb54c4f548198a7cbebad248bdc87dd64bd26185708a294b2b50771e3769
  -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_STATIC_LIBS=ON -DBUILD_EXAMPLES=OFF
  -DENABLE_ZLIB_COMPRESSION=OFF -DCRYPTO_BACKEND=mbedTLS
  -DMBEDTLS_INCLUDE_DIR=${stage}/include
  -DMBEDCRYPTO_LIBRARY=${stage}/lib/libmbedcrypto.a)
ExternalProject_Add_StepDependencies(libssh2 configure mbedtls)
ExternalProject_Add(alicehub_sync_transport
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../cmake/sync
  CMAKE_ARGS ${common}
    -DALICEHUB_SYNC_TLS_BACKEND=mbedTLS
    -DALICEHUB_SYNC_BUILD_SHARED=OFF
    -DALICEHUB_SYNC_INSTALL=ON
  BUILD_ALWAYS YES)
ExternalProject_Add_StepDependencies(alicehub_sync_transport configure mbedtls libsmb2 libnfs libssh2)
dependency(libvorbis https://github.com/xiph/vorbis/releases/download/v1.3.7/libvorbis-1.3.7.tar.xz SHA1=0a2dd71a999656b8091506839e8007a61a8fda1f)
ExternalProject_Add_StepDependencies(libvorbis configure libogg)
dependency(libopus https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
  -DCMAKE_INSTALL_LIBDIR=lib
  -DOPUS_BUILD_SHARED_LIBRARY=OFF -DOPUS_BUILD_PROGRAMS=OFF
  -DOPUS_DISABLE_INTRINSICS=ON
  -DOPUS_INSTALL_PKG_CONFIG_MODULE=ON -DOPUS_INSTALL_CMAKE_CONFIG_MODULE=ON)
dependency(libjpeg-turbo https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz SHA1=ba3c0152f14a504018de19c9f62250d8f3351525
  -DCMAKE_PROJECT_INCLUDE=${CMAKE_CURRENT_LIST_DIR}/target-processor.cmake
  -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TOOLS=OFF -DWITH_TESTS=OFF)
dependency(libwebp https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.3.2.tar.gz SHA1=f941661a869df7347d7ca9208acb4e6d41f614de
  -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF
  -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF
  -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF)
dependency(libpng https://download.sourceforge.net/libpng/libpng-1.6.47.tar.xz SHA256=b213cb381fbb1175327bd708a77aab708a05adde7b471bc267bd15ac99893631
  -DPNG_SHARED=OFF -DPNG_FRAMEWORK=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DPNG_ARM_NEON=on)
execute_process(COMMAND xcrun --sdk ${CMAKE_OSX_SYSROOT} --show-sdk-path
  OUTPUT_VARIABLE sdk_path OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set(ffi_target arm64-apple-ios${CMAKE_OSX_DEPLOYMENT_TARGET})
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  string(APPEND ffi_target "-simulator")
endif()
set(ffi_cc "${CMAKE_C_COMPILER} -target ${ffi_target} -isysroot ${sdk_path}")
ExternalProject_Add(libffi
  URL https://github.com/libffi/libffi/releases/download/v3.4.6/libffi-3.4.6.tar.gz
  URL_HASH SHA1=19251dfee520dff42acefe36bfe76d7168071e01
  PATCH_COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/patch-libffi.cmake
  CONFIGURE_COMMAND <SOURCE_DIR>/configure --host=aarch64-apple-darwin
    --prefix=${stage} --with-pic --disable-shared --disable-exec-static-tramp
    --disable-dependency-tracking --disable-builddir
    --disable-multi-os-directory --disable-structs --disable-raw-api --disable-docs
    "CC=${ffi_cc}" "AS=${ffi_cc}" AR=${CMAKE_AR} RANLIB=${CMAKE_RANLIB}
    gcc_cv_as_cfi_pseudo_op=no
  BUILD_COMMAND make -j4 INSTALL_COMMAND make install)
ExternalProject_Add(libsndfile
  URL https://codeload.github.com/kichikuou/libsndfile/tar.gz/be82f4be73c77f1e759bda9dfe1625204441465a
  URL_HASH SHA256=926d146673bb6a9a9c1b600289e911e0f08cdc90bb9c6e54aef3a33c9e9bccb5
  CMAKE_ARGS ${common} -DENABLE_EXTERNAL_LIBS=ON -DENABLE_MPEG=OFF
    -DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF -DENABLE_CPACK=OFF)
ExternalProject_Add_Step(libsndfile alicehub_opus_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/../cmake/patch-libsndfile-opus.cmake
  DEPENDEES patch DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../cmake/patch-libsndfile-opus.cmake)
ExternalProject_Add_StepDependencies(libsndfile configure libvorbis libopus)
dependency(libdeflate https://github.com/ebiggers/libdeflate/releases/download/v1.25/libdeflate-1.25.tar.gz SHA1=7e70557d094b54c3ee16f6c012976dc8d685b22a
  -DLIBDEFLATE_BUILD_SHARED_LIB=OFF -DLIBDEFLATE_GZIP_SUPPORT=OFF -DLIBDEFLATE_BUILD_GZIP=OFF)
dependency(SDL2 https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz SHA1=9403df0573d47f62f2de074b582b87576bb4abbc
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_TESTS=OFF)
ExternalProject_Add_Step(SDL2 alicehub_messagebox_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-messagebox.cmake
  DEPENDEES patch DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-messagebox.cmake)
ExternalProject_Add_Step(SDL2 alicehub_lifecycle_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-lifecycle.cmake
  DEPENDEES patch DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-lifecycle.cmake)
ExternalProject_Add_Step(SDL2 alicehub_uikit_resize_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-uikit-resize.cmake
  DEPENDEES patch DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-uikit-resize.cmake)
dependency(SDL2_mixer https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.1/SDL2_mixer-2.8.1.tar.gz SHA1=b38a337de10b04c51053ca0d17b57c31f5dcdd96
  -DSDL2MIXER_VENDORED=OFF -DSDL2MIXER_DEPS_SHARED=OFF
  -DSDL2MIXER_INSTALL=ON -DSDL2MIXER_SAMPLES=OFF
  -DSDL2MIXER_FLAC=OFF -DSDL2MIXER_GME=OFF -DSDL2MIXER_MOD=OFF
  -DSDL2MIXER_MIDI=OFF -DSDL2MIXER_OPUS=OFF -DSDL2MIXER_WAVPACK=OFF
  -DSDL2MIXER_MP3=ON -DSDL2MIXER_MP3_MINIMP3=ON
  -DSDL2MIXER_VORBIS=VORBISFILE -DSDL2MIXER_VORBIS_VORBISFILE_SHARED=OFF)
ExternalProject_Add_StepDependencies(SDL2_mixer configure SDL2 libogg libvorbis)
ExternalProject_Add(freetype
  GIT_REPOSITORY https://github.com/freetype/freetype.git GIT_TAG VER-2-15-0 GIT_SHALLOW TRUE
  CMAKE_ARGS ${common} -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON
    -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON)
ExternalProject_Add(xsystem4
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../xsystem4
  CMAKE_ARGS ${common} -DALICEHUB_IOS=ON "-DCMAKE_C_FLAGS=-fno-common -ffunction-sections -fdata-sections"
    -DCMAKE_MODULE_PATH=${CMAKE_CURRENT_LIST_DIR}/../cmake
  BUILD_ALWAYS YES)
ExternalProject_Add_StepDependencies(xsystem4 configure
  SDL2 freetype libjpeg-turbo libwebp libpng libffi libsndfile libdeflate)
ExternalProject_Add(xsystem35
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../xsystem35
  CMAKE_ARGS ${common} -DALICEHUB_IOS=ON "-DCMAKE_C_FLAGS=-fno-common -ffunction-sections -fdata-sections"
    -DXSYSTEM35_SDL_VERSION=2
    -DENABLE_DEBUGGER=OFF
    -DCMAKE_MODULE_PATH=${CMAKE_CURRENT_LIST_DIR}/../cmake
  BUILD_ALWAYS YES)
ExternalProject_Add_StepDependencies(xsystem35 configure
  SDL2 SDL2_mixer freetype libwebp)
ExternalProject_Add(system3
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../cmake/system3
  CMAKE_ARGS ${common} -DALICEHUB_IOS=ON
  BUILD_ALWAYS YES)
ExternalProject_Add_StepDependencies(system3 configure SDL2 freetype)

function(isolate_engine name)
  set(object "${stage}/lib/${name}_engine.o")
  set(archive "${stage}/lib/lib${name}_engine.a")
  set(inputs "")
  foreach(library IN LISTS ARGN)
    list(APPEND inputs "${stage}/lib/lib${library}.a")
  endforeach()
  set(exports -Wl,-exported_symbol,_${name}_main)
  set(translation_exports set_ai_callback set_ai_enabled set_text_capture_enabled
      submit_ai_translation poll_captured_text)
  if(name STREQUAL "xsystem4")
    foreach(symbol IN LISTS translation_exports)
      list(APPEND exports -Wl,-exported_symbol,_alicehub_xsystem4_${symbol})
    endforeach()
    list(APPEND exports -Wl,-exported_symbol,_alicehub_ios_prepare_window
      -Wl,-exported_symbol,_alicehub_ios_bind_drawable
      -Wl,-exported_symbol,_alicehub_ios_set_background_hook
      -Wl,-exported_symbol,_alicehub_ios_set_audio_retry_hook
      -Wl,-exported_symbol,_alicehub_ios_set_quit_hook
      -Wl,-exported_symbol,_alicehub_ios_set_gamepad_callbacks
      -Wl,-exported_symbol,_alicehub_ios_gamepad_command
      -Wl,-exported_symbol,_alicehub_ios_gamepad_frame
      -Wl,-exported_symbols_list,${CMAKE_CURRENT_LIST_DIR}/engine-exports.txt)
  elseif(name STREQUAL "xsystem35")
    list(APPEND exports -Wl,-exported_symbol,_xsystem35_modifier_live_state
      -Wl,-exported_symbol,_xsystem35_modifier_get_locks
      -Wl,-exported_symbol,_xsystem35_modifier_set_locks
      -Wl,-exported_symbol,_xsystem35_modifier_apply_action)
    foreach(symbol set_gamepad_config_json set_virtual_stick set_virtual_dpad
        set_virtual_button clear_virtual_inputs save_screenshot
        set_game_speed get_game_speed set_ctrl_skip get_ctrl_skip
        set_audio_mixer get_audio_mixer_json
        set_font_scale get_font_scale set_letter_spacing get_letter_spacing
        set_line_spacing get_line_spacing set_overflow_guard get_overflow_guard
        reload_upscaler ${translation_exports})
      list(APPEND exports -Wl,-exported_symbol,_xsystem35_${symbol})
    endforeach()
  elseif(name STREQUAL "system3")
    foreach(symbol current_game live_state_json set_game_locks get_game_locks
        apply_action request_restart save_screenshot ${translation_exports})
      list(APPEND exports -Wl,-exported_symbol,_alicehub_s3_${symbol})
    endforeach()
  endif()
  add_custom_target(${name}_engine ALL
    COMMAND ${CMAKE_C_COMPILER} -target ${ffi_target} -isysroot ${sdk_path}
      -nostdlib -Wl,-r -Wl,-all_load ${inputs} ${exports} -o ${object}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${archive}
    COMMAND ${CMAKE_AR} qc ${archive} ${object}
    COMMAND ${CMAKE_RANLIB} ${archive}
    BYPRODUCTS ${object} ${archive}
    DEPENDS ${name}
    VERBATIM)
endfunction()
isolate_engine(xsystem4 xsystem4 sys4 cglm)
isolate_engine(xsystem35 xsystem35 src_lib modules)
isolate_engine(system3 system3)
