# Add apps/<module>/test/test.cpp to register a module. Only build paths
# obtained from this list, including when the user supplies an uppercase name.
TEST_SW := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
TEST_MODULES := $(sort $(patsubst $(TEST_SW)/apps/%/test/test.cpp,%,$(wildcard $(TEST_SW)/apps/*/test/test.cpp)))
TEST_CHOICES := $(TEST_MODULES) all
upper = $(shell printf '%s\n' $(1) | LC_ALL=C tr a-z A-Z)
ifneq ($(words $(TEST_CHOICES)),$(words $(sort $(call upper,$(TEST_CHOICES)))))
$(error Test names must be unique after uppercasing. 'all' is reserved)
endif
ifneq ($(strip $(TEST_KERNEL)),)
ifneq ($(words $(TEST_KERNEL)),1)
$(error Select one TEST_KERNEL from $(TEST_CHOICES))
endif
# Old scripts may still request the detector suite by its former module name.
ifneq ($(filter yolo YOLO,$(TEST_KERNEL)),)
override TEST_KERNEL := cnn
endif
override TEST_KERNEL := $(strip $(foreach m,$(TEST_CHOICES),$(if $(filter $(m) $(call upper,$(m)),$(TEST_KERNEL)),$(m))))
ifeq ($(TEST_KERNEL),)
$(error Unknown TEST_KERNEL. Choose $(TEST_CHOICES))
endif
SELECTED := $(if $(filter all,$(TEST_KERNEL)),$(TEST_MODULES),$(TEST_KERNEL))
TEST_KERNEL_FLAGS := $(addprefix TEST_KERNEL_,$(call upper,$(sort $(SELECTED) $(TEST_KERNEL))))
endif
