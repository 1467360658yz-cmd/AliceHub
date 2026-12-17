cmake_minimum_required(VERSION 3.18)
project(alicehub-wasm-deps LANGUAGES C CXX)

if(NOT EMSCRIPTEN)
  message(FATAL_ERROR "Configure with Emscripten (emcmake cmake)")
endif()

include(ExternalProject)

if(NOT DEFINED WASM_DEPS_STAGE OR WASM_DEPS_STAGE STREQUAL "")
  set(WASM_DEPS_STAGE "${CMAKE_BINARY_DIR}/stage")
endif()
set(stage "${WASM_DEPS_STAGE}")
set(repo "${CMAKE_CURRENT_LIST_DIR}/../../..")

set(wasm_common_flags "-O2 -sSUPPORT_LONGJMP=wasm")

set(common
  -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_INSTALL_PREFIX=${stage}
  -DCMAKE_STAGING_PREFIX=${stage}
  -DCMAKE_INSTALL_LIBDIR=lib
  -DCMAKE_PREFIX_PATH=${stage}
  -DCMAKE_FIND_ROOT_PATH=${stage}
  -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH
  -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH
  -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DBUILD_SHARED_LIBS=OFF
  -DBUILD_TESTING=OFF
  "-DCMAKE_C_FLAGS=${wasm_common_flags}"
  "-DCMAKE_CXX_FLAGS=${wasm_common_flags}"
)

function(wasm_dependency name url hash)
  ExternalProject_Add(${name}
    URL ${url}
    URL_HASH ${hash}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    LIST_SEPARATOR |
    CMAKE_ARGS ${common} ${ARGN}
  )
endfunction()

wasm_dependency(cglm
  https://codeload.github.com/recp/cglm/tar.gz/refs/tags/v0.9.2
  SHA1=cb8472aa8c2ab67b66378dbaf10c2c7368d4e4c3
  -DCGLM_SHARED=OFF
  -DCGLM_STATIC=ON
  -DCGLM_USE_TEST=OFF
  "-DCMAKE_C_FLAGS=${wasm_common_flags} -DCGLM_ALL_UNALIGNED"
)

wasm_dependency(libwebp
  https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.5.0.tar.gz
  SHA256=7d6fab70cf844bf6769077bd5d7a74893f8ffd4dfb42861745750c63c2a5c92c
  -DWEBP_BUILD_ANIM_UTILS=OFF
  -DWEBP_BUILD_CWEBP=OFF
  -DWEBP_BUILD_DWEBP=OFF
  -DWEBP_BUILD_GIF2WEBP=OFF
  -DWEBP_BUILD_IMG2WEBP=OFF
  -DWEBP_BUILD_VWEBP=OFF
  -DWEBP_BUILD_WEBPINFO=OFF
  -DWEBP_BUILD_WEBPMUX=OFF
  -DWEBP_BUILD_EXTRAS=OFF
  -DWEBP_BUILD_WEBP_JS=OFF
  -DWEBP_ENABLE_SIMD=OFF
  -DWEBP_USE_THREAD=OFF
)

wasm_dependency(libjpeg-turbo
  https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz
  SHA256=9564c72b1dfd1d6fe6274c5f95a8d989b59854575d4bbee44ade7bc17aa9bc93
  -DENABLE_SHARED=OFF
  -DENABLE_STATIC=ON
  -DWITH_SIMD=OFF
  -DWITH_TURBOJPEG=ON
  -DWITH_TESTS=OFF
  -DWITH_TOOLS=OFF
)

wasm_dependency(libogg
  https://github.com/xiph/ogg/releases/download/v1.3.5/libogg-1.3.5.tar.xz
  SHA256=c4d91be36fc8e54deae7575241e03f4211eb102afb3fc0775fbbc1b740016705
  -DINSTALL_DOCS=OFF
  -DINSTALL_CMAKE_PACKAGE_MODULE=ON
)

wasm_dependency(libvorbis
  https://github.com/xiph/vorbis/releases/download/v1.3.7/libvorbis-1.3.7.tar.xz
  SHA256=b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b
  -DINSTALL_CMAKE_PACKAGE_MODULE=ON
)
ExternalProject_Add_StepDependencies(libvorbis configure libogg)

wasm_dependency(libopus
  https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz
  SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
  -DOPUS_BUILD_SHARED_LIBRARY=OFF
  -DOPUS_BUILD_PROGRAMS=OFF
  -DOPUS_BUILD_TESTING=OFF
  -DOPUS_DISABLE_INTRINSICS=ON
  -DOPUS_STACK_PROTECTOR=OFF
  -DOPUS_FORTIFY_SOURCE=OFF
  -DOPUS_INSTALL_CMAKE_CONFIG_MODULE=ON
  -DOPUS_INSTALL_PKG_CONFIG_MODULE=ON
)

ExternalProject_Add(libsndfile
  URL https://codeload.github.com/kichikuou/libsndfile/tar.gz/be82f4be73c77f1e759bda9dfe1625204441465a
  URL_HASH SHA256=926d146673bb6a9a9c1b600289e911e0f08cdc90bb9c6e54aef3a33c9e9bccb5
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  LIST_SEPARATOR |
  CMAKE_ARGS ${common}
    -DOPUS_ROOT=${stage}
    -DENABLE_EXTERNAL_LIBS=ON
    -DENABLE_MPEG=OFF
    -DBUILD_PROGRAMS=OFF
    -DBUILD_EXAMPLES=OFF
    -DENABLE_CPACK=OFF
    -DINSTALL_MANPAGES=OFF
    -DINSTALL_PKGCONFIG_MODULE=OFF
)
ExternalProject_Add_Step(libsndfile alicehub_opus_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P "${repo}/cmake/patch-libsndfile-opus.cmake"
  DEPENDEES patch DEPENDERS configure
  DEPENDS "${repo}/cmake/patch-libsndfile-opus.cmake"
)
ExternalProject_Add_StepDependencies(libsndfile configure libogg libvorbis libopus)
