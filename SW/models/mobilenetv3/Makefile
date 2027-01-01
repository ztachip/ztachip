# SPDX-License-Identifier: Apache-2.0
# Both targets read the same INT8 graph. Model discovery uses the folder name.
FAMILY := cnn
MODEL_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
include $(MODEL_DIR)/../tools/common.mk
PC_BUILD := $(ROOT)/build/cnn-pc
JOBS ?= 4

build-model: $(READY)
	"$(PY)" "$(TOOL_DIR)/mobilenetv3.py" --out-dir "$(OUT_DIR)"

# The Model tab builds the file on the host. Only this optional check
# links the board's TFTP client to a simulated Ethernet peer on the PC.
.PHONY: check check-tftp
check-tftp: build-model
	mkdir -p "$(PC_BUILD)"
	$(CXX) -std=c++17 -O2 -DZTA_SIM=1 -I"$(ROOT)/SW" test/tftp.cpp \
	    "$(ROOT)/SW/base/net.cpp" "$(ROOT)/SW/base/zuf.cpp" -o "$(PC_BUILD)/tftp_check"
	"$(PC_BUILD)/tftp_check" "$(OUT_DIR)/MOBILENETV3.ZUF"

check: check-tftp
	cmake -S "$(ROOT)/SW/sim_pc" -B "$(PC_BUILD)" -DCMAKE_BUILD_TYPE=Release
	cmake --build "$(PC_BUILD)" --target classification_check --parallel "$(JOBS)"
	"$(PY)" "$(TOOL_DIR)/check_classification.py" "$(OUT_DIR)/MOBILENETV3.ZUF" "$(PC_BUILD)/classification_check"

# Opt in to a full model replay. Keep the ELF and its inputs separate
# from the standalone CNN suite. The assembler's .incbin dependencies
# are invisible to Make, so force just the replay object to be rebuilt.
ZTA_SW := $(ROOT)/SW
include $(ROOT)/tools/toolchain.mk
include $(ROOT)/tools/compiler.mk
GDB ?= $(SIM_GDB)
REPLAY := $(ROOT)/build/mobilenetv3-replay
# Keep strict checking by default. The eight-core study explicitly
# selects the same DDR timing in warning mode for 4 KiB crossings.
REPLAY_DDR ?= --profile gen1 --strict-axi
# Never reuse objects between profiled and unprofiled graphs. The profile
# adds per-layer state to cnn::Model and drains every submitted slice.
REPLAY_OBJ := $(REPLAY)$(if $(filter yes,$(PROFILE)),/profile)
REPLAY_FLAGS := -DZTA_EMBEDDED_MODELS -DZTA_CNN_REPLAY $(if $(filter yes,$(PROFILE)),-DZTA_CNN_PROFILE)
.PHONY: replay-elf replay
replay-elf: build-model $(COMPILER)
	cmake -S "$(ROOT)/SW/sim_pc" -B "$(PC_BUILD)" -DCMAKE_BUILD_TYPE=Release
	cmake --build "$(PC_BUILD)" --target classification_check --parallel "$(JOBS)"
	"$(PY)" "$(TOOL_DIR)/check_classification.py" "$(OUT_DIR)/MOBILENETV3.ZUF" "$(PC_BUILD)/classification_check" --replay "$(REPLAY)"
	$(MAKE) -C "$(ZTA_SW)" -j$(JOBS) HAL=verilator TEST_KERNEL=cnn DEBUG=no \
	    EXTRA_CFLAGS="$(REPLAY_FLAGS)" OBJDIR="$(REPLAY_OBJ)" \
	    KERNEL_COMPILER="$(COMPILER)" -W apps/cnn/test/replay.cpp "$(REPLAY_OBJ)/cnn.elf"

replay: replay-elf
	$(MAKE) -C "$(ROOT)/tools/verilator" all JOBS="$(JOBS)"
	cd "$(ROOT)/tools/verilator" && python3 run_gdb.py verify --kernel cnn \
	    --gdb "$(GDB)" --elf "$(REPLAY_OBJ)/cnn.elf" $(REPLAY_DDR)
