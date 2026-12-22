# SPDX-License-Identifier: Apache-2.0
"""Check 7+9 LOG_ID limits with the built host compiler and a temporary kernel."""
from pathlib import Path
import re
import subprocess
import tempfile

sw = Path(__file__).resolve().parents[3] / "SW"


def run(args, expected_error=None):
    result = subprocess.run(args, cwd=sw, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    if expected_error:
        assert result.returncode and expected_error in result.stdout, result.stdout
    else:
        assert result.returncode == 0, result.stdout
    return result.stdout


with tempfile.TemporaryDirectory(dir=sw) as work:
    directory = Path(work)
    kernel = directory / "limit.m"
    p = directory / "limit.x.p"
    run(["gcc", "-E", "-x", "c", "apps/main/kernels/main.p", "-o", str(p)])

    def compile_kernel(module, sites, error=None):
        kernel.write_text(">DECLARE_MODULE;\n" + ">FPU_EXE;\n" * sites)
        run(["./compiler/compiler", "--trace-module=%d" % module,
             str(kernel.relative_to(sw)), str(p.relative_to(sw))], error)

    compile_kernel(127, 511)
    header = (directory / "limit.m.h").read_text()
    ids = [int(k) for k in re.findall(r"ZTA_TRACE_RUN\((\d+)\)", header)]
    assert ids == list(range(65025, 65536))
    assert "65535 limit.m:512" in header
    compile_kernel(127, 512, "command 512 exceeds limit 511")
    compile_kernel(128, 1, "1..127")
    compile_kernel(0, 1, "1..127")
    modules = ["test%d.m" % i for i in range(128)]
    run(["make", "-f", "makefile.kernels", "-n", "kernels",
         "KERNEL_SRCS=" + " ".join(modules)], "128 modules, limit 127")
print("PASS 511 sites, LOG_ID 65535, module and command overflow rejection")
