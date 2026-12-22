#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
ghdl=${GHDL:-tools/ghdl/ghdl/bin/ghdl}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# The portable RAM models declare an unused vendor library.
for f in HW/platform/simulation/*.vhd; do
    sed '/altera_mf/d' "$f" > "$work/${f##*/}"
done
"$ghdl" -i --std=08 --workdir="$work" HW/src/*.vhd HW/src/*/*.vhd \
  HW/src/soc/axi/*.vhd "$work"/*.vhd tools/gdb/tests/inspect_tb.vhd
"$ghdl" -m --std=08 --workdir="$work" inspect_tb
"$ghdl" -r --std=08 --workdir="$work" inspect_tb --assert-level=error --ieee-asserts=disable "$@"
