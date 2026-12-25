# Shared multi-protocol save sync transport library (SMB2/3, SFTP, FTP/FTPS, NFSv3/v4).
# Consumed by Linux Desktop (PR 1) and Android / iOS / macOS / HarmonyOS / Windows (PR 2-3).
cmake_minimum_required(VERSION 3.22)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(alicehub_sync_transport LANGUAGES C)
endif()

option(ALICEHUB_SYNC_ENABLE_SMB "Enable SMB2/SMB3 save sync via libsmb2" ON)
option(ALICEHUB_SYNC_ENABLE_SFTP "Enable SFTP save sync via libssh2" ON)
option(ALICEHUB_SYNC_ENABLE_FTP "Enable FTP/FTPS save sync" ON)
option(ALICEHUB_SYNC_ENABLE_NFS "Enable NFSv3/v4 save sync via libnfs" ON)
option(ALICEHUB_SYNC_BUILD_SHARED "Build alicehub_sync_transport as a shared library (DLL)" OFF)
set(ALICEHUB_SYNC_TLS_BACKEND "OpenSSL" CACHE STRING "TLS backend for FTPS (OpenSSL or mbedTLS)")

if(ALICEHUB_SYNC_BUILD_SHARED)
  set(_sync_lib_type SHARED)
else()
  set(_sync_lib_type STATIC)
endif()

set(_sync_sources
  sync_common.c
  sync_smb.c
  sync_sftp.c
  sync_ftp.c
  sync_nfs.c
)

add_library(alicehub_sync_transport ${_sync_lib_type} ${_sync_sources})
set_target_properties(alicehub_sync_transport PROPERTIES
  C_STANDARD 11
  C_EXTENSIONS ON
  POSITION_INDEPENDENT_CODE ON
)
target_include_directories(alicehub_sync_transport PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if(ALICEHUB_SYNC_BUILD_SHARED)
  target_compile_definitions(alicehub_sync_transport PRIVATE ALICE_SYNC_BUILD_DLL)
endif()

find_package(PkgConfig QUIET)

set(_sync_link_libs "")

if(ALICEHUB_SYNC_ENABLE_SMB)
  if(TARGET smb2::smb2)
    list(APPEND _sync_link_libs smb2::smb2)
  elseif(TARGET smb2)
    list(APPEND _sync_link_libs smb2)
  else()
    find_package(libsmb2 QUIET)
    if(TARGET smb2::smb2)
      list(APPEND _sync_link_libs smb2::smb2)
    elseif(PkgConfig_FOUND)
      pkg_check_modules(ALICE_SMB2 REQUIRED IMPORTED_TARGET libsmb2)
      list(APPEND _sync_link_libs PkgConfig::ALICE_SMB2)
    else()
      find_library(ALICE_SMB2_LIB smb2 REQUIRED)
      list(APPEND _sync_link_libs "${ALICE_SMB2_LIB}")
    endif()
  endif()
  target_compile_definitions(alicehub_sync_transport PUBLIC ALICEHUB_SYNC_HAS_SMB=1)
endif()

if(ALICEHUB_SYNC_ENABLE_SFTP)
  if(TARGET Libssh2::libssh2)
    list(APPEND _sync_link_libs Libssh2::libssh2)
  elseif(TARGET libssh2_static)
    list(APPEND _sync_link_libs libssh2_static)
  else()
    find_package(Libssh2 QUIET)
    if(TARGET Libssh2::libssh2)
      list(APPEND _sync_link_libs Libssh2::libssh2)
    elseif(PkgConfig_FOUND)
      pkg_check_modules(ALICE_SSH2 REQUIRED IMPORTED_TARGET libssh2)
      list(APPEND _sync_link_libs PkgConfig::ALICE_SSH2)
    else()
      find_library(ALICE_SSH2_LIB ssh2 REQUIRED)
      list(APPEND _sync_link_libs "${ALICE_SSH2_LIB}")
    endif()
  endif()
  target_compile_definitions(alicehub_sync_transport PUBLIC ALICEHUB_SYNC_HAS_SFTP=1)
endif()

if(ALICEHUB_SYNC_ENABLE_NFS)
  if(TARGET nfs::nfs)
    list(APPEND _sync_link_libs nfs::nfs)
  elseif(TARGET nfs)
    list(APPEND _sync_link_libs nfs)
  else()
    find_package(libnfs QUIET)
    if(TARGET nfs::nfs)
      list(APPEND _sync_link_libs nfs::nfs)
    elseif(PkgConfig_FOUND)
      pkg_check_modules(ALICE_NFS REQUIRED IMPORTED_TARGET libnfs)
      list(APPEND _sync_link_libs PkgConfig::ALICE_NFS)
    else()
      find_library(ALICE_NFS_LIB nfs REQUIRED)
      list(APPEND _sync_link_libs "${ALICE_NFS_LIB}")
    endif()
  endif()
  target_compile_definitions(alicehub_sync_transport PUBLIC ALICEHUB_SYNC_HAS_NFS=1)
endif()

if(ALICEHUB_SYNC_ENABLE_FTP)
  target_compile_definitions(alicehub_sync_transport PUBLIC ALICEHUB_SYNC_HAS_FTP=1)
  if(ALICEHUB_SYNC_TLS_BACKEND STREQUAL "OpenSSL")
    find_package(OpenSSL REQUIRED)
    list(APPEND _sync_link_libs OpenSSL::SSL OpenSSL::Crypto)
    target_compile_definitions(alicehub_sync_transport PRIVATE ALICEHUB_SYNC_TLS_OPENSSL=1)
  elseif(ALICEHUB_SYNC_TLS_BACKEND STREQUAL "mbedTLS")
    if(TARGET mbedtls)
      list(APPEND _sync_link_libs mbedtls mbedx509 mbedcrypto)
    else()
      find_library(ALICE_MBEDTLS_LIB mbedtls REQUIRED)
      find_library(ALICE_MBEDX509_LIB mbedx509 REQUIRED)
      find_library(ALICE_MBEDCRYPTO_LIB mbedcrypto REQUIRED)
      list(APPEND _sync_link_libs "${ALICE_MBEDTLS_LIB}" "${ALICE_MBEDX509_LIB}" "${ALICE_MBEDCRYPTO_LIB}")
    endif()
    target_compile_definitions(alicehub_sync_transport PRIVATE ALICEHUB_SYNC_TLS_MBEDTLS=1)
  endif()
endif()

if(WIN32)
  list(APPEND _sync_link_libs ws2_32 crypt32 bcrypt)
endif()

target_link_libraries(alicehub_sync_transport PUBLIC ${_sync_link_libs})
