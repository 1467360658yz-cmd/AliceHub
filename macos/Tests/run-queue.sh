#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build-macos-native.noindex/checks
xcrun swiftc macos/App/DownloadQueue.swift macos/Tests/QueueChecks.swift -o build-macos-native.noindex/checks/QueueChecks
build-macos-native.noindex/checks/QueueChecks
