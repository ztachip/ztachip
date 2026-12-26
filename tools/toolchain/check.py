#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check a release without a board, or validate the selected GDB before connecting."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

SDK = Path(__file__).resolve().parents[2]


def run(*args, **kwargs):
    r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       timeout=20, text=True, **kwargs)
    if r.returncode:
        raise RuntimeError(f"{args[0]} failed (exit {r.returncode})\n{r.stdout.strip()}")
    return r.stdout


def debugger(program, private=False):
    file = shutil.which(program)
    if not file:
        raise RuntimeError(f"Cannot execute {program}")
    # Check the actual commands needed by the CLI and adapter. --version
    # alone succeeds even when the Python standard library is incomplete.
    output = run(file, "-nx", "-q", "-batch", "-ex", "set architecture riscv:rv32",
                 "-ex", "python import gdb, sys; print('ZTA GDB', gdb.VERSION, 'Python', sys.version.split()[0])",
                 "-ex", "source " + str(SDK / "tools/gdb/zta.py"),
                 "-ex", "help zta status", "-ex", "source " + str(SDK / "tools/vscode/zta_panel.py"),
                 "-ex", "help zta-ui")
    if "ZTA GDB " not in output or "Traceback" in output or (private and "Python 3.8." not in output):
        raise RuntimeError(f"Invalid RISC-V GDB or Python environment\n{output.strip()}")
    if private:
        print(next(line for line in output.splitlines() if line.startswith("ZTA GDB ")))
    return os.path.abspath(file)


def check(home):
    cross = str(home / "riscv/bin/riscv32-unknown-elf-")
    with tempfile.TemporaryDirectory() as work:
        elf = Path(work) / "check.elf"
        for suffix, lang in [("gcc", "c"), ("g++", "c++")]:
            run(cross + suffix, "-x", lang, "-march=rv32im", "-mabi=ilp32",
                "-nostartfiles", "-Wl,-e,main", "-", "-o", elf,
                input="#include <stdint.h>\nint main(void){return 0;}\n")
        run(cross + "objcopy", "-O", "binary", elf, elf.with_suffix(".bin"))
        if "elf32-littleriscv" not in run(cross + "objdump", "-f", elf):
            raise RuntimeError("Expected a 32-bit RISC-V ELF")
    print("RV32IM GCC/G++", run(cross + "gcc", "-dumpfullversion").strip())
    debugger(cross + "gdb", private=True)
    targets = run(home / "bin/openocd", "-c", "echo [target types]; echo [adapter list]; shutdown")
    if not {"vexriscv", "ftdi"} <= set(targets.split()):
        raise RuntimeError("OpenOCD needs VexRiscv and FTDI")
    print("OpenOCD with VexRiscv and FTDI OK")


if __name__ == "__main__":
    try:
        if sys.argv[1] == "--gdb":
            print(debugger(sys.argv[2]))
        else:
            check(Path(sys.argv[1]))
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as exc:
        sys.exit(f"ZTACHIP tool check failed. {exc}\nCheck your overrides. Use sudo ./install-toolchain.sh only for first setup or a clean reinstall.")
