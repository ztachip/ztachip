PROJ_NAME=ztachip
.DEFAULT_GOAL := all

HAL ?= fpga
LLM_TEST=no


########################################################

DEBUG ?= no
ifneq ($(DEBUG),yes)
ifneq ($(DEBUG),no)
$(error DEBUG must be yes or no)
endif
endif
BENCH=no
MULDIV=yes

# PC builds continue to use sim_pc/CMakeLists.txt. The FPGA application
# remains the default. Each RV32 platform gets its own object directory.

# One source file per CNN graph node. Keep tests and PC references in subdirectories.
CNN_NODES := $(wildcard apps/cnn/*.cpp)
APP_SRCS = base/newlib.c \
	base/ztalib.c \
	base/ztalog.c \
	base/tensor.cpp \
	base/util.c \
	base/graph.cpp \
	base/crt.S \
	base/task.S \
	base/net.cpp \
	src/vision_ai.cpp \
	src/mpy.cpp \
	apps/main/kernels/main.m.c \
	apps/color/kernels/color.m.c \
	apps/color/color.cpp \
	apps/of/kernels/of.m.c \
	apps/of/of.cpp \
	apps/canny/kernels/canny.m.c \
	apps/canny/canny.cpp \
	apps/harris/kernels/harris.m.c \
	apps/harris/harris.cpp \
	apps/resize/kernels/resize.m.c \
	apps/resize/resize.cpp \
	apps/gaussian/kernels/gaussian.m.c \
	apps/gaussian/gaussian.cpp \
	apps/equalize/kernels/equalize.m.c \
	apps/equalize/equalize.cpp \
	$(CNN_NODES) \
	apps/cnn/kernels/cnn.m.c \
	apps/cnn/kernels/point.m.c \
	apps/cnn/kernels/channel.m.c \
	apps/cnn/kernels/cnn_dw.m.c \
	apps/cnn/kernels/yolo_psa.m.c \
	apps/cnn/kernels/cnn_dwp.m.c \
	apps/nn/nn_add.cpp \
	apps/nn/nn_concat.cpp \
	apps/nn/nn_conv2d.cpp \
	apps/nn/nn.cpp \
	apps/nn/nn_logistic.cpp \
	apps/nn/nn_objdect.cpp \
	apps/nn/nn_poolavg.cpp \
	apps/nn/nn_reshape.cpp \
	apps/nn/nn_util.cpp \
	apps/nn/tf.cpp \
	apps/nn/tf_util.cpp \
	apps/nn/kernels/conv.m.c \
	apps/nn/kernels/fcn.m.c \
	apps/nn/kernels/objdet.m.c \
	apps/llm/kernels/llm.m.c \
	apps/llm/kernels/vlm.m.c \
	apps/llm/reference/llm_ref.c \
	apps/canny/reference/canny_ref.c \
	apps/color/reference/color_ref.c \
	apps/gaussian/reference/gaussian_ref.c \
	apps/harris/reference/harris_ref.c \
	apps/of/reference/of_ref.c \
	apps/equalize/reference/equalize_ref.c \
	apps/resize/reference/resize_ref.c \
	apps/nn/reference/nn_ref.c \
	apps/llm/llm.cpp \
	apps/llm/vision_encoder.cpp \
	apps/llm/tokenizer.cpp \
	apps/llm/gguf/gguf.cpp \
	base/zuf.cpp \
	apps/gdi/gdi.cpp \
	thirdparty/FatFs/ff.c \
	src/sdmm.c \
	src/chat.cpp

ifeq ($(HAL),fpga)
HAL_DRIVERS := src/soc.cpp hal/fpga/hal.c
CFLAGS += -DZTA_FPGA
SRCS = $(APP_SRCS)
OBJDIR = build
else ifeq ($(HAL),verilator)
ifeq ($(strip $(PROBE_SRCS) $(TEST_KERNEL)),)
$(error Verilator requires a standalone kernel. Use make sim TEST_KERNEL=simple from the repository root)
endif
HAL_DRIVERS := hal/verilator/hal.c hal/no_board_io.c
CFLAGS += -DZTA_VERILATOR -DSIMULATION -ffunction-sections -fdata-sections
LDFLAGS += -Wl,--no-relax
OBJDIR = build/verilator
else
$(error Unknown RV32 HAL "$(HAL)". Choose fpga or verilator. Use CMake for PC)
endif

ifneq ($(strip $(PROBE_SRCS)),)
# A standalone main owns the fixtures and does not use the application filesystem.
CFLAGS += -DZTA_STANDALONE_PROBE -ffunction-sections -fdata-sections
LDFLAGS += -Wl,--gc-sections
SRCS = $(PROBE_SRCS)
ifeq ($(HAL),fpga)
LDFLAGS += -Wl,--no-relax
endif
endif

INC  =
LIBS = 
LIBSINC = -L$(OBJDIR)
LDSCRIPT = linker.ld

#include ../../../resources/gcc.mk
# Set it to yes if you are using the sifive precompiled GCC pack
SIFIVE_GCC_PACK ?= yes

ifeq ($(SIFIVE_GCC_PACK),yes)
include ../tools/toolchain.mk
else
	RISCV_NAME ?= riscv32-unknown-elf
	ifeq ($(MULDIV),yes)
		RISCV_PATH ?= /opt/riscv32im/
	else
		RISCV_PATH ?= /opt/riscv32i/
	endif
endif

MABI=ilp32
MARCH := rv32im

CFLAGS += -Wall -Wno-unused-variable -Wno-misleading-indentation -march=$(MARCH) -mabi=$(MABI)
LDFLAGS += -march=$(MARCH)  -mabi=$(MABI) 

#include ../../../resources/subproject.mk


# Both RV32 launch modes need optimized code. At -O0 the generated color
# kernel alone can exceed the task spacing in base/task.S. Keep GDB symbols.
CFLAGS += -O3 -ggdb

ifeq ($(BENCH),yes)
	CFLAGS += -fno-inline
endif

ifeq ($(LLM_TEST),yes)
	CFLAGS += -DZTACHIP_LLM_TEST
endif

CFLAGS += -I./apps/nn/flatbuffer

ifeq ($(SIFIVE_GCC_PACK),yes)
	RISCV_CLIB=$(RISCV_PATH)/$(RISCV_NAME)/lib/$(MARCH)/$(MABI)/
else
	RISCV_CLIB=$(RISCV_PATH)/$(RISCV_NAME)/lib/
endif

RISCV_OBJCOPY = $(RISCV_PATH)/bin/$(RISCV_NAME)-objcopy
RISCV_OBJDUMP = $(RISCV_PATH)/bin/$(RISCV_NAME)-objdump
RISCV_CC=$(RISCV_PATH)/bin/$(RISCV_NAME)-gcc
RISCV_AR=$(RISCV_PATH)/bin/$(RISCV_NAME)-ar

# Header moves (e.g. apps/yolo to apps/cnn) must not strand incremental
# builds with a missing prerequisite. GCC emits a dummy rule for each header.
DEPFLAGS := -MD -MP
CFLAGS += $(EXTRA_CFLAGS) $(DEPFLAGS) -fstrict-volatile-bitfields -fno-strict-aliasing
LDFLAGS +=  -nostdlib -lgcc -lc -lm -lstdc++ -lgcc -lc -lgcc -mcmodel=medany -nostartfiles -ffreestanding -Wl,-Bstatic,-T,$(LDSCRIPT),-Map,$(OBJDIR)/$(PROJ_NAME).map,--print-memory-usage

# Applications fetch models from the TFTP folder by default. Only models
# explicitly staged by the developer are eligible for an opt-in build.
ifeq ($(strip $(TEST_KERNEL) $(PROBE_SRCS)),)
APP_MAIN := $(or $(PROJECT_MAIN),$(MAIN),src/main.cpp)
ifneq ($(filter $(abspath src/main.cpp),$(abspath $(APP_MAIN)))$(filter yes,$(LIBRARY_ONLY)),)
# Keep camera PCORE programs on 4 KiB boundaries.
$(OBJDIR)/%.m.o: private CFLAGS += -fdata-sections
endif
EMBED_MODELS ?= no
# .incbin inputs are invisible to GCC. Check for added/removed filenames
# and also track the files themselves for same-size weight replacements.
.PHONY: check-model-files
$(OBJDIR)/model_files.h: check-model-files fs/embed.py | $(OBJDIR)
	@python3 fs/embed.py "$@" --models "$(EMBED_MODELS)"
$(OBJDIR)/base/newlib.o $(OBJDIR)/base/zuf.o: private CFLAGS += -DZTA_EMBEDDED_MODELS
$(OBJDIR)/base/newlib.o: private CFLAGS += -I"$(OBJDIR)"
$(OBJDIR)/base/newlib.o: $(OBJDIR)/model_files.h
ifeq ($(EMBED_MODELS),yes)
$(OBJDIR)/base/newlib.o: $(wildcard fs/models/*.ZUF)
endif
endif

ifneq ($(strip $(TEST_KERNEL)),)
include tests/standalone.mk
endif

OBJS := $(SRCS) $(filter-out $(SRCS),$(HAL_DRIVERS))
OBJS := $(OBJS:.c=.o)
OBJS := $(OBJS:.cpp=.o)
OBJS := $(OBJS:.S=.o)
OBJS := $(OBJS:..=miaou)
OBJS := $(addprefix $(OBJDIR)/,$(OBJS))

ifeq ($(LIBRARY_ONLY),yes)
# The MicroPython port owns startup and main. No application entry object.
MAIN_OBJ :=
else ifneq ($(strip $(PROJECT_MAIN)),)
MAIN_OBJ := $(OBJDIR)/project_main.o
ifneq ($(abspath $(PROJECT_MAIN)),$(abspath src/main.cpp))
ENTRY_SUPPORT := $(OBJDIR)/hal/riscv/entry.o
endif
else
MAIN ?= src/main.cpp
MAIN_OBJ := $(MAIN)
MAIN_OBJ := $(MAIN_OBJ:.c=.o)
MAIN_OBJ := $(MAIN_OBJ:.cpp=.o)
MAIN_OBJ := $(addprefix $(OBJDIR)/,$(MAIN_OBJ))
endif

ifneq ($(strip $(TEST_KERNEL)),)
all: $(OBJDIR)/$(TEST_KERNEL).elf
else ifeq ($(LIBRARY_ONLY),yes)
all: $(OBJDIR)/libzta.a
else
all: $(OBJDIR)/$(PROJ_NAME).elf $(OBJDIR)/$(PROJ_NAME).hex $(OBJDIR)/$(PROJ_NAME).asm $(OBJDIR)/$(PROJ_NAME).v $(OBJDIR)/libzta.a
endif

ifneq ($(strip $(PROJECT_MAIN)),)
# Compile the selected application in place, including a main outside the SDK.
# Always recompile this single unit so a different, older file also takes effect.
.PHONY: force-project-main
$(MAIN_OBJ): $(PROJECT_MAIN) force-project-main | $(OBJDIR)
	$(RISCV_CC) -c $(CFLAGS) $(INC) -I. -Isrc -o $@ "$<"
endif

$(OBJDIR)/libzta.a: $(OBJS) | $(OBJDIR)
	rm -f $@
	$(RISCV_AR) rcs $@ $^

$(OBJDIR)/%.elf: $(OBJS) $(MAIN_OBJ) $(ENTRY_SUPPORT) $(REF_LIB) $(LDSCRIPT) | $(OBJDIR)
	$(RISCV_CC) $(CFLAGS) -o $@ $(filter-out $(REF_LIB) $(LDSCRIPT),$^) $(LINK_START) $(LDFLAGS) $(LIBSINC) $(LIBS) $(LINK_END)

%.hex: %.elf
	$(RISCV_OBJCOPY) -O ihex $^ $@

%.bin: %.elf
	$(RISCV_OBJCOPY) -O binary $^ $@

%.v: %.elf
	$(RISCV_OBJCOPY) -O verilog $^ $@

%.asm: %.elf
	$(RISCV_OBJDUMP) -S -d $^ > $@

$(OBJDIR)/%.o: %.c
	mkdir -p $(dir $@)
	$(RISCV_CC) -c $(CFLAGS)  $(INC) -o $@ $<
# Only legacy SW builds request separate assembly listings.
ifeq ($(strip $(PROJECT_MAIN) $(LIBRARY_ONLY) $(TEST_KERNEL)),)
	$(RISCV_CC) -S $(CFLAGS)  $(INC) -o $@.disasm $<
endif

$(OBJDIR)/%.o: %.cpp
	mkdir -p $(dir $@)
	$(RISCV_CC) -c $(CFLAGS)  $(INC) -o $@ $<

$(OBJDIR)/%.o: %.S
	mkdir -p $(dir $@)
	$(RISCV_CC) -c $(CFLAGS) -o $@ $< -D__ASSEMBLY__=1

$(OBJDIR):
	mkdir -p $@

# Share generation and cleanup rules with make -f makefile.kernels.
include makefile.kernels

# Rebuild a kernel object when any generated input changes. Only the
# generated C file is passed to gcc, via $< in the C rule above.
$(addprefix $(OBJDIR)/,$(addsuffix .o,$(KERNEL_SRCS))): $(OBJDIR)/%.m.o: %.m.c %.m.h %.p.img

# base/task.S spaces tasks 2048 bytes apart. Reserve two 64-byte switch
# frames. GCC checks each generated function individually, not its callees.
$(OBJDIR)/%.m.o: private CFLAGS += -Werror=stack-usage=1920

# Rebuild existing objects when moving to the HAL or editing its interfaces.
ifneq ($(strip $(TEST_KERNEL)),)
$(OBJS) $(MAIN_OBJ): tests/standalone.mk tests/modules.mk $(TEST_MANIFEST) $(wildcard $(addsuffix /test.mk,$(TEST_DIRS)))
endif
# Refresh the objects once on a compiler switch, including a clean reinstall. Old
# dependency files may still reference headers below a removed toolchain.
TOOLCHAIN_STAMP := $(OBJDIR)/.toolchain
# Ignore pre-migration dependency files once, before their first -MP build.
TOOLCHAIN_ID := $(realpath $(RISCV_CC))
ifneq ($(TOOLCHAIN_ID),)
TOOLCHAIN_ID += $(DEPFLAGS)
ifneq ($(strip $(file <$(TOOLCHAIN_STAMP))),$(TOOLCHAIN_ID))
.PHONY: compiler-changed
$(TOOLCHAIN_STAMP): compiler-changed
endif
$(TOOLCHAIN_STAMP): | $(OBJDIR)
	@printf '%s\n' "$(TOOLCHAIN_ID)" > "$@"
$(OBJS) $(MAIN_OBJ) $(REF_OBJS) $(ENTRY_SUPPORT): $(TOOLCHAIN_STAMP)
endif

$(OBJS) $(MAIN_OBJ) $(ENTRY_SUPPORT): makefile hal/hal.h hal/riscv/runtime.h base/types.h
ifeq ($(HAL),fpga)
$(OBJS) $(MAIN_OBJ): hal/fpga/registers.h
endif

clean:
	rm -rf $(OBJDIR)

.SECONDARY: $(OBJS)

ifneq ($(strip $(PROJECT_MAIN) $(LIBRARY_ONLY) $(TEST_KERNEL)),)
ifeq ($(strip $(file <$(TOOLCHAIN_STAMP))),$(TOOLCHAIN_ID))
-include $(OBJS:.o=.d) $(REF_OBJS:.o=.d)
endif
endif
