# Build the same port in place for the host or the RV32 HAL. Keep the core
# checkout read-only. py/mkrules.mk provides the libmicropython.a rule.
include $(MICROPY_DIR)/py/mkenv.mk
QSTR_DEFS = qstrdefsport.h
MICROPY_ROM_TEXT_COMPRESSION = 1
include $(TOP)/py/py.mk

CFLAGS += -DZTA_PROJECT_PORT -I. -I$(TOP) -I$(BUILD) -Wall -ggdb -ffunction-sections -fdata-sections
SRC_C = main.c zta.c uart_core.c shared/readline/readline.c \
        shared/runtime/pyexec.c shared/runtime/stdout_helpers.c
SRC_QSTR += zta.c shared/readline/readline.c shared/runtime/pyexec.c
ifeq ($(PLATFORM),pc-sim)
CFLAGS += -DZTA_SIM $(if $(filter yes,$(ZTA_DEBUG)),-O0,-Os)
else
CFLAGS += -O3 -march=rv32im -mabi=ilp32 -fno-strict-aliasing
SRC_C += shared/libc/printf.c shared/libc/string0.c
SRC_ASM = setjmp.S crt.S
endif
OBJ += $(PY_CORE_O) $(addprefix $(BUILD)/,$(SRC_C:.c=.o) $(SRC_ASM:.S=.o))
include $(TOP)/py/mkrules.mk

# Refresh an existing interpreter archive when the port's flags change.
$(OBJ): project.mk
