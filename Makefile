# These two short commands always launch Verilator.
ifneq ($(filter sim verify,$(MAKECMDGOALS)),)
TARGET ?= verilator
ifneq ($(TARGET),verilator)
$(error sim and verify use Verilator. For a board use make run TARGET=fpga TEST_KERNEL=<name>)
endif
endif

include tools/project.mk

.PHONY: sim verify list-kernels
list-kernels:
	@$(MAKE) --no-print-directory -C tools/verilator $@

sim verify:
	$(MAKE) -C tools/verilator $@

# A plain "make MODEL=..." is the same as in SW/models. The build target
# at this level still builds firmware, so keep "make model" as an alias.
ifeq ($(origin MODEL),command line)
.DEFAULT_GOAL := model
endif
.PHONY: model model-help tftp embed yolo-onnx check-yolo-onnx
model model-help tftp embed:
	$(MAKE) --no-print-directory -f SW/models/Makefile $@

# Keep existing ONNX shortcuts independent of generic model discovery.
yolo-onnx check-yolo-onnx:
	$(MAKE) --no-print-directory -f SW/models/yolov10/Makefile $(if $(filter check-yolo-onnx,$@),check)
