#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
ghdl=${GHDL:-tools/ghdl/ghdl/bin/ghdl}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$ghdl" -i --std=08 --workdir="$work" HW/src/*.vhd HW/src/*/*.vhd \
    HW/platform/simulation/DPRAM.vhd HW/platform/simulation/SYNC_LATCH.vhd \
    tools/gdb/tests/trace_tb.vhd
"$ghdl" -m --std=08 --workdir="$work" trace_tb
"$ghdl" -r --std=08 --workdir="$work" trace_tb --assert-level=error --ieee-asserts=disable
