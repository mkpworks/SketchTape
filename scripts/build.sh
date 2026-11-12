#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p deps
tag=3.31.8
cmake="deps/cmake-$tag-macos-universal/CMake.app/Contents/bin/cmake"
if [[ ! -x "$cmake" ]]; then
  curl -fL "https://github.com/Kitware/CMake/releases/download/v$tag/cmake-$tag-macos-universal.tar.gz" -o deps/cmake.tgz
  echo 'd1449f969c54d5c00886d5b643340d493dfb3c81cb39ee29b35453395c11ebf7  deps/cmake.tgz' | shasum -a 256 -c -
  tar xzf deps/cmake.tgz -C deps
fi
[[ -d deps/JUCE ]] || git clone --depth 1 --branch 9.0.5 https://github.com/juce-framework/JUCE deps/JUCE
[[ "$(git -C deps/JUCE rev-parse HEAD)" = d60b7a78030661574a615b586d9325ba7a7fa7dd ]]
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
export CC="$DEVELOPER_DIR/Toolchains/XcodeDefault.xctoolchain/usr/bin/clang"
export CXX="${CC}++"
"$cmake" -S . -B build -G 'Unix Makefiles' -DCMAKE_MAKE_PROGRAM=/usr/bin/make -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_SYSROOT="$DEVELOPER_DIR/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk" -DCMAKE_BUILD_TYPE=Release
"$cmake" --build build --parallel 6
