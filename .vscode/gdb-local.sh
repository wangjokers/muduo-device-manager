#!/usr/bin/env bash
set -e

GDB_HOME="${HOME}/.local/toolchains/gdb15"
export LD_LIBRARY_PATH="${GDB_HOME}/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH}"

exec "${GDB_HOME}/usr/bin/gdb" "$@"
