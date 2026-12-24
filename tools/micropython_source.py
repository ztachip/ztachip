# SPDX-License-Identifier: Apache-2.0
"""Use a local MicroPython tree or populate the SDK's versioned build cache."""
import hashlib
from pathlib import Path
import shutil
import sys
import tarfile
import tempfile
import urllib.request

VERSION = "1.24.1"
SHA256 = "a291173de1d680786a66dd2381805b6d134defaecea670a560dc7e7d8de540ad"
URL = "https://codeload.github.com/micropython/micropython/tar.gz/refs/tags/v" + VERSION


def prepare(root):
    if (root / "py/py.mk").is_file():
        return
    # Only populate a versioned SDK cache. A user-supplied source tree stays
    # read-only. The VirtualBox build uses the second path for all targets.
    name = "micropython-" + VERSION
    caches = (Path(__file__).resolve().parents[1] / "build/deps" / name,
              Path.home() / ".cache/ztachip/deps" / name)
    if root.exists() or root.resolve() not in {p.resolve() for p in caches}:
        sys.exit("Set MICROPY_DIR to the upstream MicroPython source tree containing py/py.mk.")
    root.parent.mkdir(parents=True, exist_ok=True)
    print("Fetching MicroPython v%s into %s" % (VERSION, root), flush=True)
    with tempfile.TemporaryDirectory(dir=root.parent) as work:
        archive = Path(work) / "source.tar.gz"
        with urllib.request.urlopen(URL, timeout=90) as response, archive.open("wb") as dst:
            shutil.copyfileobj(response, dst)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
            sys.exit("The MicroPython archive does not match the pinned release.")
        with tarfile.open(archive) as tar:
            for member in tar:
                if member.isfile() and member.name.startswith(name + "/") and ".." not in Path(member.name).parts:
                    target = Path(work) / member.name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with tar.extractfile(member) as source, target.open("wb") as dest:
                        shutil.copyfileobj(source, dest)
        try:
            (Path(work) / name).rename(root)
        except OSError:
            if not (root / "py/py.mk").is_file():
                raise


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
