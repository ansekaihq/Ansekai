#!/usr/bin/env bash
set -euo pipefail

# Build the plugin for a Mac, Apple Silicon and Intel in one file, the demo project gets it in addons/ansekai/bin
# Needs Xcode (or its command line tools) and CMake: brew install cmake ninja

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# The linker of the Command Line Tools can be older than the SDK they bring and fail on it, Xcode keeps both in step
# Only this build takes Xcode, the choice of xcode-select stays as it is
if [[ -z "${DEVELOPER_DIR:-}" && -d /Applications/Xcode.app/Contents/Developer ]]; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
fi

echo "tools: $(xcrun --find clang) with the SDK $(xcrun --show-sdk-version)"

# A configure that failed keeps the compiler it found, a new one looks again
rm -f "$root"/build/macos-*/CMakeCache.txt

for target in template_debug template_release; do
    cmake -S "$root" -B "$root/build/macos-$target" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
        -DGODOTCPP_TARGET="$target"
    cmake --build "$root/build/macos-$target"
done

ls -la "$root/demo/addons/ansekai/bin"
