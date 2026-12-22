#!/usr/bin/env bash

set -e

cd "$(dirname "$0")"

ZTACHIP_RTL=../../HW/src

GHDL=./ghdl/bin/ghdl

rm -r -f build

mkdir -p build

# Import sources
$GHDL -i --std=08 --work=work --workdir=build -Pbuild \
  "$ZTACHIP_RTL"/*.vhd \
  "$ZTACHIP_RTL"/alu/*.vhd \
  "$ZTACHIP_RTL"/dp/*.vhd \
  "$ZTACHIP_RTL"/ialu/*.vhd \
  "$ZTACHIP_RTL"/pcore/*.vhd \
  "$ZTACHIP_RTL"/fpu/*.vhd \
  "$ZTACHIP_RTL"/soc/*.vhd \
  "$ZTACHIP_RTL"/soc/axi/*.vhd \
  "$ZTACHIP_RTL"/soc/peripherals/*.vhd \
  "$ZTACHIP_RTL"/util/*.vhd \
  "$ZTACHIP_RTL"/top/*.vhd

# Top entity
$GHDL -m --std=08 --work=work --workdir=build soc_base 

# Synthesize: generate Verilog output
$GHDL synth --std=08 --work=work --workdir=build -Pbuild --out=verilog soc_base > build/soc.raw

# GHDL 5 emits an alias for each named VHDL signal but drops synthesis
# attributes. Recover the register behind each alias inside its own
# module. Match signal names, never GHDL's transient register numbers.
awk '
$1 == "module" { unit = $2 }
NR == FNR {
    if ($1 != "assign" || $3 != "=") next
    if ((unit ~ /^scfifow_/ && $2 == "shift_en_r") ||
        (unit == "dp_fifo" && ($2 == "promote_r" || $2 == "refill_r")))
        hint[unit,$4] = "MAX_FANOUT = 64"
    if (unit == "instr_dispatch2" && $2 == "mu_opcode_rr")
        hint[unit,$4] = "MAX_FANOUT = 32"
    if (unit ~ /^pcore_/ && ($2 == "dp_writedata_in_r" || $2 == "gen_writedata_r"))
        hint[unit,$4] = "KEEP = \"TRUE\""
    next
}
$1 == "reg" && (unit,$NF) in hint {
    print "  (* " hint[unit,$NF] " *)"
    delete hint[unit,$NF]
}
{ print }
END {
    for (key in hint)
        print "Warning: missing register for " hint[key] " in GHDL output" > "/dev/stderr"
}
' build/soc.raw build/soc.raw > build/soc.v
mv build/soc.v soc.v
