"""Launch one local simulator and GDB session, then reap the simulator."""
import argparse
import fcntl
import json
import os
import pathlib
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import devices

p = argparse.ArgumentParser()
p.add_argument("mode", choices=["smoke","hal","sim","verify"])
p.add_argument("--kernel", help="Standalone test module under SW/apps/")
p.add_argument("--gdb", default="gdb-multiarch")
p.add_argument("--elf")
args, options = p.parse_known_args()
if not shutil.which(args.gdb):
    sys.exit("Cannot find " + args.gdb + ". Install gdb-multiarch or set GDB=/path/to/gdb.")
batch = args.mode != "sim"
if args.mode != "smoke" and not args.elf:
    p.error("Specify the test ELF")
elf = pathlib.Path(args.elf if args.mode != "smoke" else "build/smoke.elf").resolve()
if not elf.is_file():
    sys.exit("Build the ELF first: " + str(elf))
if any(opt in options for opt in ("--gdb", "--elf", "--help", "--verbose")):
    p.error("Only pass DDR options after --elf FILE")
with socket.socket() as candidate:
    candidate.bind(("127.0.0.1",0))
    port = str(candidate.getsockname()[1])
cmd = ["build/zta-sim", "--elf", str(elf), "--gdb", port] + options
scripts = {
    "smoke": ["smoke.gdb"],
    "hal": ["hal.gdb"],
}
if args.mode in ("sim", "verify"):
    if not args.kernel or args.kernel in (".", "..") or pathlib.Path(args.kernel).name != args.kernel:
        p.error("Specify one standalone directory name with --kernel NAME")
    case = pathlib.Path("../../SW/apps") / args.kernel / "test"
    def script(name):
        custom = case / name
        return str(custom if custom.is_file() else pathlib.Path(name))
    scripts[args.mode] = [script("setup.gdb"), script("debug.gdb" if args.mode == "sim" else "verify.gdb")]
elif args.kernel is not None:
    p.error("--kernel is only valid for sim or verify")

# GDB owns the first terminal. A second terminal or headless client owns
# the hold. Session discovery stays off VirtualBox shared folders.
env = os.environ.copy()
env.pop("ZTA_TAP_DIR", None)
env.pop("ZTA_TAP_KEY", None)
env.pop("ZTA_TRIGGER", None)
trigger = env.get("TRIGGER", "").strip()
if args.mode in ("sim", "verify"):
    pins = devices.session(env)
if args.mode == "sim":
    directory = tempfile.TemporaryDirectory(prefix="zta-tap-", dir="/tmp")
    env["ZTA_TAP_DIR"] = directory.name
    env["ZTA_TAP_KEY"] = secrets.token_hex(24)
    session = dict(kernel=args.kernel, pid=os.getpid(),
                   root=str(pathlib.Path.cwd()), key=env["ZTA_TAP_KEY"])
    locator = (pathlib.Path(directory.name) / "session.json").open("w")
    fcntl.flock(locator, fcntl.LOCK_EX)
    json.dump(session, locator)
    locator.flush()
    if trigger:
        env["ZTA_TRIGGER"] = trigger
    scripts["sim"].insert(-1, "tap_gdb.py")
    if env.get("TAP") == "manual":
        scripts["sim"].pop()
elif trigger:
    p.error("Signal triggers require make sim. Batch verification cannot be frozen.")

gdb = [args.gdb, "-q", "-nx", str(elf), "-ex", "target remote 127.0.0.1:" + port]
if batch:
    gdb.insert(1, "-batch")
for script in scripts[args.mode]:
    gdb += ["-x", script]
# Keep terminal Ctrl-C with GDB. It sends the interrupt through RSP.
with subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, text=True, start_new_session=True) as sim:
    try:
        for line in sim.stdout:
            print(line, end="", flush=True)
            if line.startswith("GDB ready:"):
                break
        else:
            sys.exit("Simulator failed before GDB attach")
        # A terminal interrupt belongs to the interactive GDB child.
        if not batch:
            signal.signal(signal.SIGINT, lambda *_: None)
        try:
            limit = int(os.getenv("VERIFY_TIMEOUT", "180" if args.mode != "verify" else "0"))
            result = subprocess.run(gdb, timeout=limit if batch and limit else None)
        except subprocess.TimeoutExpired:
            sys.exit("GDB timed out after %d seconds. Check the simulated program for a stalled job." % limit)
        if result.returncode:
            sys.exit(result.returncode)
        if sim.wait(timeout=5):
            sys.exit("Simulator failed")
    finally:
        if sim.poll() is None:
            sim.terminate()
        print(sim.stdout.read(), end="")
