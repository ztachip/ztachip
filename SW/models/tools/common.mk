# SPDX-License-Identifier: Apache-2.0
# Common host environment for one model family. Use different environments for
# CNN and VLM so building a detector does not install the tokenizer stack.
TOOLS := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
TOOL_DIR := $(TOOLS)/$(FAMILY)
ROOT := $(abspath $(TOOLS)/../../..)
PYTHON ?= python3
OUT_DIR ?= $(MODEL_DIR)/generated
TARGET ?= both
ifeq ($(strip $(OUT_DIR)),)
$(error OUT_DIR must name a directory)
endif
ifeq ($(TARGET),both)
PLATFORMS := fpga pc-sim
else ifeq ($(TARGET),fpga)
PLATFORMS := fpga
else ifeq ($(TARGET),pc-sim)
PLATFORMS := pc-sim
else
$(error Choose TARGET=both, TARGET=fpga or TARGET=pc-sim)
endif

# Changing Python minor version or requirements must refresh the wheels.
# Copies also work on VirtualBox shares that do not permit symbolic links.
PY_VERSION := $(shell "$(PYTHON)" -c 'import sys; print("%d.%d" % sys.version_info[:2] if sys.version_info >= (3, 10) else "")')
ifeq ($(PY_VERSION),)
$(error Select Python 3.10 or newer with PYTHON=python3.10 or PYTHON=python3.12)
endif
ENV_DIR := $(ROOT)/build/$(FAMILY)-py$(PY_VERSION)
PY := $(ENV_DIR)/bin/python
READY := $(ENV_DIR)/.ready
.DEFAULT_GOAL := build-model
.PHONY: build-model setup check-setup
setup: $(READY)
	@"$(PY)" -m pip check

# The installer check must leave the checkout unchanged.
check-setup:
	@test -x "$(PY)" && test -f "$(READY)" && ! test "$(TOOL_DIR)/requirements.txt" -nt "$(READY)" || \
		{ echo "Run make -C SW/models setup to prepare the $(FAMILY) converter." >&2; exit 1; }
	@"$(PY)" -m pip check

$(READY): $(TOOL_DIR)/requirements.txt
	"$(PYTHON)" -m venv --copies "$(ENV_DIR)"
	"$(PY)" -m pip install --disable-pip-version-check --only-binary=:all: -r "$<"
	@touch "$@"
