#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build-macos-native.noindex/checks
arch=${ALICEHUB_MAC_ARCH:-$(uname -m)}
xcrun swiftc -target "${arch}-apple-macos13.0" ios/App/HubLanguage.swift macos/App/MacLocalization.swift macos/App/DownloadQueue.swift macos/Tests/QueueChecks.swift -o build-macos-native.noindex/checks/QueueChecks
build-macos-native.noindex/checks/QueueChecks
