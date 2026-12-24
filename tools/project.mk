# Each project selects a platform and a program independently.
ZTA_SDK := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
ZTA_SW := $(ZTA_SDK)/SW
RTL := $(ZTA_SDK)/tools/verilator
PORT := $(ZTA_SDK)/micropython/ztachip_port
TARGET ?= pc-sim
MODE ?= $(if $(strip $(TEST_KERNEL)),standalone-kernel,bare-metal)
DEBUG ?= no
JOBS ?= 4
RISCV_PATH ?= /opt/riscv
RISCV_NAME ?= riscv32-unknown-elf
CROSS_BIN := $(abspath $(RISCV_PATH))/bin/$(RISCV_NAME)-
OPENOCD ?= localhost:3333
PLATFORM := $(if $(filter pc,$(TARGET)),pc-sim,$(TARGET))
APP := $(if $(filter micropython,$(MODE)),micro-python,$(MODE))
ifeq ($(APP),bare-metal)
MAIN ?= $(ZTA_SW)/src/main.cpp
ENTRY := $(abspath $(MAIN))
endif
ifeq ($(PLATFORM),fpga)
GDB ?= $(shell if "$(CROSS_BIN)gdb" -nx --version >/dev/null 2>&1; then echo "$(CROSS_BIN)gdb"; else echo gdb-multiarch; fi)
else
GDB ?= $(if $(filter pc-sim,$(PLATFORM)),gdb,gdb-multiarch)
endif

.PHONY: help config build run debug
help:
	@echo "make config|build|run|debug TARGET=pc-sim|fpga MODE=bare-metal|micro-python"
	@echo "make config|build|run|debug TARGET=verilator|fpga MODE=standalone-kernel TEST_KERNEL=<name>"
	@echo "make run TARGET=verilator MODE=standalone-kernel TEST_KERNEL=simple"
	@echo "make debug TARGET=fpga MODE=standalone-kernel TEST_KERNEL=resize"
	@echo "make list-kernels | make verify TEST_KERNEL=<name> | make sim TEST_KERNEL=<name>"
	@echo "See SW/hal/README.md for setup and device controls."

ifneq ($(filter config build run debug,$(MAKECMDGOALS)),)
ifneq ($(strip $(KERNEL)),)
$(error Use TEST_KERNEL=<module> for standalone tests)
endif
ifneq ($(words $(TARGET)),1)
$(error Choose one target)
endif
ifeq ($(filter pc-sim fpga verilator,$(PLATFORM)),)
$(error Choose TARGET=pc-sim, fpga or verilator)
endif
ifneq ($(words $(MODE)),1)
$(error Choose one mode)
endif
ifeq ($(filter bare-metal micro-python standalone-kernel,$(APP)),)
$(error Choose MODE=bare-metal, micro-python or standalone-kernel)
endif
ifeq ($(PLATFORM),verilator)
ifneq ($(APP),standalone-kernel)
$(error Verilator supports MODE=standalone-kernel only. Use TARGET=pc-sim or fpga for $(APP))
endif
endif
ifneq ($(filter yes no,$(DEBUG)),$(DEBUG))
$(error DEBUG must be yes or no)
endif
ifneq ($(words $(DEBUG)),1)
$(error DEBUG must be yes or no)
endif
# Do not leak project options into the host compiler or upstream interpreter.
MAKEOVERRIDES := $(filter-out TARGET=% MODE=% DEBUG=% MAIN=% TEST_KERNEL=%,$(MAKEOVERRIDES))
unexport TARGET MODE DEBUG MAIN TEST_KERNEL

BUILD_ROOT := $(CURDIR)/build
MP_DEPS := $(ZTA_SDK)/build/deps
# VirtualBox shares can reject directory renames and contain case-insensitive
# paths. Stage the upstream tree and build the interpreter on the Linux disk.
ifneq ($(filter pc-sim micro-python,$(PLATFORM) $(APP)),)
ifneq ($(filter /media/sf_% vboxsf,$(CURDIR) $(ZTA_SDK) $(shell findmnt -n -o FSTYPE -T "$(CURDIR)" 2>/dev/null)),)
BUILD_ROOT := $(HOME)/.cache/ztachip$(CURDIR)
MP_DEPS := $(HOME)/.cache/ztachip/deps
endif
endif
OUT := $(BUILD_ROOT)/$(PLATFORM)/$(APP)-$(if $(filter yes,$(DEBUG)),debug,release)
PROGRAM := $(OUT)/$(if $(filter pc-sim,$(PLATFORM)),sim_pc,ztachip.elf)
ifeq ($(APP),standalone-kernel)
ifeq ($(PLATFORM),pc-sim)
$(error standalone-kernel requires TARGET=fpga or verilator)
endif
include $(ZTA_SW)/tests/modules.mk
ifeq ($(strip $(TEST_KERNEL)),)
$(error Set TEST_KERNEL to one of $(TEST_CHOICES))
endif
ENTRY := $(ZTA_SW)/tests/runner.cpp
TEST_ROOT := $(RTL)/build/$(if $(filter fpga,$(PLATFORM)),fpga/,)$(TEST_KERNEL)
OUT := $(TEST_ROOT)/firmware
PROGRAM := $(OUT)/$(TEST_KERNEL).elf
else
ifneq ($(strip $(TEST_KERNEL)),)
$(error TEST_KERNEL belongs to MODE=standalone-kernel)
endif
ifeq ($(APP),micro-python)
ENTRY := $(PORT)/main.c
MP_BUILD := $(OUT)/mpy
MP_LIB := $(MP_BUILD)/libmicropython.a
MICROPY_DIR ?= $(MP_DEPS)/micropython-1.24.1
.PHONY: interpreter
interpreter:
	python3 "$(ZTA_SDK)/tools/micropython_source.py" "$(abspath $(MICROPY_DIR))"
	$(MAKE) -C "$(PORT)" -f project.mk -j$(JOBS) PLATFORM=$(PLATFORM) BUILD="$(MP_BUILD)" \
	    MICROPY_DIR="$(abspath $(MICROPY_DIR))" ZTA_DEBUG=$(DEBUG) \
	    CROSS_COMPILE="$(if $(filter-out pc-sim,$(PLATFORM)),$(CROSS_BIN))" lib
build: interpreter
endif
endif

config:
	@echo "TARGET=$(PLATFORM) MODE=$(APP)"
	@echo "ENTRY=$(ENTRY)"
ifeq ($(APP),standalone-kernel)
	@echo "TEST_KERNEL=$(TEST_KERNEL) FLAGS=$(TEST_KERNEL_FLAGS)"
endif
ifeq ($(APP),micro-python)
	@echo "MICROPY_DIR=$(abspath $(MICROPY_DIR))"
endif
	@echo "PROGRAM=$(PROGRAM)"
run debug: build
build: config $(ENTRY)
ifeq ($(PLATFORM),verilator)
.PHONY: rtl
rtl:
	$(MAKE) -C "$(RTL)" all JOBS=$(JOBS)
build: rtl
endif

ifeq ($(APP),standalone-kernel)
build:
	$(MAKE) -C "$(RTL)" firmware TEST_KERNEL="$(TEST_KERNEL)" STANDALONE_TARGET=$(PLATFORM) JOBS=$(JOBS)
ifeq ($(PLATFORM),verilator)
run debug:
	$(MAKE) -C "$(RTL)" $(if $(filter run,$@),run-kernel,sim) TEST_KERNEL="$(TEST_KERNEL)" GDB="$(GDB)"
endif
else ifeq ($(PLATFORM),pc-sim)
build:
	cmake -S "$(ZTA_SW)/sim_pc" -B "$(OUT)" $(if $(MP_LIB),,-DZTA_MAIN="$(ENTRY)") -DZTA_MICROPY_LIB="$(MP_LIB)" \
	    -DCMAKE_BUILD_TYPE=$(if $(filter yes,$(DEBUG)),Debug,RelWithDebInfo)
	cmake --build "$(OUT)" --target sim_pc --parallel $(JOBS)
run:
ifeq ($(APP),micro-python)
	@if test -t 0; then saved=$$(stty -g); trap 'stty "$$saved"' EXIT; stty -icanon -echo min 1 time 0; fi; "$(PROGRAM)"
else
	"$(PROGRAM)"
endif
debug:
	"$(GDB)" -q -nx "$(PROGRAM)" -ex start
else
include $(ZTA_SDK)/tools/compiler.mk

# The same read-only files are linked into both RV32 builds.
FS := $(ZTA_SW)/fs
ASSETS := $(addprefix $(FS)/,$(shell awk -F'"' '/^raw_data = read_file/{print $$2}' $(FS)/bin2c.py))
ARRAYS := $(addprefix $(FS)/gen/,$(shell awk -F'"' '/^write_c_array/{print $$2 ".c"}' $(FS)/bin2c.py))
ifneq ($(filter-out $(wildcard $(ARRAYS)),$(ARRAYS)),)
.PHONY: $(FS)/gen/.ready
endif
$(FS)/gen/.ready: $(FS)/bin2c.py $(ASSETS)
	cd "$(FS)" && mkdir -p gen && python3 bin2c.py && touch gen/.ready

RV_BUILD = $(MAKE) -C "$(ZTA_SW)" -j$(JOBS) HAL=$(PLATFORM) DEBUG=$(DEBUG) \
    OBJDIR="$(OUT)" KERNEL_COMPILER="$(COMPILER)"
build: $(COMPILER) $(FS)/gen/.ready
ifeq ($(APP),micro-python)
	# Only the port archive provides main(). Build the SDK as a library.
	$(RV_BUILD) LIBRARY_ONLY=yes "$(OUT)/libzta.a"
	"$(CROSS_BIN)gcc" -march=rv32im -mabi=ilp32 -nostdlib -nostartfiles -o "$(PROGRAM)" \
	    "$(MP_BUILD)/crt.o" -Wl,--start-group "$(MP_LIB)" "$(OUT)/libzta.a" \
	    -lgcc -lc -lgloss -lm -lstdc++ -Wl,--end-group -Wl,--no-relax,-T,"$(PORT)/linker.ld"
else
	$(RV_BUILD) PROJECT_MAIN="$(ENTRY)" "$(PROGRAM)"
endif
endif
ifeq ($(PLATFORM),fpga)
# Match the board guide. Keep connect, reset, load and continue in one file
# so a failed command stops the sequence. Catch a failed standalone test.
run debug:
	@printf '%s\n' 'set pagination off' 'target remote $(OPENOCD)' \
	    'set remotetimeout 60' 'set arch riscv:rv32' 'monitor reset halt' 'load' \
	    $(if $(filter debug,$@),'tbreak *main') $(if $(filter standalone-kernel,$(APP)),'tbreak *kernel_failed') 'continue' > "$(OUT)/board.gdb"
	"$(GDB)" -q -nx "$(PROGRAM)" -ex "source $(ZTA_SDK)/tools/gdb/zta.py" -x "$(OUT)/board.gdb"
endif
endif
