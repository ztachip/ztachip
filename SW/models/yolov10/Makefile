# SPDX-License-Identifier: Apache-2.0
# From SW/models/yolov10 run "make" or "make check" for the PC comparison.
# SIZE=256, 320 (default) or 640 selects the detector input resolution.
# PC and FPGA read the same packed weights. Every TARGET writes one YOLOV10.ZUF.
# Set OUT_DIR to a separate directory to keep more than one resolution.
# PYTHON selects the host interpreter. JOBS controls the C++ test build.
FAMILY := cnn
MODEL_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
include $(MODEL_DIR)/../tools/common.mk

SIZE ?= 320
JOBS ?= 4
PC_BUILD := $(ROOT)/build/yolo-pc
ONNX := $(ROOT)/build/onnx
DETECTOR := $(OUT_DIR)/YOLOV10.ZUF

build-model: $(READY)
	"$(PY)" "$(TOOL_DIR)/prepare.py" --size "$(SIZE)" --out-dir "$(OUT_DIR)"

.PHONY: check
check: build-model
	cmake -S "$(ROOT)/SW/sim_pc" -B "$(PC_BUILD)" -DCMAKE_BUILD_TYPE=Release
	cmake --build "$(PC_BUILD)" --target yolo_check cnn_check --parallel "$(JOBS)"
	CNN_TEST_SIZE="$(SIZE)" CNN_TEST_MODEL="$(DETECTOR)" "$(PY)" "$(TOOL_DIR)/test_cnn.py"
	"$(PY)" "$(TOOL_DIR)/compare.py" "$(ONNX)/y10n.onnx" "$(DETECTOR)" "$(PC_BUILD)/yolo_check" "$(ONNX)/coco128" --skip 64

# Optional Gen1 regression for the 320 detector. Only this simulator
# ELF contains the model and reference heads. Nothing is installed in
# SW/fs. Force the object that consumes the invisible .incbin inputs.
ZTA_SW := $(ROOT)/SW
include $(ROOT)/tools/toolchain.mk
include $(ROOT)/tools/compiler.mk
GDB ?= $(SIM_GDB)
REPLAY := $(ROOT)/build/yolov10-replay
REPLAY_DDR ?= --profile gen1 --strict-axi
REPLAY_FLAGS := -DZTA_EMBEDDED_MODELS -DZTA_YOLO_REPLAY -DZTA_CNN_PROFILE
.PHONY: replay-elf replay check-shapes
replay-elf: build-model $(COMPILER)
	@test "$(SIZE)" = 320 || { echo "Detector replay needs SIZE=320" >&2; exit 1; }
	cmake -S "$(ROOT)/SW/sim_pc" -B "$(PC_BUILD)" -DCMAKE_BUILD_TYPE=Release
	cmake --build "$(PC_BUILD)" --target yolo_check --parallel "$(JOBS)"
	mkdir -p "$(REPLAY)"
	"$(PC_BUILD)/yolo_check" "$(DETECTOR)" "$(ROOT)/SW/sim_pc/camera.bmp" --replay "$(REPLAY)"
	cp "$(DETECTOR)" "$(REPLAY)/model.zuf"
	$(MAKE) -C "$(ZTA_SW)" -j$(JOBS) HAL=verilator TEST_KERNEL=cnn DEBUG=no \
	    EXTRA_CFLAGS="$(REPLAY_FLAGS)" OBJDIR="$(REPLAY)" \
	    KERNEL_COMPILER="$(COMPILER)" -W apps/cnn/test/yolo_replay.cpp "$(REPLAY)/cnn.elf"

replay: replay-elf
	$(MAKE) -C "$(ROOT)/tools/verilator" all JOBS="$(JOBS)"
	cd "$(ROOT)/tools/verilator" && python3 run_gdb.py verify --kernel cnn \
	    --gdb "$(GDB)" --elf "$(REPLAY)/cnn.elf" $(REPLAY_DDR)

# Verify the checked-in standalone cases against two already built files.
check-shapes: $(READY)
	"$(PY)" "$(TOOL_DIR)/kernel_shapes.py" "$(DETECTOR)" \
	    "$(ROOT)/SW/models/mobilenetv3/generated/MOBILENETV3.ZUF"
