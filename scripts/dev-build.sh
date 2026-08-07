#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build-dev}"
BUILD_TYPE="${BUILD_TYPE:-Debug}"

for tool in cmake ninja c++; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "Required tool is not available on PATH: $tool" >&2
    exit 1
  fi
done

if [ -f "$BUILD_DIR/CMakeCache.txt" ] &&
   ! grep -Fqx "CMAKE_HOME_DIRECTORY:INTERNAL=$ROOT_DIR" "$BUILD_DIR/CMakeCache.txt"; then
  echo "Refusing stale build cache from another source tree: $BUILD_DIR" >&2
  echo "Choose a new BUILD_DIR or remove that directory explicitly." >&2
  exit 1
fi

targets=("$@")
cmake -S "$ROOT_DIR" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE="$BUILD_TYPE"

if [ "${#targets[@]}" -eq 0 ]; then
  cmake --build "$BUILD_DIR" --parallel
else
  cmake --build "$BUILD_DIR" --parallel --target "${targets[@]}"
fi

echo
echo "Build directory: $BUILD_DIR"
if [ "${#targets[@]}" -eq 0 ]; then
  echo "Built targets: all"
else
  echo "Built targets: ${targets[*]}"
fi
