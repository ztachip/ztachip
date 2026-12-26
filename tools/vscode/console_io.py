# SPDX-License-Identifier: Apache-2.0
"""Connect stdin and stdout to a board or simulator. FDs 3/4 carry status and controls."""
import fcntl
import os
from pathlib import Path
import select
import signal
import socket
import subprocess
import sys
import termios
import tty


def ready(value):
    os.write(3, (value + "\n").encode())


def copy(src, dst):
    data = os.read(src, 8192)
    if not data:
        return False
    while data:
        data = data[os.write(dst, data):]
    return True


def relay(fd):
    while True:
        for src in select.select([fd, 0], [], [])[0]:
            if not copy(src, 1 if src == fd else fd):
                return


def pc_terminal():
    # GDB launches the only sim_pc process. Keep the slave open so the
    # master stays readable across debugger startup and the stop at main.
    master, slave = os.openpty()
    try:
        tty.setraw(slave)  # Deliver REPL control keys directly, including Ctrl+D.
        ready(os.ttyname(slave))
        relay(master)
    finally:
        os.close(slave)
        os.close(master)


def board(path):
    with open(path, "r+b", buffering=0) as dev:
        fd = dev.fileno()
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        old = termios.tcgetattr(fd)
        try:
            tty.setraw(fd)
            attr = termios.tcgetattr(fd)
            attr[2] &= ~(termios.CSTOPB | termios.CRTSCTS)
            attr[2] |= termios.CLOCAL | termios.CREAD
            attr[4] = attr[5] = termios.B115200
            termios.tcsetattr(fd, termios.TCSANOW, attr)
            ready("serial")
            relay(fd)
        finally:
            termios.tcsetattr(fd, termios.TCSANOW, old)


def verilator(elf, debug):
    sys.path.insert(0, str(Path.cwd() / "tools/verilator"))
    import devices
    import tempfile
    env = os.environ.copy()
    for name in ("ZTA_TAP_DIR", "ZTA_TAP_KEY", "ZTA_TRIGGER"):
        env.pop(name, None)
    with tempfile.TemporaryDirectory(prefix="zta-vscode-", dir="/tmp") as directory:
        root = Path(directory)
        devices.prepare(root)
        env["ZTA_SIM_DEVICES"] = directory
        command = ["tools/verilator/build/zta-sim", "--elf", elf, "--profile", "gen1"]
        if debug:
            with socket.socket() as candidate:
                candidate.bind(("127.0.0.1", 0))
                port = str(candidate.getsockname()[1])
            command.extend(["--gdb", port])
        else:
            command.append("--run-kernel")
        # Only the RTL process yields priority to the desktop. The console,
        # GDB and the editor retain normal priority, as do CLI simulations.
        command = ["nice", "-n", "10"] + command
        with subprocess.Popen(command, env=env, stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE if debug else None) as sim:
            try:
                if debug:
                    for line in sim.stdout:
                        if line.startswith(b"GDB ready:"):
                            break
                    else:
                        raise RuntimeError("HW simulator exited before GDB was ready.")
                    ready("127.0.0.1:" + port)
                else:
                    ready("serial")
                streams = [0] if debug else [0, 4]
                paused = False
                with open(root/"uart.in", "ab", buffering=0) as tx, open(root/"uart.out", "rb") as rx:
                    while True:
                        if debug:
                            data = rx.read(8192)
                            if data:
                                sys.stdout.buffer.write(data)
                                sys.stdout.buffer.flush()
                        if sim.poll() is not None:
                            return sim.returncode
                        readable = select.select(streams, [], [], 0.05)[0]
                        if 0 in readable and not copy(0, tx.fileno()):
                            return 0
                        if 4 in readable:
                            # Only non-debug runs use OS suspension. A debugger
                            # must stop the RISC-V via GDB to service probes.
                            op = os.read(4, 1)
                            if not op:
                                return 0
                            if op == b"P" and not paused:
                                sim.send_signal(signal.SIGSTOP)
                                event = os.waitid(os.P_PID, sim.pid, os.WSTOPPED | os.WEXITED | os.WNOWAIT)
                                if event.si_code != os.CLD_STOPPED:
                                    return sim.wait()
                                paused = True
                            elif op == b"C" and paused:
                                sim.send_signal(signal.SIGCONT)
                                paused = False
                            ready("paused" if paused else "running")
            finally:
                if sim.poll() is None:
                    sim.terminate()
                    # A stopped child needs SIGCONT to process SIGTERM.
                    sim.send_signal(signal.SIGCONT)


def stop(*_):
    raise SystemExit(0)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, stop)
    try:
        if sys.argv[1] == "pc":
            pc_terminal()
        elif sys.argv[1] == "board":
            board(sys.argv[2])
        else:
            sys.exit(verilator(sys.argv[2], sys.argv[1] == "debug"))
    except (OSError, RuntimeError) as exc:
        sys.exit(str(exc))
