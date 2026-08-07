#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build-dev}"
BUILD_TYPE="${BUILD_TYPE:-Debug}"

required_tools=(git cmake ctest ninja c++ g++ clang++ gdb valgrind python3)
for tool in "${required_tools[@]}"; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "Required tool is not available on PATH: $tool" >&2
    exit 1
  fi
done

if [ -e "$BUILD_DIR" ] &&
   [ -n "$(find "$BUILD_DIR" -mindepth 1 -maxdepth 1 -print -quit 2>/dev/null)" ]; then
  echo "Build directory must be absent or empty: $BUILD_DIR" >&2
  echo "Remove it explicitly, or select a new BUILD_DIR." >&2
  exit 1
fi

mkdir -p "$BUILD_DIR/logs"

{
  printf 'HEAD=%s\n' "$(git -C "$ROOT_DIR" rev-parse HEAD)"
  printf 'branch=%s\n' "$(git -C "$ROOT_DIR" branch --show-current)"
  printf 'uname='; uname -a
  printf 'CXX=%s\n' "${CXX:-<not set; CMake chooses from PATH>}"
  for tool in "${required_tools[@]}"; do
    printf '%s=%s\n' "$tool" "$(command -v "$tool")"
  done
  cmake --version | head -1
  g++ --version | head -1
  clang++ --version | head -1
  printf 'ninja version '; ninja --version
  gdb --version | head -1
  valgrind --version
  ctest --version | head -1
  python3 --version
} 2>&1 | tee "$BUILD_DIR/logs/environment.log"

cmake -S "$ROOT_DIR" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
  2>&1 | tee "$BUILD_DIR/logs/configure.log"

cmake --build "$BUILD_DIR" --parallel \
  2>&1 | tee "$BUILD_DIR/logs/build.log"

ctest --test-dir "$BUILD_DIR" -N \
  2>&1 | tee "$BUILD_DIR/logs/test-inventory.log"

test_count="$(sed -n 's/^Total Tests: //p' "$BUILD_DIR/logs/test-inventory.log")"
if [ "$test_count" != "11" ]; then
  echo "Expected 11 CTest tests, found ${test_count:-unknown}." >&2
  exit 1
fi

ctest --test-dir "$BUILD_DIR" --output-on-failure \
  2>&1 | tee "$BUILD_DIR/logs/ctest.log"

echo
echo "Fresh build verification passed."
echo "Build directory: $BUILD_DIR"
echo "Logs: $BUILD_DIR/logs"
