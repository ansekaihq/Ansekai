#!/usr/bin/env bash
set -euo pipefail

# Build the plugin for a Mac, Apple Silicon and Intel in one file, the demo project gets it in addons/ansekai/bin
# Needs Xcode (or its command line tools) and CMake: brew install cmake ninja

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

for target in template_debug template_release; do
    cmake -S "$root" -B "$root/build/macos-$target" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
        -DGODOTCPP_TARGET="$target"
    cmake --build "$root/build/macos-$target"
done

ls -la "$root/demo/addons/ansekai/bin"
