# SPDX-License-Identifier: Apache-2.0
# SmolVLM2-256M builds the text decoder, tokenizer, image encoder and
# projector together. Run these commands from the repository root.
#   make model MODEL=smolVLM2
#   make model MODEL=smolVLM2 TARGET=pc-sim CHECKPOINT="$HOME/weights/smolvlm2"
# Or run "make" inside SW/models/smolVLM2. All paths are interpreted
# from the directory where Make runs. Command-line values override the defaults.
FAMILY := vlm
MODEL_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
include $(MODEL_DIR)/../tools/common.mk

# Host setup and output location (defaults in ../tools/common.mk).
# PYTHON=python3    Python 3.10+ with venv. Select e.g. PYTHON=python3.12.
# TARGET=both       fpga packs matrices in 8-lane PCORE order (--target zta).
#                   pc-sim uses row-major matrices (--target sim_pc).
#                   both runs each exporter once, sharing the checkpoint cache.
# OUT_DIR=<repository>/SW/models/smolVLM2/generated
#                   Both layouts and their reports share this directory.
#                   Supply another directory to keep experimental builds.
#
# CHECKPOINT=<directory>  Default empty downloads the pinned Hugging Face
# revision on first use. A local snapshot with JSON files and safetensors
# skips the download. The model ID and commit are pinned in generate_zuf.py.
CHECKPOINT ?=

# EMBEDDING=INT8    Default token table uses signed bytes and a FLOAT16 scale
#                   per 32 entries. Matches LLM_TOKEN_EMBEDDING_INT8=1.
# EMBEDDING=FLOAT16 Store half-precision tokens. Requires a runtime built with
#                   LLM_TOKEN_EMBEDDING_INT8=0. Other matrices are unchanged.
EMBEDDING ?= INT8

# FP16_SUBNORMALS=off   Flush tiny half-precision values to zero on both
#                       platforms to match the Gen1 FPU.
# FP16_SUBNORMALS=on    Retain subnormals for reference experiments.
FP16_SUBNORMALS ?= off

# VERIFY_KNOWN=auto   Compare both payloads against the saved target hashes
#                     for INT8 + off. Other settings have different hashes.
# VERIFY_KNOWN=yes    Require those exact defaults and both hash matches.
# VERIFY_KNOWN=no     Skip saved hashes. Identity and layout checks still run.
VERIFY_KNOWN ?= auto

# REFERENCE_TEXT=<file> and REFERENCE_VISION=<file> are optional and independent.
# Leave empty to skip comparison. To compare your own saved ZUFs, select ONE
# TARGET and give the matching filenames. Named files must match byte for byte.
# Older unnamed references are compared by their original records.
REFERENCE_TEXT ?=
REFERENCE_VISION ?=

# Example: compare a previous FPGA text model while rebuilding both components.
#   make model MODEL=smolVLM2 TARGET=fpga REFERENCE_TEXT=old/TEXT_ZTA.ZUF
# Each successful build refreshes only its SmolVLM2 files and build report.
#   fpga     SMOLVLM2.ZUF     smolvlm2-fpga-report.json
#   pc-sim   SMOLVLM2_PC.ZUF  smolvlm2-pc-sim-report.json
# For a standalone Python export, --out-dir names the final directory itself.
# The Make recipes use --replace so verified builds can be repeated safely.
# The node API takes "SMOLVLM2" for both vision and text. A generated
# file holds both components. Reference options compare the original
# separate exports before merging. From SW/models, deploy the FPGA file
# with "make tftp MODEL=smolVLM2 TFTP_DIR=/path".

ifeq ($(VERIFY_KNOWN),auto)
VERIFY := $(if $(and $(filter INT8 int8,$(EMBEDDING)),$(filter off,$(FP16_SUBNORMALS))),yes,no)
else ifeq ($(VERIFY_KNOWN),yes)
VERIFY := yes
else ifeq ($(VERIFY_KNOWN),no)
VERIFY := no
else
$(error Use VERIFY_KNOWN=auto, yes or no)
endif
ifeq ($(TARGET),both)
ifneq ($(strip $(REFERENCE_TEXT) $(REFERENCE_VISION)),)
$(error Reference files are layout-specific. Select TARGET=fpga or TARGET=pc-sim)
endif
endif

# Keep paths as single arguments, including checkpoints on shared drives.
ifeq ($(VERIFY),yes)
LLM_OPTIONS += --verify-known
endif
ifneq ($(strip $(CHECKPOINT)),)
LLM_OPTIONS += --checkpoint "$(CHECKPOINT)"
endif
ifneq ($(strip $(REFERENCE_TEXT)),)
LLM_OPTIONS += --reference-text "$(REFERENCE_TEXT)"
endif
ifneq ($(strip $(REFERENCE_VISION)),)
LLM_OPTIONS += --reference-vision "$(REFERENCE_VISION)"
endif

# Serialize the two layouts even with make -j. They read the same ~1 GB
# checkpoint and each converter needs its own temporary arrays.
.NOTPARALLEL:
.PHONY: $(PLATFORMS)
build-model: $(PLATFORMS)
$(PLATFORMS): $(READY)
	"$(PY)" "$(TOOL_DIR)/generate_zuf.py" --target $(if $(filter fpga,$@),zta,sim_pc) \
	    --out-dir "$(OUT_DIR)" --replace \
	    --embedding "$(EMBEDDING)" --fp16-subnormals "$(FP16_SUBNORMALS)" $(LLM_OPTIONS)
