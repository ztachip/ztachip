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
