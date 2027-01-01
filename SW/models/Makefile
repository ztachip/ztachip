# SPDX-License-Identifier: Apache-2.0
# A model is an immediate child with its own Makefile. No registration list.
HERE := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
MODEL_FILES := $(wildcard $(HERE)/*/Makefile)
MODELS := $(filter-out tools tool,$(notdir $(patsubst %/Makefile,%,$(MODEL_FILES))))
.DEFAULT_GOAL := $(if $(filter undefined,$(origin MODEL)),help,build)

# Set TFTP_DIR here, in the environment or on the make command line. It is
# a host directory shared with your TFTP server, e.g. /media/sf_VM/work.
TFTP_DIR ?=
# A host path may contain dollar signs. Never expand them as Make functions.
override TFTP_DIR := $(value TFTP_DIR)
PYTHON ?= python3

.PHONY: help model-help build model all tftp embed list-models setup check-setup
help model-help:
	@echo 'Available model folders: $(MODELS)'
	@echo 'make all  or  make MODEL=<folder> [TARGET=both|fpga|pc-sim]'
	@echo 'make tftp MODEL=<folder>|all TFTP_DIR=/path/to/server/root'
	@echo 'Build defaults to both platforms. Each model documents its own options.'
	@echo 'Deployment copies generated/<UPPERCASE_FOLDER>.ZUF and skips *_PC.ZUF.'
	@echo 'Models marked TFTP_ONLY are excluded from embedded firmware.'

# The IDE queries Make so a new model needs no separate registration.
list-models:
	@printf '%s\n' $(MODELS)

# Install one environment per converter family, without downloading weights.
# New models that reuse a converter share its environment.
FAMILIES := $(notdir $(patsubst %/requirements.txt,%,$(wildcard $(HERE)/tools/*/requirements.txt)))
setup check-setup:
	@set -e; for family in $(FAMILIES); do \
		$(MAKE) --no-print-directory -f "$(HERE)/tools/common.mk" FAMILY="$$family" $@; \
	done

# Accept one literal folder name only. Use the discovered names as patterns,
# never the user input, so MODEL=% cannot select multiple directories.
ifeq ($(MODEL),all)
SELECTED := $(MODELS)
else ifeq ($(words $(MODEL)),1)
SELECTED := $(filter $(MODELS),$(MODEL))
endif

# Builds may share an environment and download cache. Also finish a requested
# build before "make build tftp" or "make build embed" copies its output.
.NOTPARALLEL:
model: build
all: $(addprefix build/,$(MODELS))
ifneq ($(SELECTED),)
build: $(addprefix build/,$(SELECTED))

tftp embed:
	@"$(PYTHON)" "$(HERE)/tools/deploy.py" "$@" $(SELECTED)
else
build tftp embed:
	@echo 'Set MODEL to one of: $(MODELS) all' >&2; exit 2
endif
export TFTP_DIR

# Run the child's default target exactly as if the user had entered its
# directory. Keep relative file options anchored to the original caller.
PATH_OPTIONS := OUT_DIR CHECKPOINT REFERENCE_TEXT REFERENCE_VISION
forward_path = $(if $($(1)),$(1)="$(if $(filter /%,$(firstword $($(1)))),,$(CURDIR)/)$($(1))")
.PHONY: $(addprefix build/,$(MODELS))
$(addprefix build/,$(MODELS)): build/%:
	$(MAKE) --no-print-directory -C "$(HERE)/$*" MODEL="$*" $(foreach v,$(PATH_OPTIONS),$(call forward_path,$(v)))
