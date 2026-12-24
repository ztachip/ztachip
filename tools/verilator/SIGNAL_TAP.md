# Signal Tap for the ZTACHIP Verilator simulator

Signal Tap pauses both simulated clocks at a selected main-clock cycle. The
RISC-V pipeline, accelerator, memory model and counters stay at that sample.
GDB remains inside its outstanding run request. Use a second shell in the
same Linux VM or an agent to inspect signals, advance clocks or release the
hold. The client needs Python 3 and uses the standard library. No GUI,
FPGA build or extra package is required.

## First run

Extract the update over the repository that already runs the standalone
vector-add example. The ZIP starts with `tools/verilator/`. Run the following
commands from the repository root. Make regenerates the simulation wrapper
on the next build. Keep the two terminals in the same checkout.

In terminal 1, run

```sh
make sim TEST_KERNEL=simple TRIGGER='rising pcore.busy'
```

Wait for the message beginning with `Signal Tap frozen`. In terminal 2, run

```sh
python3 tools/verilator/tap.py
```

At the `(tap)` prompt try

```text
status
history 4 cpu.pc cpu.valid pcore.busy vm0.pcore.busy vm1.pcore.busy
pcore 0 0 0
status
cycle 1
status
trigger rising axi.write && axi.wstrb == 0xffff
continue
```

Both initial status readings should have the same cycle. A single step
advances one main cycle, including two fast-clock edges. The first PCORE
row starts with `0xd800` for the original vector-add input. The next trigger
catches a full-width write. Reconnect in terminal 2 and enter

```sh
python3 tools/verilator/tap.py
```

```text
history 4 axi.wvalid axi.wready axi.wdata
release
```

Terminal 1 should finish with `PASS simple, 20480 INT16 sums checked`.
Use `detach` and `quit` in GDB. During a hold, `quit` or EOF in the tap console
leaves the simulation frozen. To recover, run `python3 tools/verilator/tap.py release`.
A hold has no automatic timeout. Interrupting GDB can queue an interrupt for
after release. Use the tap client to end the hold.

## Headless automation

Run the full regression from one shell with

```sh
make -C tools/verilator test-tap
```

The test runs an uninterrupted baseline and drives another session from
Python. It checks the PCORE transition, repeated reads, single stepping,
a falling edge, a complete AXI data write and the result of all 20,480 sums.
The CSV traces must match byte for byte, including transaction cycles.
See `test_tap.py` for a working example using JSON and exit codes.

For a custom capture, an agent can run this script in the repository root.
The agent controls GDB through its input and Signal Tap through a separate
local connection. The release command ends the hold even after a read error.

```sh
set -eu
tap() { python3 tools/verilator/tap.py --kernel simple --json "$@"; }
printf 'detach\nquit\n' | make sim TEST_KERNEL=simple TRIGGER='rising pcore.busy' > run.log 2>&1 &
job=$!
tap --timeout 300 wait
trap 'tap release || true' EXIT
tap history 16 cpu.pc cpu.valid pcore.busy axi.read axi.write > capture.json
tap cycle 1
tap signal cpu.pc pcore.busy
tap release
trap - EXIT
wait "$job"
grep 'PASS simple' run.log
```

The client prints one JSON object per command. Numbers for cycles and widths
are integers. Probe and register values are hexadecimal strings to preserve
all 128 bits. History is ordered from oldest to newest and includes the trigger.
An error produces a nonzero exit code. `wait` waits up to 180 seconds by
default. `status` checks once. A timeout only stops the client. Check the
simulator output for a build error, an earlier GDB stop or an unmatched trigger.
Use one session per kernel, since each kernel has its own build and trace files.

## Choose probes and triggers

Discover configured aliases before the build, or see the live set using
`signals [FILTER]` while frozen. The Make command also shows the RTL paths.

```sh
make -C tools/verilator list-signals FILTER=axi
python3 tools/verilator/tap.py --json list pcore
```

| Expression | When it fires |
| --- | --- |
| `rising pcore.busy` | Both VMs were idle and at least one is now busy |
| `falling vm0.pcore.busy` | VM0 stops computing |
| `change dp.fifo.count` | The FIFO occupancy changes |
| `axi.rvalid && !axi.rready` | The read channel has valid data and the receiver is waiting |
| `axi.read && axi.write` | Read and write data transfer on the same edge |
| `axi.arvalid && axi.arready && axi.araddr == 0x100000` | A specific read address is accepted |
| `cpu.valid && cpu.pc == 0x4000` | The decode stage contains that PC |

The expression language supports unsigned decimal and hexadecimal constants,
`==`, `!=`, `<`, `<=`, `>`, `>=`, `!` on a signal, `&&` and `||`.
AND has priority over OR. Parentheses are unsupported. Rising and falling
edges require a one-bit probe. Edge and change tests need two samples.
Level conditions can match the first sample. Up to six expressions can be
armed at once. A matching expression is removed automatically.

Use `trigger EXPR` while frozen to arm the next condition, `triggers` to
list remaining conditions and `clear` to remove them. `continue` resumes with
remaining conditions. `release` clears them and resumes. Both commands close
the tap console. Use `wait` to catch the next trigger. Ordinary GDB stops
still take effect. Batch `make verify` rejects triggers to avoid waiting for
an unattended hold.

Add custom aliases in `tools/verilator/tap.probes` using a unique name, width
from 1 to 128, and a hierarchical net path starting at `dut`. Inspect
`tools/verilator/build/soc_sim.v` for the current GHDL hierarchy. Prefer
named signals. Generated temporary names can change with RTL or GHDL versions.
Run `make sim` again to compile new probes. Unresolved paths cause a build
error and an incorrect width fails at simulator startup.

## GDB commands before a freeze

Start a standalone kernel at its setup prompt using

```sh
make sim TEST_KERNEL=simple TAP=manual
```

Then in GDB enter

```text
zta signals pcore
zta signal cpu.pc
zta trigger rising pcore.busy
zta triggers
continue
```

Use the second terminal during the hold. When GDB reaches `vector_add_done`,
run `vector-add-check` manually. `zta trigger clear` removes pending conditions
at a normal GDB stop. `zta cycle N` resumes and requests a hold after N run
cycles measured from the first sample after the debug resume handshake.
A signal trigger can fire earlier. While held, use `cycle N` in Signal Tap.
It stops early on another trigger or a pending GDB stop. Release a pending
GDB stop to let the debugger report it. The simulator never sends a synthetic
GDB breakpoint or drains the pipeline on a Signal Tap hit.

## What a sample means

Sampling takes place with both clocks low after the AXI inputs settle and
before the next main edge commits a transfer. The cycle is relative to reset
release and aligns with the AXI CSV. `cpu.pc` is the decode PC. Pair it with
`cpu.valid`. Use `cpu.wb_pc` with `cpu.retire` for the writeback stage.
A pending AXI write can correspond to an earlier address transaction.
The simulator keeps the newest 16,384 samples while armed or stepping. A
new GDB run starts a fresh window so debugger-injected operations are excluded.

| Tap command | Physical values at the hold |
| --- | --- |
| `signal NAME [NAME ...]` | Current probe values |
| `history N [NAME ...]` | Up to N samples, including the current one |
| `registers` | RISC-V x0 through x31 |
| `memory ADDRESS [WORDS]` | 1 to 256 aligned 32-bit words from TCM, DDR backing store or SRAM at 0x40000000 |
| `pcore VM CORE ROW` | Physical row 0 through 255, eight 16-bit lanes |
| `xreg VM CORE ROW` | Physical row 0 through 127, eight 32-bit lanes |
| `imu VM CORE THREAD` | I0 through I3 and P0 through P3, raw 13-bit values |

These inspection paths do not inject instructions, flush caches or perform
MMIO. Dirty CPU cache data can differ from DDR backing memory. The physical
rows are independent of source-level type information. For the standard
16-thread layout, an XREGISTER row is `slot * 16 + thread`. Use the existing
symbolic `zta print` command at a regular GDB stop. All changes are confined
to the simulator and its local tools.
