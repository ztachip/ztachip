# Included by SW/makefile for a standalone RV32 test. TEST_KERNEL is the selector.
include tests/modules.mk
ifeq ($(origin OBJDIR),file)
OBJDIR := build/tests/$(HAL)/$(TEST_KERNEL)
endif
TEST_DIRS := $(addsuffix /test,$(addprefix apps/,$(SELECTED)))
TEST_SOURCES := $(foreach d,$(TEST_DIRS),$(wildcard $(d)/*.cpp $(d)/*.c))
TEST_LISTS := $(foreach d,$(TEST_DIRS),$(wildcard $(d)/files.txt))
TEST_FILES := $(sort $(foreach list,$(TEST_LISTS),$(file <$(list))))
MODULES := $(SELECTED)
TEST_EXTRA :=
-include $(foreach d,$(TEST_DIRS),$(wildcard $(d)/test.mk))
TEST_KERNELS := $(sort apps/main/kernels/main.m $(foreach m,$(MODULES),$(wildcard apps/$(m)/kernels/*.m)))
TEST_LIBS := $(foreach m,$(MODULES),$(wildcard apps/$(m)/*.cpp))
SRCS := base/crt.S base/task.S base/ztalib.c base/newlib.c \
        $(TEST_SOURCES) $(TEST_EXTRA) $(sort $(TEST_LIBS)) $(addsuffix .c,$(TEST_KERNELS))
MAIN := tests/runner.cpp
CFLAGS += -DTEST_KERNEL $(addprefix -D,$(TEST_KERNEL_FLAGS)) -I. -I"$(OBJDIR)" \
          -ffunction-sections -fdata-sections
LDFLAGS += -Wl,--gc-sections,--no-relax
REF_SRCS := base/graph.cpp base/tensor.cpp base/util.c $(wildcard apps/*/reference/*.c apps/*/reference/*.cpp)
REF_OBJS := $(addprefix $(OBJDIR)/,$(addsuffix .o,$(basename $(REF_SRCS))))
REF_LIB := $(OBJDIR)/libzta_ref.a
LINK_START := -Wl,--start-group $(REF_LIB)
LINK_END := -Wl,--end-group

# Rebuild the dispatch list if a module is added to or removed from TEST_KERNEL=all.
TEST_MANIFEST := $(OBJDIR)/test_modules.h
.PHONY: check-test-modules
$(TEST_MANIFEST): check-test-modules | $(OBJDIR)
	@printf '%s\n' '#define TEST_MODULES(X) $(foreach m,$(SELECTED),X($(m)))' \
	    '// $(TEST_FILES) $(TEST_SOURCES) $(TEST_EXTRA) $(TEST_KERNELS) $(TEST_LIBS) $(REF_SRCS)' > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv -f $@.tmp $@
-include $(OBJDIR)/tests/runner.d
$(OBJDIR)/base/newlib.o: $(OBJDIR)/test_files.h
$(OBJDIR)/test_files.h: tests/embed.py $(TEST_LISTS) $(addprefix fs/,$(TEST_FILES)) $(TEST_MANIFEST) | $(OBJDIR)
	python3 tests/embed.py "$@" $(TEST_FILES)
$(REF_LIB): $(REF_OBJS) $(TEST_MANIFEST)
	rm -f $@
	$(RISCV_AR) rcs $@ $(REF_OBJS)
$(REF_OBJS): makefile tests/standalone.mk $(TEST_MANIFEST)
-include $(REF_OBJS:.o=.d)
