# SPDX-License-Identifier: Apache-2.0
# One selection for the project, submakes and VS Code. Resolve "current"
# once, so submakes use the same compiler path for the entire build.
ZTA_TOOLCHAIN_HOME ?= /opt/ztachip
ZTA_RELEASE := $(realpath $(ZTA_TOOLCHAIN_HOME)/current)
RISCV_PATH ?= $(if $(ZTA_RELEASE),$(ZTA_RELEASE)/riscv,/opt/riscv)
RISCV_NAME ?= riscv32-unknown-elf
CROSS_BIN := $(abspath $(RISCV_PATH))/bin/$(RISCV_NAME)-
export RISCV_PATH RISCV_NAME ZTA_TOOLCHAIN_HOME
# Legacy simulator-only setups can still use the distro debugger.
SIM_GDB := $(if $(ZTA_RELEASE),$(CROSS_BIN)gdb,gdb-multiarch)
