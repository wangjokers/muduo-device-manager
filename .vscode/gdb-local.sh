#!/usr/bin/env bash
set -euo pipefail

if ! command -v gdb >/dev/null 2>&1; then
  echo "gdb is not available on PATH" >&2
  exit 1
fi

exec gdb "$@"
