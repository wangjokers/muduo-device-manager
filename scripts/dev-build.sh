#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-/tmp/muduo-device-manager-debug}"
TOOLCHAIN="${TOOLCHAIN:-$HOME/.local/toolchains/gcc13-cxx}"

if [ ! -x "$TOOLCHAIN/usr/bin/x86_64-linux-gnu-g++-13" ]; then
  echo "GCC13 toolchain not found: $TOOLCHAIN" >&2
  exit 1
fi

if [ -f "$BUILD_DIR/CMakeCache.txt" ] &&
   ! grep -q "CMAKE_HOME_DIRECTORY:INTERNAL=$ROOT_DIR" "$BUILD_DIR/CMakeCache.txt"; then
  echo "Removing stale build cache: $BUILD_DIR"
  rm -rf "$BUILD_DIR"
fi

targets=("$@")
if [ "${#targets[@]}" -eq 0 ]; then
  targets=(device_server raspi_device_agent)
fi

CXX="$TOOLCHAIN/usr/bin/x86_64-linux-gnu-g++-13" \
CXXFLAGS="-fno-use-linker-plugin -B$TOOLCHAIN/usr/libexec/gcc/x86_64-linux-gnu/13/ -B/usr/lib/gcc/x86_64-linux-gnu/13/ -isystem /usr/lib/gcc/x86_64-linux-gnu/13/include -isystem $TOOLCHAIN/usr/include/c++/13 -isystem $TOOLCHAIN/usr/include/x86_64-linux-gnu/c++/13" \
cmake -S "$ROOT_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Debug

cmake --build "$BUILD_DIR" --target "${targets[@]}" -j2

echo
echo "Build directory: $BUILD_DIR"
echo "Built targets: ${targets[*]}"
