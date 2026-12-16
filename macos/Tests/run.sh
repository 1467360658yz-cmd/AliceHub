#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build-macos-native/checks
stage="$PWD/build-macos-deps/stage"
xcrun clang -I"$stage/include" -c ios/App/ArchiveExtract.c -o build-macos-native/checks/ArchiveExtract.o
xcrun swiftc -D ALICEHUB_SAVE_CHECKS -import-objc-header macos/App/MacBridge.h \
 ios/App/{GameLibrary,LocalGameImport,LocalImportCleanup,GameDisplayScale,GamepadProfile,HubLanguage,HubLocalizedText,HubToolFiles,ArchiveExtractor,Iso9660Extractor}.swift \
 macos/App/{MacLibrary,Localization,MacLocalization,MacPaths,MacGameSessions,MacGameBundle}.swift macos/Shared/{SaveManager,SaveSync,AllCgSaveCatalog}.swift ios/App/{SaveZip,GlobalSaveEditor}.swift macos/Tests/NativeChecks.swift build-macos-native/checks/ArchiveExtract.o \
 "$stage/lib/libarchive.a" "$stage/lib/liblzma.a" -lz -liconv -o build-macos-native/checks/NativeChecks
build-macos-native/checks/NativeChecks "$PWD/xsystem35/test"
