# Standalone kernel tests

Use the same test on the FPGA and in Verilator. Run Make from the repository root.
For a first check, try the [simple vector addition](../apps/simple/test/README.md).

```sh
make list-kernels
make verify TEST_KERNEL=simple
make run TARGET=verilator TEST_KERNEL=simple
```

The last command repeats until Ctrl+C or an error. On FPGA, open the board
UART at 115200 baud, 8N1. In Verilator, use the terminal that started the run.

The runner prints the module name before calling it, followed by one
`PASS` or `FAIL` when it finishes. Only the runner writes to the test UART. Every line ends in CRLF.
For example, the start of a run with `TEST_KERNEL=all` looks like this.

```text
RUN canny
PASS
RUN color
PASS
RUN dma
```

The LEDs start off. They hold the previous pattern throughout a module,
including its subtests. A pass advances one LED through masks 1, 2, 4, 8
and back to 1. In the example, LED 2 stays on throughout DMA. There is no
timer or delay, so short tests can advance too fast to see. A failure
prints `FAIL`, lights all four LEDs and stops at `kernel_failed`. The
console simulator finishes sending the UART message and exits with a
nonzero status.

## Select a test

`TEST_KERNEL` selects standalone mode. Use the module directory name or
its uppercase spelling. No second switch is needed.

| Command | Result |
| --- | --- |
| `make config TARGET=fpga TEST_KERNEL=CANNY` | Show the entry point, flags and ELF path. |
| `make build TARGET=fpga TEST_KERNEL=all` | Build a single ELF with all registered tests. |
| `make run TARGET=fpga TEST_KERNEL=simple` | Load the board via OpenOCD and run continuously. |
| `make debug TARGET=fpga TEST_KERNEL=nn` | Load the board and stop at main. |
| `make sim TEST_KERNEL=resize` | Start a Verilator GDB session at a kernel dispatch. |
| `make verify TEST_KERNEL=canny` | Run a single iteration under GDB and return the outcome to Make. |

For an FPGA run, program the board and connect USB. The [board launcher](../../tools/toolchain/README.md) starts OpenOCD automatically.
Use [PC simulation or FPGA](../hal/README.md) for bare-metal and MicroPython applications.

`TEST_KERNEL=simple` defines `TEST_KERNEL` and `TEST_KERNEL_SIMPLE`.
`TEST_KERNEL=all` defines `TEST_KERNEL`, `TEST_KERNEL_ALL` and every individual
module flag. The [runner](runner.cpp) runs the selected modules once in
alphabetical order, then starts again. The LED sequence continues across
iterations. The GDB counter `kernel_passes` counts complete iterations.

| Original test source | Standalone coverage |
| --- | --- |
| `test.cpp` | Eight image test calls in canny, color, equalize, gaussian, harris, of and resize. |
| `test_cnn.cpp` | The nn module checks eight CNN operators, including two concatenation cases. |
| `test_llm.cpp` | The llm module keeps all 23 calls in the original sequence. The previously inactive FP32 SwiGLU test stays inactive. |
| `test_dma.m` | The dma module runs 13 transfer cases per iteration for 1,000 iterations. |

The image tests load fixed inputs. Canny, color, Gaussian, Harris, optical
flow and resize compare accelerator results directly with CPU reference
outputs. Equalization keeps `histogram_out.bin` for the second pass. Its
reference kernel takes a lookup table supplied by the caller, so it cannot
independently check how the graph builds that table.

The standalone suite excludes the MobileNet classifier and MobileNet-SSD
models. The object detection kernel still runs with generated inputs.
The simple module adds vector addition. Resize also runs a compact fixture.
Use the FPGA for the full suite. Large tests can take a long time in RTL
simulation.

By default `verify` waits for `kernel_passed` or `kernel_failed`. Two tests
have faster GDB checks. The simple test checks all 20,480 sums, HART order
and AXI overlap. The resize test checks 6,144 bytes from both passes against
a host reference. The continuous resize run also tests seven bitmap sizes.
Use `make run TARGET=verilator TEST_KERNEL=resize` for that coverage.

## Add a module

1. Put the accelerator pair in `SW/apps/foo/kernels/` and CPU code in
   `SW/apps/foo/reference/`.
2. Define `void run_foo()` in `SW/apps/foo/test/test.cpp`. Use a lowercase
   C identifier for the folder. Return after one pass. The runner initializes
   the hardware and handles the loop, UART and LEDs.
3. Run `make list-kernels` and `make verify TEST_KERNEL=foo`. Make generates
   the call list automatically. The compiler defines `TEST_KERNEL_FOO`.

Each test can include the reference headers of other modules. The build
archives the `.c` and `.cpp` files in every reference directory and the linker
pulls in the functions the tests need. Keep inputs identical and outputs
separate. Compute the reference, initialize the accelerator output to an
invalid value, flush the cache, submit the job, wait for completion, then
flush again and compare. Call `test_fail(index, expected, actual)` from
[tests/test.h](test.h) on the first difference.

Make includes the selected module's top-level C++ sources, kernel pairs and
all C and C++ files directly in its test directory. List any required files
from `SW/fs` in `test/files.txt`, one filename per line. Use an optional
`test/test.mk` for extra dependencies, such as the [resize fixture](../apps/resize/test/test.mk).
A test can supply its own `setup.gdb`, `debug.gdb` or `verify.gdb`.

## Inspect a failure

In GDB, stop at `kernel_failed` and inspect these values.

```gdb
print kernel_current
print kernel_passes
print kernel_error_index
print kernel_expected
print kernel_actual
zta log 30
```

A nonnegative index identifies a mismatched element. A value of −1 means
initialization failed. For −2, `kernel_expected` holds the source line of a
legacy `TEST_FAIL()` check. For −3, `kernel_actual` holds the runtime exit code.
