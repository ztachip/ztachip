#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Signal Tap client for interactive use and headless automation."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import socket
import sys
import time

ROOT = Path(__file__).resolve().parent
HELP = """Commands (default is an interactive console)
  wait | status                        Wait for a hold, or query it once
  list [FILTER]                        List configured probes even before building
  signals [FILTER]                     List compiled probes in the frozen session
  signal NAME [NAME ...]               Read the frozen sample
  history [N [NAME ...]]               Newest N samples, oldest first (1..16384)
  registers                            RISC-V x0..x31
  memory ADDRESS [WORDS]               Physical TCM, DDR or SRAM, aligned 32-bit
  pcore VM CORE ROW                    Physical 8 x 16-bit row (0..255)
  xreg VM CORE ROW                     Physical 8 x 32-bit row (0..127)
  imu VM CORE THREAD                   I0..I3 and P0..P3 (thread 0..15)
  trigger EXPR | triggers | clear       Arm, list or remove one-shot triggers
  cycle [N]                            Advance up to N cycles and hold again
  continue                             Resume, keeping pending triggers
  release                              Clear any triggers and resume
  quit                                 Leave console, keep freeze
Start with make sim TEST_KERNEL=simple TRIGGER='rising pcore.busy'
Quote trigger expressions containing shell operators. Use --json for agents.
"""


class TapError(Exception):
    pass


def find_hold(kernel):
    matches = []
    for file in Path("/tmp").glob("zta-tap-*/port"):
        try:
            folder = file.parent
            if folder.is_symlink() or folder.stat().st_uid != os.getuid():
                continue
            with (folder / "session.json").open() as meta:
                try:
                    fcntl.flock(meta, fcntl.LOCK_SH | fcntl.LOCK_NB)
                    continue  # No launcher owns the session any more.
                except BlockingIOError:
                    info = json.load(meta)
            if info["root"] != str(ROOT) or (kernel and info["kernel"] != kernel):
                continue
            matches.append((int(file.read_text()), info["key"]))
        except (OSError, ValueError, KeyError):
            continue
    if len(matches) > 1:
        raise TapError("Multiple simulations frozen. Select one using --kernel NAME.")
    return matches[0] if matches else None


def request(line, kernel=None, timeout=0):
    """Wait only for discovery. Never retry a command after transmitting it."""
    if not line.isascii() or not line.isprintable() or len(line) > 2048:
        raise TapError("Expected a single line of up to 2048 ASCII characters")
    until = time.monotonic() + timeout
    while True:
        address = find_hold(kernel)
        if address:
            port, key = address
            try:
                peer = socket.create_connection(("127.0.0.1", port), timeout=2)
                break
            except ConnectionRefusedError:
                pass
        if time.monotonic() >= until:
            raise TapError("No frozen simulation found. Use wait or check the trigger and kernel.")
        time.sleep(0.05)
    with peer:
        peer.settimeout(120)
        peer.sendall((key + "\n" + line + "\n").encode("ascii"))
        with peer.makefile("r", encoding="ascii") as inp:
            answer = inp.read()
    if not answer.endswith("\n"):
        raise TapError("Incomplete reply. Check status before repeating a command.")
    if answer.startswith("error "):
        raise TapError(answer[6:].strip())
    return answer


def decode(command, text):
    lines = text.splitlines()
    op = command.split()[0]
    if text.startswith("frozen "):
        state, cycle, samples, cpu, reason = text.strip().split(" ", 4)
        return dict(state=state, cycle=int(cycle), samples=int(samples),
                    gdb_stop_pending=cpu == "halted", reason=reason)
    if op in ("signal", "history"):
        fields = lines[0].split()
        rows = []
        for line in lines[1:]:
            row = dict(zip(fields, line.split()))
            row["cycle"] = int(row["cycle"])
            rows.append(row)
        return {"samples": rows} if op == "history" else rows[0]
    if op == "triggers":
        return {"triggers": [] if lines == ["none"] else lines}
    if op in ("signals", "list"):
        return {"signals": {k: int(v) for k, v in (line.split() for line in lines if line.strip())}}
    if op in ("memory", "registers", "pcore", "xreg", "imu"):
        return {op: dict(line.split() for line in lines)}
    return {"result": text.strip()}


def main():
    parser = argparse.ArgumentParser(description=__doc__, epilog=HELP,
                                     formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--kernel", help="Name of the kernel to inspect")
    parser.add_argument("--json", action="store_true", help="Print one JSON response per command")
    parser.add_argument("--timeout", type=float, default=180, help="Seconds to wait for a freeze")
    parser.add_argument("command", nargs="*")
    args = parser.parse_args()
    interactive = not args.command
    command = " ".join(args.command) if not interactive else "wait"
    while True:
        try:
            if command.startswith("zta "):
                command = command[4:]
            if command in ("exit", "quit"):
                return 0
            if command in ("help", "?"):
                print(HELP)
            elif command:
                wait = command == "wait"
                if wait:
                    command = "status"
                if command.split()[0] == "list":
                    from tap_signals import signals
                    pattern = command.partition(" ")[2].lower()
                    reply = "".join("%s %d\n" % (name, width) for name, width, _ in signals()
                                    if pattern in name.lower())
                else:
                    reply = request(command, args.kernel, args.timeout if wait else 0)
                if args.json:
                    print(json.dumps(decode(command, reply)), flush=True)
                else:
                    print(reply, end="", flush=True)
                if reply == "resumed\n":
                    return 0
        except (TapError, OSError) as exc:
            if args.json:
                print(json.dumps({"error": str(exc)}), flush=True)
            else:
                print("Signal Tap:", exc, file=sys.stderr)
            if not interactive or command == "status":
                return 1
        if not interactive:
            return 0
        try:
            command = input("" if args.json else "(tap) ").strip()
        except EOFError:
            return 0


if __name__ == "__main__":
    sys.exit(main())
