cmake_minimum_required(VERSION 3.18)
project(AliceHubSwitch LANGUAGES C CXX)

if(NOT NINTENDO_SWITCH)
  message(FATAL_ERROR "Configure with devkitPro's aarch64-none-elf-cmake")
endif()

include(ExternalProject)
find_program(MAKE_EXECUTABLE make REQUIRED)

set(stage "${CMAKE_CURRENT_BINARY_DIR}/stage")
set(artifacts "${CMAKE_CURRENT_BINARY_DIR}/artifacts")
set(repo "${CMAKE_CURRENT_LIST_DIR}/../..")
set(common
  -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
  -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
  -DPKG_CONFIG_EXECUTABLE=$ENV{DEVKITPRO}/portlibs/switch/bin/aarch64-none-elf-pkg-config)

ExternalProject_Add(libffi
  URL https://github.com/libffi/libffi/releases/download/v3.4.6/libffi-3.4.6.tar.gz
  URL_HASH SHA1=19251dfee520dff42acefe36bfe76d7168071e01
  PATCH_COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P "${CMAKE_CURRENT_LIST_DIR}/ConfigureLibffi.cmake"
  CONFIGURE_COMMAND <SOURCE_DIR>/configure
    --host=aarch64-none-elf --prefix=${stage}
    --disable-shared --disable-dependency-tracking --disable-multi-os-directory
    --disable-exec-static-tramp --disable-docs
    CC=${CMAKE_C_COMPILER} AR=${CMAKE_AR} RANLIB=${CMAKE_RANLIB}
    "CFLAGS=${CMAKE_C_FLAGS} -O2 -fPIC" "CCASFLAGS=${CMAKE_C_FLAGS} -fPIC"
  BUILD_COMMAND ${MAKE_EXECUTABLE}
  INSTALL_COMMAND ${MAKE_EXECUTABLE} install)
set(libffi_license "${stage}/share/licenses/libffi/libffi.txt")
ExternalProject_Add_Step(libffi stage_license
  COMMAND ${CMAKE_COMMAND} -E make_directory "${stage}/share/licenses/libffi"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<SOURCE_DIR>/LICENSE" "${libffi_license}"
  BYPRODUCTS "${libffi_license}"
  DEPENDEES patch DEPENDERS configure)
add_custom_target(libffi_license DEPENDS libffi "${libffi_license}")
dkp_set_target_file(libffi_license "${libffi_license}")

ExternalProject_Add(libopus
  URL https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz
  URL_HASH SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
  CMAKE_ARGS ${common} -DCMAKE_INSTALL_PREFIX=${stage}
    -DCMAKE_INSTALL_LIBDIR=lib
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    -DBUILD_SHARED_LIBS=OFF -DOPUS_BUILD_SHARED_LIBRARY=OFF
    -DOPUS_BUILD_PROGRAMS=OFF -DOPUS_BUILD_TESTING=OFF
    -DOPUS_DISABLE_INTRINSICS=ON
    -DOPUS_STACK_PROTECTOR=OFF -DOPUS_FORTIFY_SOURCE=OFF
    -DOPUS_INSTALL_PKG_CONFIG_MODULE=ON -DOPUS_INSTALL_CMAKE_CONFIG_MODULE=ON)
set(libopus_license "${stage}/share/licenses/libopus/libopus.txt")
ExternalProject_Add_Step(libopus stage_license
  COMMAND ${CMAKE_COMMAND} -E make_directory "${stage}/share/licenses/libopus"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<SOURCE_DIR>/COPYING" "${libopus_license}"
  BYPRODUCTS "${libopus_license}"
  DEPENDEES patch DEPENDERS configure)
add_custom_target(libopus_license DEPENDS libopus "${libopus_license}")
dkp_set_target_file(libopus_license "${libopus_license}")

ExternalProject_Add(libsndfile
  URL https://codeload.github.com/kichikuou/libsndfile/tar.gz/be82f4be73c77f1e759bda9dfe1625204441465a
  URL_HASH SHA256=926d146673bb6a9a9c1b600289e911e0f08cdc90bb9c6e54aef3a33c9e9bccb5
  CMAKE_ARGS ${common} -DCMAKE_INSTALL_PREFIX=${stage}
    -DCMAKE_PROJECT_libsndfile_INCLUDE=${CMAKE_CURRENT_LIST_DIR}/ConfigureLibsndfile.cmake
    -DOPUS_ROOT=${stage}
    -DENABLE_EXTERNAL_LIBS=ON
    -DBUILD_SHARED_LIBS=OFF -DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF
    -DBUILD_TESTING=OFF -DENABLE_CPACK=OFF -DENABLE_MPEG=OFF
    -DINSTALL_MANPAGES=OFF -DINSTALL_PKGCONFIG_MODULE=OFF)
ExternalProject_Add_Step(libsndfile alicehub_opus_patch
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=<SOURCE_DIR>
    -P "${repo}/cmake/patch-libsndfile-opus.cmake"
  DEPENDEES patch DEPENDERS configure
  DEPENDS "${repo}/cmake/patch-libsndfile-opus.cmake")
ExternalProject_Add_StepDependencies(libsndfile configure libopus)
set(libsndfile_license "${stage}/share/licenses/libsndfile/libsndfile.txt")
ExternalProject_Add_Step(libsndfile stage_license
  COMMAND ${CMAKE_COMMAND} -E make_directory "${stage}/share/licenses/libsndfile"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<SOURCE_DIR>/COPYING" "${libsndfile_license}"
  BYPRODUCTS "${libsndfile_license}"
  DEPENDEES patch DEPENDERS configure)
add_custom_target(libsndfile_license DEPENDS libsndfile "${libsndfile_license}")
dkp_set_target_file(libsndfile_license "${libsndfile_license}")

function(add_engine name source artifact)
  ExternalProject_Add(${name}
    SOURCE_DIR "${repo}/${source}"
    CMAKE_ARGS ${common} ${ARGN}
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target ${name}_nro
    BUILD_ALWAYS ON
    INSTALL_COMMAND ${CMAKE_COMMAND} -E make_directory "${artifacts}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "<BINARY_DIR>/${artifact}" "${artifacts}/${name}.nro")
endfunction()

add_engine(system3 cmake/system3 system3.nro)
set(system3_license_dir "${stage}/share/licenses/system3")
set(system3_license_file "${system3_license_dir}/system3-sdl2.txt")
set(ymfm_license_file "${system3_license_dir}/ymfm.txt")
set(sdl2_ttf_license_file "${system3_license_dir}/SDL2_ttf.txt")
set(dr_mp3_license_file "${system3_license_dir}/dr_mp3.txt")
set(stb_vorbis_license_file "${system3_license_dir}/stb_vorbis.txt")
ExternalProject_Add_Step(system3 stage_licenses
  COMMAND ${CMAKE_COMMAND} -E make_directory "${system3_license_dir}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<BINARY_DIR>/licenses/system3-sdl2" "${system3_license_file}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<BINARY_DIR>/licenses/ymfm" "${ymfm_license_file}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<BINARY_DIR>/licenses/SDL2_ttf" "${sdl2_ttf_license_file}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<BINARY_DIR>/licenses/dr_mp3" "${dr_mp3_license_file}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<BINARY_DIR>/licenses/stb_vorbis" "${stb_vorbis_license_file}"
  BYPRODUCTS
    "${system3_license_file}"
    "${ymfm_license_file}"
    "${sdl2_ttf_license_file}"
    "${dr_mp3_license_file}"
    "${stb_vorbis_license_file}"
  DEPENDEES configure DEPENDERS build)
add_custom_target(system3_license DEPENDS system3 "${system3_license_file}")
dkp_set_target_file(system3_license "${system3_license_file}")
add_custom_target(ymfm_license DEPENDS system3 "${ymfm_license_file}")
dkp_set_target_file(ymfm_license "${ymfm_license_file}")
add_custom_target(sdl2_ttf_license DEPENDS system3 "${sdl2_ttf_license_file}")
dkp_set_target_file(sdl2_ttf_license "${sdl2_ttf_license_file}")
add_custom_target(dr_mp3_license DEPENDS system3 "${dr_mp3_license_file}")
dkp_set_target_file(dr_mp3_license "${dr_mp3_license_file}")
add_custom_target(stb_vorbis_license DEPENDS system3 "${stb_vorbis_license_file}")
dkp_set_target_file(stb_vorbis_license "${stb_vorbis_license_file}")

add_engine(xsystem35 xsystem35 src/xsystem35.nro -DXSYSTEM35_SDL_VERSION=2 -DENABLE_DEBUGGER=OFF)
add_engine(xsystem4 xsystem4 xsystem4.nro
  -DCMAKE_STAGING_PREFIX=${stage} -DSndFile_DIR=${stage}/lib/cmake/SndFile
  -DOPUS_ROOT=${stage})
add_dependencies(xsystem4 libffi libopus libsndfile)
set(cglm_license_file "${stage}/share/licenses/cglm/cglm.txt")
ExternalProject_Add_Step(xsystem4 stage_cglm_license
  COMMAND ${CMAKE_COMMAND} -E make_directory "${stage}/share/licenses/cglm"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "<BINARY_DIR>/_deps/cglm-src/LICENSE" "${cglm_license_file}"
  BYPRODUCTS "${cglm_license_file}"
  DEPENDEES configure DEPENDERS build)
add_custom_target(cglm_license DEPENDS xsystem4 "${cglm_license_file}")
dkp_set_target_file(cglm_license "${cglm_license_file}")

add_subdirectory(hub)
