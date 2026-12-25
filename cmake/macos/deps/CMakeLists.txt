cmake_minimum_required(VERSION 3.24)
project(alicehub-macos-deps LANGUAGES C CXX)

include(ExternalProject)
include(ProcessorCount)
ProcessorCount(NCPU)
if(NOT NCPU OR NCPU EQUAL 0)
  set(NCPU 4)
endif()
option(ALICEHUB_BUILD_BISON "Build GNU Bison from source" ON)
set(stage "${CMAKE_BINARY_DIR}/stage")
set(target_arch "${CMAKE_OSX_ARCHITECTURES}")
if(NOT target_arch)
  set(target_arch "${CMAKE_HOST_SYSTEM_PROCESSOR}")
endif()
if(NOT target_arch STREQUAL "arm64" AND NOT target_arch STREQUAL "x86_64")
  message(FATAL_ERROR "Unsupported macOS architecture: ${target_arch}")
endif()
set(jpeg_simd_args "")
if(target_arch STREQUAL "x86_64")
  # Look up NASM/YASM before ignoring Homebrew/local prefixes (host build tool only).
  find_program(ALICEHUB_NASM NAMES nasm yasm PATHS /opt/homebrew/bin /usr/local/bin)
  if(ALICEHUB_NASM)
    set(jpeg_simd_args -DCMAKE_ASM_NASM_COMPILER=${ALICEHUB_NASM} -DCMAKE_ASM_NASM_OBJECT_FORMAT=macho64)
  else()
    set(jpeg_simd_args -DWITH_SIMD=OFF)
  endif()
endif()
if(target_arch STREQUAL "arm64")
  set(png_simd_args -DPNG_ARM_NEON=on)
  set(ffi_host aarch64-apple-darwin)
else()
  set(png_simd_args -DPNG_ARM_NEON=off)
  set(ffi_host x86_64-apple-darwin)
endif()
set(CMAKE_IGNORE_PREFIX_PATH "/opt/homebrew;/usr/local")
set(common
  -DCMAKE_SYSTEM_NAME=Darwin
  -DCMAKE_SYSTEM_PROCESSOR=${target_arch}
  -DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}
  -DCMAKE_OSX_ARCHITECTURES=${target_arch}
  -DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}
  -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
  -DCMAKE_INSTALL_PREFIX=${stage}
  -DCMAKE_STAGING_PREFIX=${stage}
  "-DCMAKE_IGNORE_PREFIX_PATH=/opt/homebrew|/usr/local"
  -DCMAKE_PREFIX_PATH=${stage}
  -DCMAKE_FIND_ROOT_PATH=${stage}
  -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH
  -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DBUILD_SHARED_LIBS=OFF
  -DBUILD_TESTING=OFF)
function(dependency name url hash)
  ExternalProject_Add(${name} URL ${url} URL_HASH ${hash} LIST_SEPARATOR |
    CMAKE_ARGS ${common} ${ARGN})
endfunction()
dependency(libogg https://github.com/xiph/ogg/releases/download/v1.3.5/libogg-1.3.5.tar.xz SHA256=c4d91be36fc8e54deae7575241e03f4211eb102afb3fc0775fbbc1b740016705)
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
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../../cmake/sync
  LIST_SEPARATOR |
  CMAKE_ARGS ${common}
    -DALICEHUB_SYNC_TLS_BACKEND=mbedTLS
    -DALICEHUB_SYNC_BUILD_SHARED=OFF
    -DALICEHUB_SYNC_INSTALL=ON
  BUILD_ALWAYS YES)
ExternalProject_Add_StepDependencies(alicehub_sync_transport configure mbedtls libsmb2 libnfs libssh2)
dependency(libvorbis https://github.com/xiph/vorbis/releases/download/v1.3.7/libvorbis-1.3.7.tar.xz SHA256=b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b)
ExternalProject_Add_StepDependencies(libvorbis configure libogg)
dependency(libopus https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
  -DCMAKE_INSTALL_LIBDIR=lib
  -DOPUS_BUILD_SHARED_LIBRARY=OFF -DOPUS_BUILD_PROGRAMS=OFF
  -DOPUS_DISABLE_INTRINSICS=ON
  -DOPUS_INSTALL_PKG_CONFIG_MODULE=ON -DOPUS_INSTALL_CMAKE_CONFIG_MODULE=ON)
dependency(libjpeg-turbo https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz SHA256=9564c72b1dfd1d6fe6274c5f95a8d989b59854575d4bbee44ade7bc17aa9bc93
  ${jpeg_simd_args}
  -DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TOOLS=OFF -DWITH_TESTS=OFF)
dependency(libwebp https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.3.2.tar.gz SHA256=2a499607df669e40258e53d0ade8035ba4ec0175244869d1025d460562aa09b4
  -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF
  -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF
  -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF)
dependency(libpng https://download.sourceforge.net/libpng/libpng-1.6.47.tar.xz SHA256=b213cb381fbb1175327bd708a77aab708a05adde7b471bc267bd15ac99893631
  -DPNG_SHARED=OFF -DPNG_FRAMEWORK=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF ${png_simd_args})
execute_process(COMMAND xcrun --sdk ${CMAKE_OSX_SYSROOT} --show-sdk-path
  OUTPUT_VARIABLE sdk_path OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set(ffi_target ${target_arch}-apple-macos${CMAKE_OSX_DEPLOYMENT_TARGET})
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  string(APPEND ffi_target "-simulator")
endif()
set(ffi_cc "${CMAKE_C_COMPILER} -target ${ffi_target} -isysroot ${sdk_path}")
ExternalProject_Add(libffi
  URL https://github.com/libffi/libffi/releases/download/v3.4.6/libffi-3.4.6.tar.gz
  URL_HASH SHA256=b0dea9df23c863a7a50e825440f3ebffabd65df1497108e5d437747843895a4e
  CONFIGURE_COMMAND <SOURCE_DIR>/configure --host=${ffi_host}
    --prefix=${stage} --with-pic --disable-shared --disable-exec-static-tramp
    --disable-dependency-tracking --disable-builddir
    --disable-multi-os-directory --disable-structs --disable-raw-api --disable-docs
    "CC=${ffi_cc}" "AS=${ffi_cc}" AR=${CMAKE_AR} RANLIB=${CMAKE_RANLIB}
    gcc_cv_as_cfi_pseudo_op=no
  BUILD_COMMAND make -j${NCPU} INSTALL_COMMAND make install)
ExternalProject_Add(libsndfile
  URL https://codeload.github.com/kichikuou/libsndfile/tar.gz/be82f4be73c77f1e759bda9dfe1625204441465a
  URL_HASH SHA256=926d146673bb6a9a9c1b600289e911e0f08cdc90bb9c6e54aef3a33c9e9bccb5
  LIST_SEPARATOR | CMAKE_ARGS ${common} -DENABLE_EXTERNAL_LIBS=ON -DENABLE_MPEG=OFF
    -DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF -DENABLE_CPACK=OFF)
ExternalProject_Add_Step(libsndfile alicehub_opus_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/../../patch-libsndfile-opus.cmake
  DEPENDEES patch DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../../patch-libsndfile-opus.cmake)
ExternalProject_Add_StepDependencies(libsndfile configure libvorbis libopus)
dependency(libdeflate https://github.com/ebiggers/libdeflate/releases/download/v1.25/libdeflate-1.25.tar.gz SHA256=fed5cd22f00f30cc4c2e5329f94e2b8a901df9fa45ee255cb70e2b0b42344477
  -DLIBDEFLATE_BUILD_SHARED_LIB=OFF -DLIBDEFLATE_GZIP_SUPPORT=OFF -DLIBDEFLATE_BUILD_GZIP=OFF)
dependency(SDL2 https://github.com/libsdl-org/SDL/releases/download/release-2.30.9/SDL2-2.30.9.tar.gz SHA256=24b574f71c87a763f50704bbb630cbe38298d544a1f890f099a4696b1d6beba4
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_TESTS=OFF)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
ExternalProject_Add_Step(SDL2 alicehub_audio_patch
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-audio.py <SOURCE_DIR>
  DEPENDEES patch DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/patch-sdl-audio.py)
dependency(SDL2_mixer https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.1/SDL2_mixer-2.8.1.tar.gz SHA256=cb760211b056bfe44f4a1e180cc7cb201137e4d1572f2002cc1be728efd22660
  -DSDL2MIXER_VENDORED=OFF -DSDL2MIXER_DEPS_SHARED=OFF
  -DSDL2MIXER_INSTALL=ON -DSDL2MIXER_SAMPLES=OFF
  -DSDL2MIXER_FLAC=OFF -DSDL2MIXER_GME=OFF -DSDL2MIXER_MOD=OFF
  -DSDL2MIXER_MIDI=OFF -DSDL2MIXER_OPUS=OFF -DSDL2MIXER_WAVPACK=OFF
  -DSDL2MIXER_MP3=ON -DSDL2MIXER_MP3_MINIMP3=ON
  -DSDL2MIXER_VORBIS=STB)
ExternalProject_Add_StepDependencies(SDL2_mixer configure SDL2 libogg libvorbis)
ExternalProject_Add(freetype
  URL https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-15-0
  URL_HASH SHA256=87c7f1f8699b91e89f773f7dcfa505b044e1dae67f62a55d4e29c3afdcac4fb8
  LIST_SEPARATOR | CMAKE_ARGS ${common} -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON
    -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_PNG=ON -DFT_DISABLE_HVF=ON)
# macOS ships Bison 2.3; the engine grammar requires modern Bison.
if(ALICEHUB_BUILD_BISON)
  ExternalProject_Add(bison
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    URL https://ftp.gnu.org/gnu/bison/bison-3.8.2.tar.xz
    URL_HASH SHA256=9bba0214ccf7f1079c5d59210045227bcf619519840ebfa80cd3849cff5a5bf2
    CONFIGURE_COMMAND <SOURCE_DIR>/configure --prefix=${stage} --disable-nls
    BUILD_COMMAND make -j${NCPU} INSTALL_COMMAND make install)
endif()
