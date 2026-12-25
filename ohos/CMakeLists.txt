cmake_minimum_required(VERSION 3.24)

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

project(alicehub-ohos LANGUAGES C CXX)

if(NOT OHOS AND NOT CMAKE_SYSTEM_NAME STREQUAL "OHOS")
  message(FATAL_ERROR "Use ohos/build-native.sh to configure with the HarmonyOS CMake toolchain (ohos.toolchain.cmake)")
endif()

include(ExternalProject)
include(ProcessorCount)

if(NOT OHOS_ARCH)
  set(OHOS_ARCH "arm64-v8a")
endif()
if(NOT OHOS_COMPATIBLE_SDK_VERSION)
  set(OHOS_COMPATIBLE_SDK_VERSION "16")
endif()

ProcessorCount(OHOS_NPROC)
if(NOT OHOS_NPROC OR OHOS_NPROC EQUAL 0)
  set(OHOS_NPROC 4)
endif()

set(stage "${CMAKE_BINARY_DIR}/stage")

set(COMMON_CMAKE_ARGS
  -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
  -DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
  -DOHOS_ARCH=${OHOS_ARCH}
  -DOHOS_STL=c++_static
  -DOHOS_COMPATIBLE_SDK_VERSION=${OHOS_COMPATIBLE_SDK_VERSION}
  -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
  -DCMAKE_INSTALL_PREFIX=${stage}
  -DCMAKE_STAGING_PREFIX=${stage}
  -DCMAKE_INSTALL_LIBDIR=lib
  -DCMAKE_PREFIX_PATH=${stage}
  -DCMAKE_FIND_ROOT_PATH=${stage}
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DCMAKE_PLATFORM_NO_VERSIONED_SONAME=1
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DCMAKE_POLICY_DEFAULT_CMP0057=NEW
  -DBUILD_SHARED_LIBS=OFF
  -DBUILD_TESTING=OFF
  "-DCMAKE_C_FLAGS_INIT=-ffunction-sections -fdata-sections"
  "-DCMAKE_CXX_FLAGS_INIT=-ffunction-sections -fdata-sections"
  "-DCMAKE_SHARED_LINKER_FLAGS_INIT=-Wl,--gc-sections -Wl,--exclude-libs,ALL"
)

function(ohos_dependency name url hash)
  ExternalProject_Add(${name}
    URL ${url}
    URL_HASH ${hash}
    CMAKE_ARGS ${COMMON_CMAKE_ARGS} ${ARGN}
  )
endfunction()

# ---------------------------------------------------------------------------
# Static third-party dependencies (sysroot already provides zlib, GLESv3, EGL,
# ohaudio, hilog_ndk.z, ace_napi.z, ace_ndk.z, ability_runtime, rawfile.z)
# ---------------------------------------------------------------------------

ohos_dependency(libogg
  https://github.com/xiph/ogg/releases/download/v1.3.5/libogg-1.3.5.tar.xz
  SHA1=5a368421a636f7faa4c2f662857cb507dffd7c99)

ohos_dependency(libvorbis
  https://github.com/xiph/vorbis/releases/download/v1.3.7/libvorbis-1.3.7.tar.xz
  SHA1=0a2dd71a999656b8091506839e8007a61a8fda1f)
ExternalProject_Add_StepDependencies(libvorbis configure libogg)

ohos_dependency(libopus
  https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz
  SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
  -DOPUS_BUILD_SHARED_LIBRARY=OFF
  -DOPUS_BUILD_PROGRAMS=OFF
  -DOPUS_BUILD_TESTING=OFF
  -DOPUS_DISABLE_INTRINSICS=ON
  -DOPUS_INSTALL_PKG_CONFIG_MODULE=ON
  -DOPUS_INSTALL_CMAKE_CONFIG_MODULE=ON)

ohos_dependency(libjpeg-turbo
  https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz
  SHA1=ba3c0152f14a504018de19c9f62250d8f3351525
  -DENABLE_SHARED=OFF
  -DENABLE_STATIC=ON
  -DWITH_SIMD=ON
  -DWITH_TOOLS=OFF
  -DWITH_TESTS=OFF)

ohos_dependency(libwebp
  https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.3.2.tar.gz
  SHA1=f941661a869df7347d7ca9208acb4e6d41f614de
  -DWEBP_BUILD_ANIM_UTILS=OFF
  -DWEBP_BUILD_CWEBP=OFF
  -DWEBP_BUILD_DWEBP=OFF
  -DWEBP_BUILD_GIF2WEBP=OFF
  -DWEBP_BUILD_IMG2WEBP=OFF
  -DWEBP_BUILD_VWEBP=OFF
  -DWEBP_BUILD_WEBPINFO=OFF
  -DWEBP_BUILD_WEBPMUX=OFF
  -DWEBP_BUILD_EXTRAS=OFF
  -DWEBP_BUILD_WEBP_JS=OFF)

set(OHOS_TARGET "${CMAKE_C_COMPILER_TARGET}")
if(NOT OHOS_TARGET)
  set(OHOS_TARGET "aarch64-linux-ohos")
endif()

ohos_dependency(libpng
  https://download.sourceforge.net/libpng/libpng-1.6.47.tar.xz
  SHA256=b213cb381fbb1175327bd708a77aab708a05adde7b471bc267bd15ac99893631
  "-DCMAKE_C_FLAGS=--target=${OHOS_TARGET} -ffunction-sections -fdata-sections"
  -DPNG_SHARED=OFF
  -DPNG_FRAMEWORK=OFF
  -DPNG_TESTS=OFF
  -DPNG_TOOLS=OFF
  -DPNG_ARM_NEON=on)

# libffi (autotools cross-compile using OHOS LLVM toolchain, W^X safe with closures disabled)
get_filename_component(OHOS_LLVM_BIN "${CMAKE_C_COMPILER}" DIRECTORY)
set(FFI_TARGET "${OHOS_TARGET}")
set(FFI_CC "${CMAKE_C_COMPILER} --target=${FFI_TARGET} --sysroot=${CMAKE_SYSROOT}")
set(FFI_LDFLAGS "--target=${FFI_TARGET} --sysroot=${CMAKE_SYSROOT} -fuse-ld=lld")
set(FFI_AR "${CMAKE_AR}")
if(NOT FFI_AR)
  set(FFI_AR "${OHOS_LLVM_BIN}/llvm-ar")
endif()
set(FFI_RANLIB "${CMAKE_RANLIB}")
if(NOT FFI_RANLIB)
  set(FFI_RANLIB "${OHOS_LLVM_BIN}/llvm-ranlib")
endif()
set(FFI_STRIP "${CMAKE_STRIP}")
if(NOT FFI_STRIP)
  set(FFI_STRIP "${OHOS_LLVM_BIN}/llvm-strip")
endif()
set(FFI_LD "${OHOS_LLVM_BIN}/ld.lld")

ExternalProject_Add(libffi
  URL https://github.com/libffi/libffi/releases/download/v3.4.6/libffi-3.4.6.tar.gz
  URL_HASH SHA1=19251dfee520dff42acefe36bfe76d7168071e01
  PATCH_COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/../ios/patch-libffi.cmake
  CONFIGURE_COMMAND <SOURCE_DIR>/configure
    --host=aarch64-linux-musl
    --prefix=${stage}
    --with-pic
    --disable-shared
    --disable-exec-static-tramp
    --disable-dependency-tracking
    --disable-builddir
    --disable-multi-os-directory
    --disable-structs
    --disable-raw-api
    --disable-docs
    "CC=${FFI_CC}"
    "AS=${FFI_CC}"
    "LD=${FFI_LD}"
    "AR=${FFI_AR}"
    "RANLIB=${FFI_RANLIB}"
    "STRIP=${FFI_STRIP}"
    "CFLAGS=-O2 -fPIC -ffunction-sections -fdata-sections"
    "LDFLAGS=${FFI_LDFLAGS}"
  BUILD_COMMAND make -j${OHOS_NPROC}
  INSTALL_COMMAND make install
)

# libsndfile (kichikuou fork + Ogg Opus re-enabled via patch-libsndfile-opus.cmake)
ExternalProject_Add(libsndfile
  URL https://codeload.github.com/kichikuou/libsndfile/tar.gz/be82f4be73c77f1e759bda9dfe1625204441465a
  URL_HASH SHA256=926d146673bb6a9a9c1b600289e911e0f08cdc90bb9c6e54aef3a33c9e9bccb5
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
    -DENABLE_EXTERNAL_LIBS=ON
    -DENABLE_MPEG=OFF
    -DBUILD_PROGRAMS=OFF
    -DBUILD_EXAMPLES=OFF
    -DENABLE_CPACK=OFF
)
ExternalProject_Add_Step(libsndfile alicehub_opus_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/../cmake/patch-libsndfile-opus.cmake
  DEPENDEES patch
  DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../cmake/patch-libsndfile-opus.cmake
)
ExternalProject_Add_StepDependencies(libsndfile configure libvorbis libopus)

ohos_dependency(libdeflate
  https://github.com/ebiggers/libdeflate/releases/download/v1.25/libdeflate-1.25.tar.gz
  SHA1=7e70557d094b54c3ee16f6c012976dc8d685b22a
  -DLIBDEFLATE_BUILD_SHARED_LIB=OFF
  -DLIBDEFLATE_GZIP_SUPPORT=OFF
  -DLIBDEFLATE_BUILD_GZIP=OFF)

ohos_dependency(freetype
  https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-15-0
  SHA256=87c7f1f8699b91e89f773f7dcfa505b044e1dae67f62a55d4e29c3afdcac4fb8
  -DFT_DISABLE_HARFBUZZ=ON
  -DFT_DISABLE_BROTLI=ON
  -DFT_DISABLE_BZIP2=ON
  -DFT_DISABLE_PNG=ON)

ohos_dependency(xz
  https://github.com/tukaani-project/xz/releases/download/v5.8.1/xz-5.8.1.tar.xz
  SHA256=0b54f79df85912504de0b14aec7971e3f964491af1812d83447005807513cd9e
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DXZ_TOOL_XZ=OFF
  -DXZ_TOOL_XZDEC=OFF
  -DXZ_TOOL_LZMADEC=OFF
  -DXZ_TOOL_LZMAINFO=OFF
  -DXZ_TOOL_SCRIPTS=OFF
  -DXZ_DOC=OFF
  -DXZ_NLS=OFF)

ohos_dependency(libarchive
  https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.xz
  SHA256=a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DENABLE_TAR=OFF
  -DENABLE_CPIO=OFF
  -DENABLE_CAT=OFF
  -DENABLE_UNZIP=OFF
  -DENABLE_TEST=OFF
  -DENABLE_OPENSSL=OFF
  -DENABLE_NETTLE=OFF
  -DENABLE_MBEDTLS=OFF
  -DENABLE_LIBB2=OFF
  -DENABLE_LZ4=OFF
  -DENABLE_LZO=OFF
  -DENABLE_ZSTD=OFF
  -DENABLE_BZip2=OFF
  -DENABLE_LIBXML2=OFF
  -DENABLE_EXPAT=OFF
  -DENABLE_PCREPOSIX=OFF
  -DENABLE_PCRE2POSIX=OFF
  -DENABLE_ICONV=OFF
  -DENABLE_ACL=OFF
  -DENABLE_XATTR=OFF
  -DENABLE_LZMA=ON
  -DENABLE_ZLIB=ON)
ExternalProject_Add_StepDependencies(libarchive configure xz)

# ---------------------------------------------------------------------------
# Multi-protocol save sync transport dependencies (mbedTLS, libsmb2, libnfs, libssh2)
# ---------------------------------------------------------------------------

ohos_dependency(mbedtls
  https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.3/mbedtls-3.6.3.tar.bz2
  SHA256=64cd73842cdc05e101172f7b437c65e7312e476206e1dbfd644433d11bc56327
  -DENABLE_TESTING=OFF
  -DENABLE_PROGRAMS=OFF
  -DUSE_SHARED_MBEDTLS_LIBRARY=OFF
  -DUSE_STATIC_MBEDTLS_LIBRARY=ON
  -DMBEDTLS_FATAL_WARNINGS=OFF)

ohos_dependency(libsmb2
  https://github.com/sahlberg/libsmb2/archive/refs/tags/libsmb2-7.0.0.tar.gz
  SHA256=494c238c7b067781d5ceaa89bb588add88d3e6ad3733fb1f65d296ac23fc5590
  -DLIB_SUFFIX=
  -DENABLE_EXAMPLES=OFF
  -DENABLE_UTILS=OFF
  -DENABLE_LIBKRB5=OFF
  -DENABLE_GSSAPI=OFF
  -DENABLE_LIBDCERPC=OFF
  -DENABLE_LIBQUIC=OFF
  -DENABLE_RDMA=OFF
  -DENABLE_OPENSSL=OFF)

ohos_dependency(libnfs
  https://github.com/sahlberg/libnfs/archive/refs/tags/libnfs-8.0.1.tar.gz
  SHA256=03653086471ceddd846077151adc6fda9ebc47118010a196e27f4f2e3e5e32f0
  -DENABLE_TESTS=OFF
  -DENABLE_DOCUMENTATION=OFF
  -DENABLE_UTILS=OFF
  -DENABLE_EXAMPLES=OFF
  -DENABLE_MULTITHREADING=OFF
  -DENABLE_NFS4_2=ON
  -DENABLE_TLS=OFF)

ohos_dependency(libssh2
  https://github.com/libssh2/libssh2/releases/download/libssh2-1.11.1/libssh2-1.11.1.tar.xz
  SHA256=9954cb54c4f548198a7cbebad248bdc87dd64bd26185708a294b2b50771e3769
  -DBUILD_STATIC_LIBS=ON
  -DBUILD_EXAMPLES=OFF
  -DENABLE_ZLIB_COMPRESSION=OFF
  -DCRYPTO_BACKEND=mbedTLS
  -DMBEDTLS_INCLUDE_DIR=${stage}/include
  -DMBEDCRYPTO_LIBRARY=${stage}/lib/libmbedcrypto.a)
ExternalProject_Add_StepDependencies(libssh2 configure mbedtls)

# ---------------------------------------------------------------------------
# SDL3 (pinned OpenHarmony backend commit + AliceHub OHOS patches) & sdl2-compat
# ---------------------------------------------------------------------------

ExternalProject_Add(SDL3
  URL https://codeload.github.com/libsdl-org/SDL/tar.gz/b733aef37d2f4f48d201a2a98603160dde8b797e
  URL_HASH SHA256=1eb4f9f6d28bc17c24bfeb3493156199ac6424dce259b39a1dd2e2b6bc02c22b
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
    -DSDL_SHARED=ON
    -DSDL_STATIC=OFF
    -DSDL_INSTALL=ON
    -DSDL_CAMERA=OFF
    -DSDL_VULKAN=OFF
    -DSDL_GPU=OFF
    -DSDL_HIDAPI=OFF
    -DSDL_JOYSTICK=OFF
    -DSDL_HAPTIC=OFF
    -DSDL_SENSOR=OFF
    -DSDL_TEST_LIBRARY=OFF
    -DSDL_TESTS=OFF
    -DCMAKE_PLATFORM_NO_VERSIONED_SONAME=1
)
ExternalProject_Add_Step(SDL3 alicehub_ohos_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/patch-sdl3-ohos.cmake
  DEPENDEES patch
  DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/patch-sdl3-ohos.cmake
)

ExternalProject_Add(sdl2-compat
  URL https://github.com/libsdl-org/sdl2-compat/releases/download/release-2.32.76/sdl2-compat-2.32.76.tar.gz
  URL_HASH SHA256=36494b2094f0db24abdc8881c00ac584dc2e2b610d32cb2ffcd6aeac61eea936
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
    -DSDL2COMPAT_X11=OFF
    -DSDL2COMPAT_TESTS=OFF
    -DSDL2COMPAT_INSTALL=ON
    -DSDL2COMPAT_STATIC=OFF
    -DCMAKE_PLATFORM_NO_VERSIONED_SONAME=1
)
ExternalProject_Add_Step(sdl2-compat alicehub_ohos_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P ${CMAKE_CURRENT_LIST_DIR}/patch-sdl2-compat-ohos.cmake
  DEPENDEES patch
  DEPENDERS configure
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/patch-sdl2-compat-ohos.cmake
)
ExternalProject_Add_StepDependencies(sdl2-compat configure SDL3)

ohos_dependency(SDL2_mixer
  https://github.com/libsdl-org/SDL_mixer/releases/download/release-2.8.1/SDL2_mixer-2.8.1.tar.gz
  SHA1=b38a337de10b04c51053ca0d17b57c31f5dcdd96
  -DSDL2MIXER_VENDORED=OFF
  -DSDL2MIXER_DEPS_SHARED=OFF
  -DSDL2MIXER_INSTALL=ON
  -DSDL2MIXER_SAMPLES=OFF
  -DSDL2MIXER_FLAC=OFF
  -DSDL2MIXER_GME=OFF
  -DSDL2MIXER_MOD=OFF
  -DSDL2MIXER_MIDI=OFF
  -DSDL2MIXER_OPUS=OFF
  -DSDL2MIXER_WAVPACK=OFF
  -DSDL2MIXER_MP3=ON
  -DSDL2MIXER_MP3_MINIMP3=ON
  -DSDL2MIXER_VORBIS=VORBISFILE
  -DSDL2MIXER_VORBIS_VORBISFILE_SHARED=OFF)
ExternalProject_Add_StepDependencies(SDL2_mixer configure sdl2-compat libogg libvorbis)

# ---------------------------------------------------------------------------
# Engine shared libraries & AliceHub HarmonyOS NAPI bridge
# (Each installs its unversioned .so into ${stage}/lib/)
# ---------------------------------------------------------------------------

ExternalProject_Add(xsystem4
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../xsystem4
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
    -DALICEHUB_OHOS=ON
    -DCMAKE_MODULE_PATH=${CMAKE_CURRENT_LIST_DIR}/../cmake
    -DBUILD_SHARED_LIBS=OFF
    -DCGLM_SHARED=OFF
    -DCGLM_STATIC=ON
    -DCMAKE_C_VISIBILITY_PRESET=hidden
    -DCMAKE_VISIBILITY_INLINES_HIDDEN=ON
  BUILD_ALWAYS YES
)
ExternalProject_Add_StepDependencies(xsystem4 configure
  sdl2-compat freetype libjpeg-turbo libwebp libpng libffi libsndfile libdeflate)

ExternalProject_Add(xsystem35
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../xsystem35
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
    -DALICEHUB_OHOS=ON
    -DXSYSTEM35_SDL_VERSION=2
    -DENABLE_DEBUGGER=OFF
    -DCMAKE_MODULE_PATH=${CMAKE_CURRENT_LIST_DIR}/../cmake
    -DCMAKE_C_VISIBILITY_PRESET=hidden
    -DCMAKE_VISIBILITY_INLINES_HIDDEN=ON
  BUILD_ALWAYS YES
)
ExternalProject_Add_StepDependencies(xsystem35 configure
  sdl2-compat SDL2_mixer freetype libwebp libogg libvorbis)

ExternalProject_Add(system3
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../cmake/system3
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
    -DALICEHUB_OHOS=ON
    -DOHOS_STL=c++_static
    -DCMAKE_MODULE_PATH=${CMAKE_CURRENT_LIST_DIR}/../cmake
  BUILD_ALWAYS YES
)
ExternalProject_Add_StepDependencies(system3 configure sdl2-compat freetype)

ExternalProject_Add(alicehub_ohos
  SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/cpp
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
    -DALICEHUB_OHOS=ON
    -DOHOS_STL=c++_static
  BUILD_ALWAYS YES
)
ExternalProject_Add_StepDependencies(alicehub_ohos configure
  SDL3 sdl2-compat libarchive xz mbedtls libsmb2 libnfs libssh2 xsystem4 xsystem35 system3)
