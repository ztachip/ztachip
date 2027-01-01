JOBS ?= 4
VERILATOR ?= verilator
include ../toolchain.mk
GDB ?= $(SIM_GDB)
CROSS ?= $(CROSS_BIN)
DDR ?= --profile gen1
HW := ../../HW
CPU := $(HW)/riscv/xilinx_jtag/riscv.v
GHDL := ../ghdl
CONVERT := build/ghdl
RTL := $(shell find $(HW)/src -name '*.vhd')
SV := build/tap_top.sv platform.sv build/soc_sim.v build/riscv_sim.v \
      $(HW)/platform/Xilinx/SHIFT.v $(HW)/platform/Xilinx/SYNC_LATCH.v
SIM := build/zta-sim
# Match the VexRiscv timescale where supported. Verilator 4.028 lacks
# this option and the test harness drives both clocks explicitly.
TIMESCALE = $(shell $(VERILATOR) --timescale 1ns/1ps --version >/dev/null 2>&1 && echo --timescale 1ns/1ps)
VFLAGS = --cc --top-module sim_top --Mdir build $(TIMESCALE) --output-split 20000 --output-split-cfuncs 10000 \
          -Wno-fatal -Wno-UNOPTFLAT -Wno-UNSIGNED -Wno-WIDTH -CFLAGS "-std=c++17"

.PHONY: all smoke-elf test test-gdb test-hal clean
all: $(SIM)

build:
	mkdir -p build

# Use the original RTL and GHDL in place. Only the converter's working
# directory is private. VirtualBox shared folders need no symlink support.
$(CONVERT)/soc.v: $(GHDL)/convert.sh $(RTL) Makefile | build
	mkdir -p $(CONVERT)
	sed -e 's/\r$$//' -e '/^ZTACHIP_RTL=/d' -e '/^GHDL=/d' $< > $(CONVERT)/convert.sh
	ZTACHIP_RTL="$(abspath $(HW)/src)" GHDL="$(abspath $(GHDL)/ghdl/bin/ghdl)" \
	    bash $(CONVERT)/convert.sh

build/soc_sim.v: $(CONVERT)/soc.v soc_port.py | build
	python3 soc_port.py $< $@

build/riscv_sim.v: $(CPU) debug_port.py | build
	python3 debug_port.py $< $@

build/tap_top.sv: sim_top.sv tap_signals.py tap.probes build/soc_sim.v
	python3 tap_signals.py --generate

.PHONY: list-signals tap test-tap
list-signals:
	@python3 tap_signals.py "$(FILTER)"

tap:
	@python3 tap.py

test-tap:
	+python3 test_tap.py

build/Vsim_top.mk: $(SV) Makefile fpu_check.svh
	$(VERILATOR) $(VFLAGS) $(SV) --exe $(abspath sim.cpp) -o zta-sim

# Export the elaborated hardware clock for the C++ UART and DDR models.
# Keep this work library separate from the parallel RTL conversion.
build/rtl_clock.hpp: $(HW)/src/config.vhd sim_clock.vhd | build
	mkdir -p build/clock
	$(GHDL)/ghdl/bin/ghdl -a --std=08 --workdir=build/clock $^
	$(GHDL)/ghdl/bin/ghdl -r --std=08 --workdir=build/clock sim_clock > $@.tmp
	mv $@.tmp $@

$(SIM): build/Vsim_top.mk sim.cpp debug.hpp gdb.hpp ddr.hpp devices.hpp tap.hpp tap_server.hpp \
        build/rtl_clock.hpp ../../SW/base/config.h
	$(MAKE) -C build -f Vsim_top.mk -j$(JOBS) VM_PARALLEL_BUILDS=1 OPT_FAST=-O1

smoke-elf: build/smoke.elf
build/smoke.elf: smoke.S | build
	$(CROSS)gcc -g -march=rv32im -mabi=ilp32 -nostdlib \
	   -Wl,--section-start=.reset=0,-Ttext=0x4000 -o $@ $<

build/test-ddr: test_ddr.cpp ddr.hpp build/rtl_clock.hpp | build
	$(CXX) -std=c++17 -O2 -Wall -Wextra $< -o $@

test: $(SIM) build/test-ddr
	build/test-ddr
	$(SIM)
	$(SIM) --profile gen1
	$(SIM) --ddr-mt 1600 --ddr-width 64

test-gdb: $(SIM) build/smoke.elf
	python3 run_gdb.py smoke --gdb "$(GDB)"

# Build a small program without the vision assets or FPGA drivers.
.PHONY: test-devices
test-devices: $(SIM)
	$(MAKE) -C ../../SW HAL=verilator DEBUG=no OBJDIR="$(abspath build/devices)" \
	    MAIN=hal/tests/devices.c PROBE_SRCS="base/newlib.c base/ztalib.c base/crt.S base/task.S" \
	    "$(abspath build/devices/test.elf)"
	python3 test_devices.py $(DDR)

test-hal: $(SIM)
	$(MAKE) -C ../../SW HAL=verilator DEBUG=yes OBJDIR="$(abspath build/hal)" \
	    MAIN=hal/tests/smoke.c PROBE_SRCS="base/newlib.c base/ztalib.c base/crt.S base/task.S" \
	    "$(abspath build/hal/hal.elf)"
	python3 run_gdb.py hal --gdb "$(GDB)" --elf build/hal/hal.elf $(DDR)

clean:
	rm -rf build

# Use the same selection, runner and compiler for the board and simulator.
ZTA_SW := $(abspath ../../SW)
include $(ZTA_SW)/tests/modules.mk
.PHONY: sim verify list-kernels firmware run-kernel
list-kernels:
	@printf '%s\n' $(TEST_CHOICES)

STANDALONE_TARGET ?= verilator
ifneq ($(filter sim verify run-kernel firmware,$(MAKECMDGOALS)),)
ifneq ($(filter fpga verilator,$(STANDALONE_TARGET)),$(STANDALONE_TARGET))
$(error Choose fpga or verilator for a standalone kernel)
endif
ifneq ($(words $(STANDALONE_TARGET)),1)
$(error Choose one standalone target)
endif
ifneq ($(filter sim verify run-kernel,$(MAKECMDGOALS)),)
ifneq ($(STANDALONE_TARGET),verilator)
$(error sim, verify and run-kernel are Verilator launchers)
endif
endif
ifneq ($(strip $(ELF)),)
$(error Use TEST_KERNEL=<name> for a standalone kernel)
endif
ifeq ($(strip $(TEST_KERNEL)),)
$(error Set TEST_KERNEL to one of $(TEST_CHOICES))
endif

include ../compiler.mk
override OUT := build/$(if $(filter fpga,$(STANDALONE_TARGET)),fpga/,)$(TEST_KERNEL)
TEST_OBJ := $(abspath $(OUT)/firmware)
TEST_ELF := $(TEST_OBJ)/$(TEST_KERNEL).elf
firmware: $(COMPILER)
	$(MAKE) -C "$(ZTA_SW)" -j$(JOBS) TEST_KERNEL=$(TEST_KERNEL) HAL=$(STANDALONE_TARGET) \
	    DEBUG=no OBJDIR="$(TEST_OBJ)" KERNEL_COMPILER="$(COMPILER)" "$(TEST_ELF)"

run-kernel: $(SIM) firmware
	python3 devices.py "$(TEST_ELF)" $(DDR)

ifeq ($(TEST_KERNEL),simple)
TRACE_ARG := --axi-trace $(OUT)/axi.csv
endif
sim verify: $(SIM) firmware
	python3 run_gdb.py $@ --kernel "$(TEST_KERNEL)" --gdb "$(GDB)" --elf "$(TEST_ELF)" $(DDR) $(TRACE_ARG)
endif
