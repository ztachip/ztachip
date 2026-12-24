# The shared Makefile supplies CASE, CASE_MK, OUT, TREE and TEST_ELF.
# Keep all generated files private. Bison rewrites Parser.tab.h.
SW := ../../SW
HEADERS := $(wildcard $(SW)/base/*.h)
COMPILER := $(filter-out %/Parser.tab.h,$(wildcard $(SW)/compiler/*.cpp $(SW)/compiler/*.h)) \
            $(addprefix $(SW)/compiler/,Makefile Lexer.l Parser.y)
REFERENCE := $(SW)/apps/resize/reference/resize_ref.c $(SW)/apps/resize/reference/resize_ref.h \
             $(SW)/apps/resize/kernels/resize.h $(SW)/base/zta.h $(SW)/base/config.h
SOURCES := $(HEADERS) $(addprefix $(SW)/,base/ztalib.c base/crt.S base/task.S src/soc.h \
           hal/hal.h hal/riscv/runtime.h hal/verilator/hal.c hal/no_board_io.c \
           makefile makefile.kernels linker.ld apps/main/kernels/main.m apps/main/kernels/main.p \
           apps/resize/kernels/resize.m apps/resize/kernels/resize.p apps/resize/kernels/resize.h)

$(OUT)/fixture: $(CASE)/fixture.cpp $(REFERENCE) $(CASE_MK)
	mkdir -p $(OUT)
	$(CXX) -std=c++17 -O2 -Wall -I$(SW) $< -o $@

$(TREE)/compiler/compiler: $(COMPILER) $(HEADERS) $(CASE_MK)
	rm -rf $(TREE)/compiler
	mkdir -p $(TREE)/compiler $(TREE)/base
	cp $(COMPILER) $(TREE)/compiler/
	cp $(HEADERS) $(TREE)/base/
	$(MAKE) -C $(TREE)/compiler Parser.tab.c
	$(MAKE) -C $(TREE)/compiler -j$(JOBS) all

# Rebuild the pair if either generated file was removed, even with GNU Make 4.2.
ifeq ($(wildcard $(OUT)/expected.bin),)
.PHONY: regenerate-fixture
$(TREE)/resize_data.h: regenerate-fixture
endif
$(TREE)/resize_data.h: $(OUT)/fixture
	mkdir -p $(TREE)
	cd $(OUT) && ./fixture > SW/resize_data.tmp && mv SW/resize_data.tmp SW/resize_data.h

# Disable linker relaxation for this small ELF. The reset jump in crt.S must
# remain absolute because gp is initialized only after reaching crtInit.
$(TEST_ELF): $(CASE)/test.cpp $(TREE)/resize_data.h $(TREE)/compiler/compiler $(SOURCES) $(CASE_MK)
	rm -rf $(TREE)/apps $(TREE)/build
	cd $(SW) && cp --parents $(patsubst $(SW)/%,%,$(SOURCES)) $(abspath $(TREE))/
	cp $< $(TREE)/test.cpp
	$(MAKE) -C $(TREE) -j$(JOBS) DEBUG=yes UNIT_TEST=yes LLM_TEST=no HAL=verilator OBJDIR=build MAIN=test.cpp \
	    PROBE_SRCS="base/ztalib.c base/crt.S base/task.S apps/main/kernels/main.m.c apps/resize/kernels/resize.m.c" \
	    build/$(KERNEL).elf
