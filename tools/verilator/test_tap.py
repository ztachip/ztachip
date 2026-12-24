# SPDX-License-Identifier: Apache-2.0
"""Headless simple regression and example of agent control through JSON."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
TRACE = HERE / "build/simple/axi.csv"
MAKE = ["make", "--no-print-directory", "TEST_KERNEL=simple"]


def client(*args, reject=False):
    result = subprocess.run([sys.executable, "tap.py", "--json", "--kernel", "simple",
                             "--timeout", "40", *args], cwd=HERE, stdout=subprocess.PIPE,
                            universal_newlines=True, timeout=60)
    data = json.loads(result.stdout)
    if reject:
        if result.returncode == 0 or "error" not in data:
            raise AssertionError("Expected rejection for %r" % (args,))
    elif result.returncode:
        raise RuntimeError(data["error"])
    return data


def check(value, message):
    if not value:
        raise AssertionError(message)


def exercise(baseline):
    first = client("wait")
    check(first["reason"] == "cycle" and first["samples"] == 4, first)
    check(client("triggers")["triggers"] == ["rising pcore.busy"], "Missing GDB trigger")
    client("continue")
    start = client("wait")
    edge = client("history", "2", "cpu.pc", "pcore.busy")["samples"]
    print("PCORE rising edge", json.dumps(edge), flush=True)
    check([row["pcore.busy"] for row in edge] == ["0x0", "0x1"], edge)
    check(edge[-1]["cycle"] == start["cycle"], start)
    registers = client("registers")
    check(len(registers["registers"]) == 32, "Incomplete RISC-V register dump")
    check(client("pcore", "0", "0", "0")["pcore"]["0"] == "0xd800", "Expected x[0] = -10240")
    client("memory", "0", "4")
    client("memory", "0x40000000", "4")
    client("imu", "0", "0", "0")
    client("xreg", "0", "0", "0")
    for cmd in ("memory 0x80000000", "memory 1", "trigger missing.net",
                "trigger axi.rvalid == 2", "cycle 0", "trigger rising axi.rdata"):
        client(*cmd.split(), reject=True)
    check(client("status") == start and client("registers") == registers, "Inspection moved time or CPU")
    check(client("cycle")["cycle"] == start["cycle"]+1, "Failed single cycle")
    client("trigger", "falling pcore.busy")
    stop = client("cycle", "512")
    check(stop["reason"] == "falling pcore.busy", stop)
    client("trigger", "rising axi.write && axi.wstrb == 0xffff")
    client("continue")
    hit = client("wait")
    sample = client("signal", "axi.wdata", "axi.write")
    check(sample["axi.write"] == "0x1" and sample["cycle"] == hit["cycle"], sample)
    # AXI values are sampled just before committing the beat. Use the address
    # from the baseline since the AW channel can be far ahead of W.
    addr = int(baseline[hit["cycle"]])
    before = list(client("memory", str(addr), "4")["memory"].values())
    check(client("cycle")["cycle"] == hit["cycle"]+1, "Write step moved more than one clock")
    after = list(client("memory", str(addr), "4")["memory"].values())
    data = sum(int(word, 16) << (32*i) for i, word in enumerate(after))
    check(before != after and data == int(sample["axi.wdata"], 16), "Incorrect AXI write edge")
    print("AXI write committed at cycle", hit["cycle"], flush=True)
    client("release")


def main():
    # Two identical runs, including the same target, model and clock settings.
    subprocess.run(MAKE + ["verify"], cwd=HERE, check=True)
    expected = TRACE.read_bytes()
    writes = {}
    for record in expected.decode().splitlines()[1:]:
        cycle, direction, address, _ = record.split(",")
        if direction == "W":
            writes[int(cycle)] = address
    commands = """zta signals pcore.busy
zta signal cpu.pc
zta trigger rising pcore.busy
zta triggers
zta cycle 3
vector-add-check
detach
quit
"""
    with tempfile.TemporaryFile(mode="w+") as log, tempfile.TemporaryFile(mode="w+") as source:
        source.write(commands)
        source.seek(0)
        run = subprocess.Popen(MAKE + ["sim", "TAP=manual"], cwd=HERE, stdin=source,
                               stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            exercise(writes)
            check(run.wait(timeout=180) == 0, "GDB session failed")
            log.seek(0)
            check("PASS simple, 20480 INT16 sums checked" in log.read(), "Missing vector check")
            check(TRACE.read_bytes() == expected, "AXI trace changed across a freeze")
        except BaseException:
            if run.poll() is None:
                os.killpg(run.pid, 15)
                run.wait(timeout=10)
            log.seek(0)
            print(log.read(), file=sys.stderr)
            raise
    print("PASS Signal Tap, all sums verified and AXI traces identical")


if __name__ == "__main__":
    main()
