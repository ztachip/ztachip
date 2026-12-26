#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Installed beside the original debugger. Never change the host interpreter.
set -eu
bin=$(dirname "$(readlink -f "$0")")
unset PYTHONPATH PYTHONSTARTUP
export PYTHONHOME="$bin/../../python" PYTHONNOUSERSITE=1 PYTHONDONTWRITEBYTECODE=1
export LD_LIBRARY_PATH="$PYTHONHOME/lib"
exec "$bin/riscv32-unknown-elf-gdb.real" "$@"
