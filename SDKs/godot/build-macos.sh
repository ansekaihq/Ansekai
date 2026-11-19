#!/usr/bin/env bash
set -euo pipefail

# Build the plugin for a Mac, Apple Silicon and Intel in one file, the demo project gets it in addons/ansekai/bin
# Needs Xcode and CMake: brew install cmake ninja

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
xcode="${XCODE_DEVELOPER:-/Applications/Xcode.app/Contents/Developer}"

# The linker of the Command Line Tools can be older than the SDK they bring and fail on it, Xcode keeps both in step
# The compiler and the SDK of Xcode are named by their full paths, so neither xcode-select nor SDKROOT can swap them
clang="$xcode/Toolchains/XcodeDefault.xctoolchain/usr/bin/clang"
sdk="$xcode/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

if [[ ! -x "$clang" || ! -d "$sdk" ]]; then
    echo "Xcode isn't at $xcode, set XCODE_DEVELOPER to its Contents/Developer"
    exit 1
fi

unset SDKROOT
export DEVELOPER_DIR="$xcode"

echo "compiler: $clang"
echo "sdk: $(readlink "$sdk" || echo "$sdk")"
"$clang" --version | head -1

for target in template_debug template_release; do
    # A configure that failed keeps the compiler it found, a new one looks again
    rm -rf "$root/build/macos-$target/CMakeCache.txt" "$root/build/macos-$target/CMakeFiles"

    cmake -S "$root" -B "$root/build/macos-$target" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER="$clang" \
        -DCMAKE_CXX_COMPILER="$clang++" \
        -DCMAKE_OSX_SYSROOT="$sdk" \
        -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
        -DGODOTCPP_TARGET="$target"
    cmake --build "$root/build/macos-$target"
done

ls -la "$root/demo/addons/ansekai/bin"
