#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
tools=$(cd "$(dirname "$0")" && pwd)
cd "$1"
echo "Extracting GCC 13.2, GDB 13.2 and its private Python runtime..."
mkdir -p sdk/bin openocd
tar -xzf riscv.tar.gz --strip-components=1 -C sdk
tar -xzf py38.tar.gz -C sdk python/lib/libpython3.8.so.1.0 python/lib/python3.8
gdb=sdk/riscv/bin/riscv32-unknown-elf-gdb
mv "$gdb" "$gdb.real"
install -m 755 "$tools/gdb.sh" "$gdb"

echo "Building SpinalHDL OpenOCD with FTDI support..."
tar -xzf ocd.tar.gz --strip-components=1 -C openocd
tar -xzf jim.tar.gz --strip-components=1 -C openocd/jimtcl
cd openocd
unset CROSS CROSS_COMPILE CC CXX AR AS LD RANLIB STRIP
./bootstrap nosubmodule
./configure --enable-ftdi --enable-dummy --disable-werror --disable-internal-libjaylink --disable-jlink
make -s -j"${JOBS:-4}" MAKEINFO=true
install -m 755 src/openocd ../sdk/bin/openocd
cp -R tcl ../sdk/scripts
