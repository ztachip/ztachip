#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Hold a local OpenOCD server for a GDB command or a VS Code control pipe."""
import argparse
import contextlib
import errno
import fcntl
import os
import re
from pathlib import Path
import select
import signal
import socket
import subprocess
import sys
import tempfile
import time

CONFIG = Path(__file__).resolve().parent
LOCAL = {"localhost", "127.0.0.1"}


def occupied(port=3333):
    # Opening and closing a probe connection to the single-client GDB port
    # can reset the board or consume its only debugger slot.
    with socket.socket() as sock:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            sock.bind(("127.0.0.1", port))
        except OSError as err:
            if err.errno != errno.EADDRINUSE:
                raise
            return True
        return False


def existing_board():
    # Only query the local OpenOCD Tcl service. Do not reset an unknown listener.
    try:
        with socket.create_connection(("127.0.0.1", 6666), timeout=2) as client:
            client.sendall(b"saxon.cpu0 curstate\x1a")
            reply = b""
            deadline = time.monotonic() + 2
            while len(reply) < 256 and time.monotonic() < deadline:
                data = client.recv(256)
                if not data:
                    break
                reply += data
                if b"\x1a" in reply:
                    return reply.strip() in (b"halted\x1a", b"running\x1a")
    except OSError:
        pass
    return False


def stop(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=3)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()


def start(log, port):
    home = Path(os.environ.get("ZTA_TOOLCHAIN_HOME", "/opt/ztachip"))
    exe = os.environ.get("ZTA_OPENOCD_BIN", str(home / "current/bin/openocd"))
    cmd = [exe, "-c", "bindto 127.0.0.1; tcl_port disabled; telnet_port disabled"]
    scripts = home / "current/scripts"
    if scripts.is_dir() and not os.getenv("ZTA_OPENOCD_BIN"):
        cmd.extend(["-s", str(scripts.resolve())])
    cwd = CONFIG
    custom = os.getenv("ZTA_OPENOCD_CONFIG")
    if custom:
        cfg = Path(custom).resolve(strict=True)
        cwd = cfg.parent
        cmd.extend(["-c", f"gdb_port {port}", "-f", str(cfg), "-c", "init",
                    "-c", 'set zta_cpu [target current]; echo "ZTA_READY [$zta_cpu curstate]"'])
    else:
        cmd.extend(["-f", "usb_connect.cfg"])
        speed = os.getenv("ZTA_JTAG_KHZ", "30000")
        if not speed.isdecimal() or not 1 <= int(speed) <= 30000:
            raise RuntimeError("Set the JTAG clock between 1 and 30000 kHz.")
        if speed != "30000":
            cmd.extend(["-c", "adapter speed " + speed])
        serial = os.getenv("ZTA_JTAG_SERIAL")
        if serial:
            if not re.fullmatch(r"[a-zA-Z0-9_.-]+", serial):
                raise RuntimeError("Invalid adapter serial number.")
            cmd.extend(["-c", "adapter serial " + serial])
        cmd.extend(["-c", "set MURAX_CPU0_YAML cpu0.yaml", "-f", "soc_init.cfg",
                    "-c", 'echo "ZTA_READY [saxon.cpu0 curstate]"'])
    print(f"Starting OpenOCD at localhost:{port}", file=sys.stderr, flush=True)
    return subprocess.Popen(cmd, cwd=cwd, start_new_session=True,
                            stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)


def output(log):
    # pread avoids moving the child's write offset.
    return os.pread(log.fileno(), 8192, max(0, os.fstat(log.fileno()).st_size - 8192)).decode(errors="replace")


def wait_ready(child, log, port):
    deadline = time.monotonic() + 20
    while child.poll() is None and time.monotonic() < deadline:
        text = output(log)
        if "ZTA_READY " in text:
            ready = "ZTA_READY halted" in text or (os.getenv("ZTA_OPENOCD_CONFIG") and "ZTA_READY running" in text)
            if not ready or "Target not examined yet" in text:
                break
            if occupied(port):
                return
        time.sleep(0.05)
    raise RuntimeError("OpenOCD could not prepare the target. Check the board config, USB passthrough, "
                       "USB permissions and FPGA programming.\n" + output(log)[-1400:])


@contextlib.contextmanager
def server(endpoint):
    host, _, number = endpoint.rpartition(":")
    if not number.isdigit() or not 0 < int(number) <= 65535:
        raise RuntimeError("Use host:port for the OpenOCD endpoint.")
    port = int(number)
    if (host not in LOCAL or (port != 3333 and not os.getenv("ZTA_OPENOCD_CONFIG")) or
            os.getenv("ZTA_AUTO_OPENOCD", "yes").lower() in ("0", "no", "false")):
        yield None
        return
    cache = Path(os.getenv("XDG_CACHE_HOME") or Path.home() / ".cache") / "ztachip"
    cache.mkdir(mode=0o700, parents=True, exist_ok=True)
    with (cache / f"board-{port}.lock").open("a") as lock:
        # A restart may arrive while the last server is shutting down.
        deadline = time.monotonic() + 4
        while True:
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                if time.monotonic() >= deadline:
                    raise RuntimeError("Another ZTACHIP session is using this board.")
                time.sleep(0.1)
        if occupied(port):
            if os.getenv("ZTA_OPENOCD_CONFIG") or os.getenv("ZTA_JTAG_SERIAL") or os.getenv("ZTA_JTAG_KHZ", "30000") != "30000":
                raise RuntimeError(f"Port {port} is in use. Stop the existing server to apply JTAG settings, "
                                   "or choose External server.")
            if not existing_board():
                raise RuntimeError("Port 3333 is busy. Cannot verify saxon.cpu0 via OpenOCD Tcl port 6666. "
                                   "Close the other session or select manual OpenOCD.")
            print("Reusing external OpenOCD at localhost:3333", file=sys.stderr, flush=True)
            yield None
            return
        with tempfile.NamedTemporaryFile(dir=cache, delete=False) as log:
            # Keep the last server log for diagnostics even on startup failure.
            path = cache / f"openocd-{port}.log"
            os.replace(log.name, path)
            print("OpenOCD log", path, file=sys.stderr, flush=True)
            child = start(log, port)
            try:
                wait_ready(child, log, port)
                yield child
                if child.poll() is not None:
                    raise RuntimeError("OpenOCD exited unexpectedly.\n" + output(log)[-600:])
            finally:
                stop(child)


def interrupted(signum, frame):
    raise SystemExit(128 + signum)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("endpoint")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGHUP, interrupted)
    with server(args.endpoint) as child:
        if args.command:
            # GDB shares the foreground terminal and handles Ctrl+C itself.
            debugger = subprocess.Popen(args.command)
            signal.signal(signal.SIGINT, lambda *_: None)
            try:
                return debugger.wait()
            finally:
                stop(debugger)
        # The adapter owns the pipe. EOF also cleans up after an extension crash.
        print("READY", flush=True)
        while child is None or child.poll() is None:
            if select.select([sys.stdin], [], [], 0.25)[0] and not os.read(0, 1):
                return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError) as exc:
        sys.exit("ZTACHIP board launch failed. " + str(exc))
    except KeyboardInterrupt:
        sys.exit(130)
