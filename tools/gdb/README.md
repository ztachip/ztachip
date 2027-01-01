# ZTACHIP GDB console

## Step 5.3 integer and pointer inspection

Extract `ztachip-step53-imu.zip` at the repository root over the working Step 5.2 tree. The update contains ten replacement files. Keep your platform RAM and timing changes. Earlier sections below describe previous releases.

### Build and connect

1. Keep `LOG_ENABLED` true in `HW/src/config.vhd`. For the Verilog flow, run `bash tools/ghdl/convert.sh` from the repository root. Rebuild and program the FPGA.
2. Rebuild the host compiler, then the kernels. Keep your usual application flags and add `DEBUG=yes` to the last make command for an unoptimized build.

```sh
make -C SW/compiler clean all
make -C SW clean
make -C SW -j4 all
readelf -p .zta.iregs SW/build/ztachip.elf | grep llm_vision_encoder
```

3. Load the matching firmware and open the new ELF in a fresh GDB session. From `SW/build`, connect normally, then run the commands below. On a four-core build, expect `0x5a510430` just after reset. Bits 5 and 4 stay set while the sequence and state bits change. With the Step 5.2 FPGA, GDB refuses the new reads before sending a selector.

```gdb
source ../../tools/gdb/zta.py
x/wx 0x80001c10
zta break vlm.m:347
continue
zta log 30
zta vm 0
zta core 0
zta thread 0
zta symbols llm_vision_encoder
zta print llm_vision_encoder::idx
zta print llm_vision_encoder::idx2
zta print llm_vision_encoder::idx3
zta ireg 0 0 0
zta print llm_vision_encoder::_A[0] x32
zta log 30
```

Use the VM that ran the last projection tile. The compiled projection sequence in RTL simulation produced 128 in `idx`, `idx2` and `idx3`, matching I0, I1 and I2. I3 is outside this check. The trace should stay unchanged while stopped and idle.

### Check a pointer

In a fresh run that goes through box resize, set the following breakpoint before starting image processing. Pick the VM from a `resize.m:226` launch in the log. This example assumes VM0. Change the first argument of the raw commands as well if you select VM1.

```gdb
zta break resize.m:232
continue
zta log 30
zta vm 0
zta core 0
zta thread 0
zta symbols resize_box
zta print resize_box::scale
zta print resize_box::p_in
zta print resize_box::p_out
zta preg 0 0 0
zta print resize_box::outbuf[0] x16
zta thread 1
zta print resize_box::p_out
zta thread 0
```

`resize_box::init` sets `scale` to 8 and `p_out` to the address of `outbuf[tid]`. Check the base element of `outbuf` with `zta symbols resize_box`. In this build it is 520, so thread 0 should report `P1  0x1041   shared vector 65, element 520`. Thread 1 advances one vector to `0x1042`, element 528. Compare `zta pcore 0 0 shared 520 8 x16` with `zta print resize_box::outbuf[0] x16`. The input pointer depends on the filter table.

### Register commands

| Command | Result |
| --- | --- |
| `zta ireg VM CORE THREAD` | Read I0 through I3 as signed 13-bit integers |
| `zta preg VM CORE THREAD` | Read P0 through P3 in hexadecimal |
| `zta ireg 0 0 0 2 x13` | Read I2 as raw bits |
| `zta preg 0 0 0 1 u13` | Read P1 as an unsigned 13-bit value |
| `zta print CLASS::NAME` | Use the symbol's declared type, physical register and selected VM, core and thread |

- Raw commands accept a numeric thread 0–15 and an optional slot 0–3. With a slot, add `i13`, `u13` or `x13` to select the format. The aliases `i16`, `u16` and `x16` keep the same 13-bit interpretation. Raw reads use explicit coordinates. Symbolic reads check the kernel's thread count.
- Pointers use bit 12 to select shared storage. A clear bit selects private storage. Bits 11–0 give the index. GDB converts this to a PCORE element index using the declared width, one for `int16 *` and eight for `vint16 *` on this build. Printing the pointer leaves the pointed-to memory untouched. Use `zta pcore` to read the elements separately.
- The compiler can place an integer in a P slot. For example, `convolution1x1::out_scale` occupies P2 here. The new non-allocated ELF section `.zta.iregs` records the final slot, signedness or pointer type, thread count and element width for named class registers. Raw access works without this map. The FPGA receives no symbol data.
- Read while all CPU threads are halted and the accelerator is idle. The values reflect current physical storage and can be stale after another kernel reuses it. Automatic instruction operands and temporary locals have no persistent symbol. An arriving task takes priority and interrupts the read.

### Implementation and timing

The selector borrows an idle thread address and taps the registered integer RAM output before automatic argument substitution. Two local multiplexers feed the existing XREGISTER serial return path. A debugger read can wait for the registered stages. The compute pipeline gains no cycles. No new RAM or DSP is required.

Compared with Step 5.2, a four-core Yosys XC7 block-level synthesis estimated about 165 additional LUTs and 110 flip-flops. Child modules were treated as black boxes and shared buses simplified consistently for both builds. Check the thread and VM address registers, integer RAM output fanout and serializer in the actual Vivado post-route timing report.

## Step 5.2 XREGISTER inspection

Apply `ztachip-step52-xregister.zip` over the working Step 5.1 tree at the repository root. This update changes six RTL files and the GDB tools. Keep the Step 5.1 compiler, ELF, firmware and platform RAM implementations.

1. Keep `LOG_ENABLED` true in `HW/src/config.vhd`. For the Verilog flow run `bash tools/ghdl/convert.sh` from the repository root. Build and program the new FPGA bitstream.
2. Start a fresh GDB session with the matching Step 5.1 ELF and connect to the FPGA. From `SW/build`, use the commands below.
3. Check for bit 4 set at `0x80001c10`. A four-core build at reset reads `0x5a510410`. A later read may show different sequence and state bits. A Step 5 bitstream still supports the original commands. The Python extension checks the capability before sending any XREGISTER selector.

```gdb
source ../../tools/gdb/zta.py
x/wx 0x80001c10
zta break vlm.m:347
continue
zta status
zta log 30
zta vm 0
zta core 0
zta thread 0
zta symbols llm_vision_encoder
zta print llm_vision_encoder::_A
zta print llm_vision_encoder::_B
zta print llm_vision_encoder::_C
zta print llm_vision_encoder::_A[0] x32
zta print llm_vision_encoder::w[0][0] x16
zta print llm_vision_encoder::w[3][0] x16
zta print ws->o[0][0] x32
zta log 30
```

At this breakpoint select the VM from the last projection launch. With the same input and tile as the earlier VM0 capture, the first lane of A was `0x040f2f1a` (68103962). The stronger check works on any tile. Compare A with the high 16 bits from `w[3]` and the low 16 bits from `w[0]`. Use the following pairs for every lane.

| Symbol | Vector slot | High half | Low half |
| --- | --- | --- | --- |
| `_A` | 0 | `w[3]` | `w[0]` |
| `_B` | 1 | `w[4]` | `w[1]` |
| `_C` | 2 | `w[5]` | `w[2]` |

For VM0, core 0 and thread 0, compare lane zero of A to the first SRAM word if this tile is still resident. Use `zta print projection_ws@0->o[0][0] x32` if GDB cannot recover `ws`. The trace should remain unchanged while the hardware stays idle.

### Command behavior

- `zta print CLASS::NAME` reads the selected VM, core and thread. The default type for accumulators is `i32`. Use `x32` or `u32` for hexadecimal or unsigned output. For a vector array, `zta print linear_q8::acc[1][3]` selects vector 1, lane 3. Each output row starts with the physical vector slot and the first lane shown.
- `zta xreg 0 0 0 0 x32` reads slot 0 directly. The arguments are VM, core, thread, vector slot and optional format. Normal threads 0–15 have eight slots. For compact mode use `T/8` with threads 0–7 and up to 16 physical slots. Use the layout matching the kernel. Raw access can expose unallocated or stale data.
- An XREGISTER read reports the current contents of that physical slot. Registers are reused across kernels. A full vector uses eight sequential transactions while the target is halted and the engines are idle. Use a single debugger. Only the read selector is written. An arriving task interrupts a scan and GDB rejects the result.

### Hardware and timing

The idle decoder drives the existing registered accumulator address. A valid instruction always gets priority. Each PCORE taps the registered RAM output and selects one bit through four registered 4-to-1 stages. The return path carries one bit per core. The top level assembles the 32-bit lane, least significant bit first. There is no extra accumulator RAM or DSP and no additional clock stage in the compute pipeline.

A four-core, block-level Yosys XC7 comparison estimated about 430 additional LUTs and 475 flip-flops. This is a synthesis estimate with child modules treated as black boxes and shared buses simplified. Use Vivado post-route reports for actual resource counts and timing at the configured clock. Check the decoder result address, the registered accumulator output fanout and the debug selector registers.

The next section describes the prerequisite Step 5.1 software. Skip its rebuild if symbolic access is already working.

## Step 5.1 symbolic inspection

Extract `ztachip-step51-symbols.zip` at the repository root over the working Step 5 installation. Keep the Step 5 bitstream. The Python script can inspect SRAM structures with the existing ELF if it contains the corresponding DWARF information. For PCORE names, rebuild the host compiler and software from the repository root.

```sh
make -C SW/compiler clean all
make -C SW clean
make -C SW -j4 all
readelf -p .zta.symbols SW/build/ztachip.elf | grep llm_vision_encoder
```

Keep your usual application and build flags. For an unoptimized build add `DEBUG=yes` to the last make command. Load the matching firmware and ELF. In a fresh GDB session from `SW/build`, connect as usual, then run these commands.

```gdb
source ../../tools/gdb/zta.py
zta break vlm.m:347
continue
zta where
zta fields ws
zta print ws->o[0][0] x16
zta print ws->o[0][0] i32
zta print ws->y[0][0]
zta print ws->scale[0]
zta print ws->y2[0][0]
zta symbols llm_vision_encoder
zta vm 0
zta core 0
zta thread 0
zta print llm_vision_encoder::w[0] x16
zta print llm_vision_encoder::w[3] x16
zta print llm_vision_encoder::x[0] x16
```

### SRAM structure pointers

`zta fields ws` shows the top-level fields, types and byte offsets from the start of SRAM. GDB reads the pointer value in the selected CPU frame. It uses DWARF for field positions, padding, element sizes and array bounds. A zero pointer is a valid ZTACHIP scratch offset. Both offsets and addresses in the 0x40000000–0x40007fff window work. Only use these commands with a known scratch pointer after it has been initialized.

- `zta print ws->scale` reads all 48 floats. `zta print ws->y2[3]` reads one row. Use `.` for an embedded structure and numeric indices for array members.
- `ws->o[0][0]` contains two unsigned 16-bit halves. The optional `i32` format interprets those same four bytes as one signed value. A format override must preserve the selected byte span and satisfy alignment.
- If the pointer is unavailable, supply its known type and base explicitly. For this projection kernel, use `zta fields projection_ws@0` and `zta print projection_ws@0->y2[0][0]`. Other kernels may select different bases. GDB never guesses a missing pointer value.
- These commands require numeric fields or arrays for printing. They exclude bit fields, following pointer members, arbitrary expressions and function calls. Scratch and PCORE reads show current storage at idle. Later kernels may have reused it.

### PCORE class variables

The compiler writes the allocated 16-bit element index, class name, storage kind, thread layout, vector width and array dimensions to the non-allocated `.zta.symbols` section in the ELF. The FPGA receives no symbol data. Use `zta symbols` to list entries or `zta symbols TEXT` to filter by substring. When a name occurs in several modules, include the module as in `zta print vlm.m!llm_vision_encoder::w[0]`.

- `zta vm`, `zta core` and `zta thread` show the current selection. Give a number to change it in GDB. All default to zero. Shared reads ignore the thread. PCORE reads validate the core against the hardware and use the compiler's 16-thread or 8-thread layout for private data.
- `zta print llm_vision_encoder::w` shows six vectors. `w[3]` starts at private element 24. `w[3][0]` selects lane zero. The default is signed 16-bit. Formats match `zta pcore`.
- In this build, shared `x[0]` starts at element 8. Compare it with `zta pcore 0 0 shared 8 8 x16`. For `x[10]`, the first element is 88.
- A single print shows up to 256 elements. Narrow larger arrays with indices. The existing raw commands and idle checks still apply. XREGISTER reads require the Step 5.2 bitstream. Step 5.3 adds integer and pointer registers. Temporary locals remain outside this interface.

## Step 5 hardware prerequisites

The following notes describe the hardware installed in Step 5. Skip this section if raw inspection already works.

| Feature | What to install |
| --- | --- |
| `zta sram` | Reload the Python script. Works on the existing snapshot FPGA. |
| `zta pcore` | Reload the script and program the FPGA with the two updated RTL files. |
| Recording at power-up | The updated DP fetch logic uses a zero-initialized pause bit for boards with no reset pulse. Verify with `zta status` after programming. |

From `SW/build` or `SW/src`, use the following commands. From the repository root, use `source tools/gdb/zta.py`.

```gdb
source ../../tools/gdb/zta.py
zta status
```

Look for `snapshot reads`. If recording is stopped, run `zta log on` before the workload. Inspection can also read memory while logging is paused.

For the next FPGA build, keep `LOG_ENABLED` true in `HW/src/config.vhd`. For the Verilog flow run `bash tools/ghdl/convert.sh` from the repository root before building the bitstream. Keep the existing Xilinx RAM implementations. Step 5.1 changes only the host tools and generated debug metadata.

## Inspect the projection kernel

Halt at the last barrier of `kernel_llm_projection_exe`. If already stopped there, start with `zta where`.

```gdb
zta break vlm.m:347
continue
zta where
zta status
zta sram 0 8 i32
zta sram 0x1800 8 fp32
zta sram 0x3000 8 fp32
zta sram 0x48c0 8 fp32
```

These offsets follow the current `projection_ws` declaration with PBATCH 32 and OBATCH 48. They show the most recent tile that occupied scratch. Each element in this table occupies four bytes.

| Byte offset | Field | Meaning |
| --- | --- | --- |
| `0x0000` | `ws->o` | INT32 dot products assembled from low and high halves |
| `0x1800` | `ws->y` | FP32 position terms including bias |
| `0x3000` | `ws->y2` | FP32 results written by the FPU at `vlm.m:338` |
| `0x48c0` | `ws->scale` | FP32 weight scales following the dummy row |

For the first element, check that `y2` is approximately `o * scale + y`. Scratch storage can be overwritten by a later kernel. A CPU breakpoint stops the RISC-V before the barrier macro executes. Already queued work can still finish. These commands wait for idle hardware and read its current contents. The trace has no historical memory images.

After the Step 5 FPGA build, check VM0, core 0, thread 0 against scratch at the same breakpoint. Use the VM from `zta log` if it differs.

```gdb
zta pcore 0 0 0 0 8 x16
zta pcore 0 0 0 24 8 x16
zta sram 0 1 x32
zta status
```

In this kernel, `llm_vision_encoder::done` stores the low half of accumulator A in `w[0]` and its high half in `w[3]`. Each vector has eight 16-bit lanes. For lane zero, concatenate the first value at index 24 above the first value at index 0. This should match the first SRAM word after the transfers at `vlm.m:313` and `vlm.m:321`. For example, a high half of `0x1234` and a low half of `0xabcd` give `0x1234abcd`. The remaining lanes follow the kernel's scatter order.

## Command reference

```gdb
zta sram BYTE_OFFSET [COUNT [TYPE]]
zta pcore VM CORE THREAD [INDEX [COUNT [TYPE]]]
```

- Arguments are nonnegative decimal or `0x` hexadecimal numbers. Counts are elements, default 8, maximum 256. Reads outside the selected region are rejected.
- `zta sram` accepts a byte offset or a physical address from `0x40000000` to `0x40007fff`. Use natural alignment. Types are `x32` (default), `x16`, `x8`, `i8`, `u8`, `i16`, `u16`, `i32`, `u32`, `fp16`, `bf16` and `fp32`. The left column shows physical byte addresses. GDB reads aligned 32-bit words through the RISC-V SRAM window. The supplied Xilinx JTAG RISC-V debug path bypasses the CPU data cache on reads.
- `zta pcore` uses a zero-based VM (0 or 1) and core (0 through 3 on the four-core build). INDEX is a **16-bit element index** starting at zero. Types are `i16` (default), `u16`, `x16`, `bf16` and `fp16`. The command displays register-file data accessible through the DP read port. Accumulators, address registers and internal pipeline state are outside this view.
- Use a thread number 0–15 for a 16-thread kernel (indices 0–127), `T/8` for the compact layout (threads 0–7, indices 0–255), or `shared` for shared registers (indices 0–2047). For example, `zta pcore 0 2 7/8 248 8 x16` and `zta pcore 1 0 shared 0 8 i16`. Select the layout used by the kernel. These views can alias the same storage. Values outside the kernel's allocations can be stale.
- Both commands require all CPU threads halted, an empty DP queue and quiet engines. They do not change the current VM, consume trace records, run a transfer, or write application memory. If the accelerator stays busy the command reports an error. Use one debugger at a time.
- An older snapshot build returns a FIFO count at the capability address. GDB then declines a PCORE request before writing any selector. SRAM access remains available.

## PCORE hardware notes

The debugger registers a selector, waits for the idle port check, issues one INT16 vector read and captures its eight lanes before selecting host words. The read response is kept out of the normal DP return path. GDB checks a toggling sequence bit and a timeout. Normal execution has no new clock stages. The extra address/control selection and fanout can still affect timing.

| Address | Function |
| --- | --- |
| `0x80001c10` read | Signature 0x5A51 in bits 31–16, core count in 15–8, integer and pointer capability in bit 5, XREGISTER capability in bit 4, sequence in bit 3, state in bits 2–0 (0 reset, 1 pending, 2 ready, 3 rejected, 4 timeout) |
| `0x80001c10` write | Debug read selector only. Key 0x5A in 31–24, sequence 23, compact 22, VM 21, serial read 20, shared 19, integer bank mode 18, core 16–12. Private address uses thread 11–8 and index 7–0. Shared uses index 10–0. Private and shared indices are aligned to eight elements. XREGISTER sets bit 20 and clears bit 18. Bits 9–3 hold the row (slot times thread count plus thread ID), bits 2–0 the lane. Integer and pointer reads set bits 20 and 18. Bits 9–7 select I0–I3 (0–3) or P0–P3 (4–7) and bits 6–3 select the thread. Unused bits are zero. |
| `0x80001c20` through `0x80001c2c` | Four little-endian 32-bit words for the last completed vector, lowest lanes first |
| `0x80001c30` | Completed 32-bit XREGISTER lane or zero-extended 13-bit integer or pointer register. Read after checking the sequence and ready state. |

To omit only the PCORE inspection circuit, set `inspect_enabled_c` to `false` in `HW/src/top/ztachip.vhd` before synthesis. SRAM and the Step 3 profiler still work with tracing enabled. Check setup and hold slack after routing on the actual target.

## Verification

From the repository root, run `sh tools/gdb/tests/inspect.sh` for the four-core GHDL test. It exercises AXI-Lite, both SRAM banks, two VMs, nonzero cores and threads, compact and shared addresses, all eight lanes, rejection of an invalid core, unchanged history and a normal transfer after readback. It also loads a small PCORE program, interrupts a scan with a task, checks signed products, checks all eight integer and pointer registers, then resumes execution and checks the updated registers and exported accumulator halves. Run `/opt/ztachip/current/riscv/bin/riscv32-unknown-elf-gdb -nx -batch -x tools/gdb/test_zta.py` for offline command and error-path tests.

## Profile a breakpoint

For a projection kernel with the barrier at `vlm.m:347`, try the following. If already stopped at that barrier, skip the breakpoint and continue commands.

```gdb
zta break vlm.m:347
continue
zta where
zta profile all 30
zta log 30
```

| Command | Result |
| --- | --- |
| `zta profile [N]` | Busy cycles and % busy for all engines. Memory reads and writes also show % active and % bandwidth. |
| `zta profile source [N]` | Count, minimum, maximum, mean and total cycles by source for complete PCORE and FPU intervals. Lists ambiguous and partial intervals separately and counts transfer issues. |
| `zta profile overlap [N]` | Time when pairs of engines or both VMs are active together, plus time when all monitored units are idle. |
| `zta profile stalls [N]` | Compute idle intervals and the number of cycles other units were active within each gap. |
| `zta profile pending [N] [--json]` | Measure issue to first accepted DP write. Show a table by source and HART or emit a JSON object with individual transfers. |
| `zta profile all [N]` | All five reports from a single full capture. |

Omit `N` to inspect all retained records. An explicit count selects the newest 1–127 hardware records, including any untimed PRINT records. Each invocation takes a fresh snapshot. A wrapped ring contains only recent history. Work can keep draining after the CPU stops, so use `all` to compare reports from exactly the same window.

### Find transfers that wait for data

Stop the CPU at a breakpoint. Check `zta status` for `DP first writes       available`. These commands work on full and compact snapshots.

```gdb
zta profile pending
zta profile pending 30
zta profile pending --json
zta profile pending 30 --json
```

The first command ranks source lines by total measured pending cycles. Each row groups one LOG ID, issuing HART and transfer direction. `Known` counts matched issues. `Miss` counts issues without a first write in the selected records. Min, average, max and total use only matched issues. A measured zero is valid. A dash means no measurements.

The interval starts at DP issue and ends at the first write accepted by the DP destination. It includes startup and queueing. Several transfers can wait concurrently, so their sum may exceed elapsed time. Use the ranking to choose a line to investigate. It cannot establish the cause of a stall or the time saved by eliminating a wait.

For an agent, capture the command output directly in GDB. This example reads a single snapshot, checks for an error and selects the longest known wait.

```gdb
python
import json
report = json.loads(gdb.execute("zta profile pending --json", to_string=True))
if "error" in report:
    raise gdb.GdbError(report["error"])
known = [t for t in report["transfers"] if t["pending_cycles"] is not None]
print(max(known, key=lambda t: t["pending_cycles"], default=None))
end
```

The command emits one JSON object with schema `zta.pending.v1`. A target or snapshot failure returns `schema` and `error`. A successful snapshot contains the following fields.

| Field | Meaning |
| --- | --- |
| `window` | Selected and available record counts, timed records, elapsed cycles, clock frequency in Hz and its source, timer width, and wrapped, compact and recording flags. Cycle zero is the first timed record in this selection. |
| `first_writes`, `read_lead_cycles` | Whether the bitstream captures first writes, and the nominal pipeline lead used to estimate first reads. |
| `summary`, `groups` | Overall and per-group counts (`count`, `measured`, `missing`) and `min_cycles`, `avg_cycles`, `max_cycles`, `total_cycles`. All four statistics are `null` for a group with no measurements. |
| `transfers` | One entry per retained issue, oldest first. Each includes `source`, `log_id`, `hart`, `src`, `dst`, bus and data widths in bits, `issue_cycle`, `first_write_cycle`, `pending_cycles`, `estimated_first_read_cycle` and `estimated_read_pending_cycles`. |
| `warnings` | Snapshot conditions such as a wrapped ring, compact capture, absent source map or missing marker support. |

For example, a transfer at `vector_add.m:24` issued at 1420 and reached its first DP write at 1468. Its measured pending time was 48 clocks. The estimated first read was 1464, giving 44 clocks of estimated read wait. GDB subtracts four clocks from the first write and clamps the read estimate to the issue. A contradictory idle edge suppresses that estimate. Only the measured 48 clocks enter the totals.

If the ring has overwritten an issue, that issue cannot appear in the report. If an issue survives but its marker is missing, its timing fields are `null`. An old bitstream with only busy edges or completion markers reports unknown pending times. The decoder never infers first data from a busy edge. ZTA Activity uses this same GDB decoder.

### Reading the numbers

- Time runs from the first timed record to the last. A busy bit contributes cycles up to the next timed record. Utilization needs at least two distinct timestamps. It never extends the last state to the time you type the command.
- A 17-bit timer can measure across a rollover if consecutive timed records are less than 131072 cycles apart. Longer gaps, including a debugger pause, can make the window appear too short. The microsecond estimate uses `main_clock_c` in `HW/src/config.vhd` or the mirrored `MAIN_CLOCK_HZ` in `SW/base/config.h`. Keep the C value a decimal literal when using a VHDL expression. If neither is readable, GDB labels its legacy 125 MHz estimate as assumed. The FPGA supplies cycles only.
- Engine utilization combines the VMs, counting a cycle once per engine. Overlap percentages use the full window as denominator. DDR covers either direction. VM activity includes PCORE, FPU and local memory activity for that VM. Shared DDR has no VM assignment.
- **% active** is the transfer’s active cycles divided by the capture length, expressed as a percentage. The Activity panel calls this **Time**. Both **% active** and **% bandwidth** exclude pending time. The raw **% busy** column includes it.
- **% bandwidth** accounts for the transfer width. For each transfer endpoint, multiply active clocks by its bus width divided by the internal DP bus width, capped at one. Sum the results, divide by the full capture length and multiply by 100. For example, 20 pending clocks followed by 60 active clocks at 64 bits on a 128-bit bus over a 100-clock window give **80% busy**, **60% active** and **30% bandwidth**. The debugger reads `INTERNAL_BUS_LOG2_WIDTH` from `HW/src/config.vhd` and assumes 128 bits if unavailable.
- Each port direction counts once across HARTs. Active time starts at the first accepted write or the estimated first read and ends at the next data handoff, the relevant idle boundary or the trace edge. A waiting HART does not cancel the other HART’s active time. Stalls after first data can still count. Use AXI beat counters to measure throughput.
- A range bounds intervals with missing timing or width information from zero to full rate. A dash means usage is unavailable or the engine is compute-only. Older bitstreams without first-write markers still report raw busy time. Run `zta profile pending` to see individual waits.
- Source totals sum individual VM intervals and may exceed elapsed time. A prior retained timed record can resolve a start at cycle zero. A clipped interval, missing ID, tag change or second PCORE launch during an active interval prevents individual timing. The profiler counts transfer issues. Use `zta log` for individual write starts, or paired read and write ends on older completion-marker targets. Missing ELF mappings appear as numeric tags.
- Idle gaps are observations. Concurrent activity can suggest where to investigate, but the trace cannot establish why a unit waited. A gap marked `window edge` may extend outside the capture.

In the 30-record projection example, the window spans 9028 cycles. The PCORE runs for 2456 cycles, including a partial interval and a shared interval. The one fully attributable run at `vlm.m:305` takes 787 cycles. The PCORE stays busy from 1772 to 2655 across launches at `vlm.m:305` and `vlm.m:308`. Those 883 cycles appear once in PCORE utilization and are excluded from both source totals.

## Initial installation for boards without snapshot support

Skip this section when `zta status` already reports `snapshot reads`. Step 3 requires the earlier continuous log and 7+9 ID support. The profiler refuses to consume a legacy FIFO. For an initial build, install the snapshot RTL and compiler updates first.

1. Rebuild and program the FPGA with `LOG_ENABLED` set to TRUE in `HW/src/config.vhd`. For the Verilog flow, run `bash tools/ghdl/convert.sh` before building the bitstream.
2. Rebuild the host compiler and cleanly rebuild the firmware. The LOG_ID layout changed, so regenerate **every** kernel. From the repository root, with the project's toolchain configured, run the following commands. Skip the filesystem generation command if the assets are already generated.

```sh
make -C SW/compiler clean all
(cd SW/fs && mkdir -p gen && python3 bin2c.py)
make -C SW clean
make -C SW DEBUG=yes all
riscv32-unknown-elf-gdb SW/build/ztachip.elf
```

3. Use `make debug TARGET=fpga` with your build options to [start OpenOCD and load the new firmware](../toolchain/README.md). Use the **same ELF** for GDB. A different build can map the same ID to a different instruction. Reset the hardware when switching builds, or clear old history once before executing the new program.
4. In a fresh Python 3 enabled GDB session, load the updated script. If GDB starts in `SW/src`, use `source ../../tools/gdb/zta.py`. For MicroPython, use the matching `firmware.elf`. Keep the generated `.m.c` files and the original `.m` files. For a relocated tree, use `set substitute-path OLD NEW`.

## Inspect a transfer

With the target halted before `ztaInitPcore`, run the following from a GDB session started at the repository root.

```gdb
source tools/gdb/zta.py
zta status
zta log on
zta break main.m:73
continue
zta where
zta status
zta log 20
zta log 20
```

The breakpoint is at the barrier following the program transfer. Look for a transfer tagged `main.m:72`. In the current debug build, the barrier maps to `main.m.c:78`. The RISC-V CPU can stop while earlier work is still executing. New activity may appear on the next read.

| Command | Result |
| --- | --- |
| `zta break FILE.m:LINE` | Find the generated macro and set a RISC-V breakpoint. A continuation line resolves to its instruction's first line. |
| `zta where` | Show the current function, original statement and generated location when inside a macro. |
| `zta status` | Show DP FIFO free slots, pending indications, record count, recording state and overwrite warning. Look for `snapshot reads` on the new bitstream. |
| `zta log` | Inspect all retained records, up to 127. |
| `zta log N` | Inspect the newest N records, with N from 1 to 127. Several display rows can come from one record. |
| `zta log off` / `zta log on` | Optionally pause or resume recording. Both preserve history. |
| `zta log clear` | Explicitly discard history and reset the overwrite warning. The recording state stays unchanged. |

The debugger waits briefly for queued work to settle, polling the activity hint for up to about 50 ms plus transport latency. It then takes one consistent snapshot, even if the engine is stuck. This captures the state at inspection time. It does not freeze the accelerator at the breakpoint. Once full, the next record replaces the oldest and sets the overwrite warning until reset or explicit clear. DP FIFO empty and nonempty transitions no longer take trace space. FIFO flow control is unchanged.

The normal read commands send no DP instructions and consume no records on the new FPGA. Optional GDB controls use a dedicated register. Firmware LOG_ON and LOG_OFF still work. `ztaLogPrint` and `ztaLogFlush` advance a separate firmware cursor. Use only one debugger snapshot reader at a time. On the previous Step 2 bitstream, GDB reports legacy reads, `zta log` still requires stopped capture and consumes the FIFO, and `zta log N` is unavailable.

## Read the source column

This excerpt comes from the RTL testbench replayed through RISC-V GDB. The testbench drives engine activity at chosen times.

```text
   Cycle  VM  Event                                     Source
       2   0  Transfer  DDR V4 X2 -> SRAM V4 X2         vlm.m:760
      59   0  PCORE started                             vlm.m:765
      80   1  FPU started                               vlm.m:137
      84   0  PCORE ended                               vlm.m:765
      84   1  FPU ended                                 vlm.m:137
```

Search `vlm.m.c` for `// vlm.m:760` or use `zta break vlm.m:760`. For optimized builds, a single macro can span multiple ranges or be optimized away. The script checks the actual generated line and reports ambiguous or missing locations. Use a clean `DEBUG=yes` build for source stepping.

### Reading transfer timing

Run `zta status` and look for `DP first writes       available`. Regenerate Verilator or synthesize and program the FPGA to enable the new LOG. Existing application ELFs and LOG_IDs still work.

In a vector-add run, `vector_add.m:24` issued at clock 1420 and showed `[first DP write 1468, pending 48 cycles]`. The wait includes startup and earlier queued transactions. The DP accepted the first write after 48 clocks (0.384 µs at 125 MHz). A DDR write may remain buffered downstream. Use the Verilator AXI trace for external bus activity.

The LOG watches the cumulative destination count that was already outstanding at dispatch. It records the first increment from that position. PCORE and scratch each have one counter per HART. Both HARTs use the same ordered DDR write counter. Only the newest waiting dispatch per counter is tracked. Superseded starts, missing markers and events cut off by a wrap or a logging interruption remain unknown. A marker can share a timed record or take one additional record in the 127-entry ring.

The decoder also recognizes older bitstreams with end markers or busy events alone. Individual transfer durations require paired end markers. Engine statistics continue to use the sampled busy bits.

- VM is the hardware context, V the vector width and X the precision multiplier. Shared bus activity can cover several transfers, so bus edges have no individual source label.
- Repeated PCORE launches on a busy VM get separate rows. A final `PCORE idle` applies to the whole busy interval when the launch history is incomplete or overlapping. FPU labels identify the command launching the sequence.
- Time starts at the first displayed timed sample. A 17-bit timestamp wraps every 131072 clocks. Gaps of a full wrap or more, including time spent stopped in GDB, cannot be recovered. The decoder uses the preceding retained timed sample when available to interpret the start of a short view.
- PRINT has priority over a simultaneous transfer and carries a format address and argument in place of time. A coincident PCORE launch is carried into the next timed sample.

## LOG_ID allocation

`LOG_ID = (module << 9) | command`. Bits 15–9 select the kernel module and bits 8–0 identify the issued command in that module. Both fields are one-based. Zero is reserved in each field. The largest valid ID is 65535.

| Field | Valid values | Build check |
| --- | --- | --- |
| Module | 1–127 | Make rejects the 128th kernel or a duplicate path. The compiler also validates explicit `--trace-module=N` arguments. |
| Command | 1–511 | The compiler stops at command 512 and prints the source file, line and module. Split transfers count each issued command. |

`SW/makefile.kernels` uses the order of `KERNEL_SRCS`. The current third tagged command in module 1, `main.m:72`, has ID **515** (previously 1027). The compiler writes the same ID into `ZTA_TRACE_RUN` and the non-allocated `.zta.trace` ELF map. GDB reads that map on the host. Unmapped nonzero IDs appear numerically. A standalone compiler invocation without a module ID emits untagged commands. Regenerate all kernels after changing the module list.

The existing DP_RUN write carries all 16 bits using byte address bits 22–14 and 8–2. The logical 7+9 split does not change this wiring. A custom interconnect must forward these bits across the 8 MiB window at 0x80000000. Keep MMIO uncached.

## Hardware interface

A 512 × 144-bit dual-port RAM stores four pages of 128 entries. The newest 127 records occupy at most two pages. A snapshot pins its page numbers and write offset. The writer can finish the unused part of its current page, then reuse unpinned pages indefinitely. The old design used 128 × 144 bits of logical storage. Check actual BRAM usage and timing after FPGA implementation.

| Byte address | Operation |
| --- | --- |
| `0x80001c04` | Read live status. High half 0x5A33, bit 14 first writes, 13 compact capture, 12 and 11 legacy monitor fault and completion support, 10 activity hint, 9 implemented, 8 recording, 7 overwritten, 6–0 count. |
| `0x80001c08` | Read the same status and capture a new snapshot atomically. |
| `0x80001c0c` | Write 0x5A330001 to clear, 0x5A330002 to resume or 0x5A330003 to pause. 0x5A330004 selects compact benchmark capture and 0x5A330005 restores full capture. Reset defaults to full capture. |
| `0x80000400 + 4 * age` | For ages 1–127, read a snapshot word and latch its auxiliary words. Age 1 is newest. Invalid ages return zero. With status bit 14 set, timed word bits 21–25 mark first writes to PCORE 0/1, scratch 0/1 and DDR respectively. GDB subtracts four clocks of observer latency. Older status bit 11 selects the previous completion format. Bits 30 and 31 mark VM0 and VM1 PCORE launches. |
| `0x80000610` | Snapshot timestamp in bits 31–15, transfer history discontinuity in bit 14 and activity in bits 13–0, or the raw PRINT argument. |
| `0x80000614` | Transfer ID in the low half. |
| `0x80000618` / `0x8000061c` | PCORE and FPU IDs respectively. VM0 low, VM1 high. |
| `0x80000400` | Advance the firmware cursor. Its separate auxiliary words are at 0x80000600 through 0x8000060c. |

To omit source tagging, set `LOG_ENABLED` to 0 in `SW/base/config.h` and cleanly rebuild firmware. For a build without trace RAM, also set `LOG_ENABLED` to FALSE in `HW/src/config.vhd` and rebuild the FPGA. Source breakpoints remain available.

## Offline checks

The first GDB test command works without hardware or an ELF and replays reconstructed projection and resize timelines. Run the full set from the repository root after building the compiler and debug ELF. The GHDL bench uses the AXI-Lite bridge, DP fetch, FIFO, transfer generator and simulation RAM. It checks reset capture, bypass, repeated launches, PRINT, FIFO alarm removal, concurrent writes through several wraps, repeated snapshot reads, the firmware cursor and explicit clear.

```sh
python3 tools/gdb/tests/check_log_ids.py
sh tools/gdb/tests/run.sh
/opt/ztachip/current/riscv/bin/riscv32-unknown-elf-gdb -nx -batch -x tools/gdb/test_zta.py
/opt/ztachip/current/riscv/bin/riscv32-unknown-elf-gdb -nx -batch SW/build/ztachip.elf -x tools/gdb/test_zta.py
```
