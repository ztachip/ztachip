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
