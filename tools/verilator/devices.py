# SPDX-License-Identifier: Apache-2.0
"""Local UART and GPIO files for one standalone simulation."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def prepare(root):
    (root / "button").write_text("0\n")
    (root / "led").write_text("0\n")
    (root / "uart.in").write_bytes(b"")
    (root / "uart.out").write_bytes(b"")


def session(env):
    # Local files keep frequent pin polling off VirtualBox shared folders.
    work = tempfile.TemporaryDirectory(prefix="zta-io-", dir="/tmp")
    prepare(Path(work.name))
    env["ZTA_SIM_DEVICES"] = work.name
    print("Kernel UART and GPIO in", work.name, flush=True)
    return work


if __name__ == "__main__":
    env = os.environ.copy()
    with session(env):
        try:
            sys.exit(subprocess.call(["build/zta-sim", "--run-kernel", "--elf", *sys.argv[1:]], env=env))
        except KeyboardInterrupt:
            sys.exit(130)
