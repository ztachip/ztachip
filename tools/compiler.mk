# Bison regenerates a tracked header. Keep its work in a private host build.
HOST := $(ZTA_SW)/build/host
COMPILER := $(HOST)/compiler/compiler
HOST_SRCS := $(filter-out %/Parser.tab.h,$(wildcard $(ZTA_SW)/compiler/*.cpp $(ZTA_SW)/compiler/*.h)) \
             $(addprefix $(ZTA_SW)/compiler/,Makefile Lexer.l Parser.y)
HEADERS := $(wildcard $(ZTA_SW)/base/*.h)
$(COMPILER): $(HOST_SRCS) $(HEADERS)
	mkdir -p $(HOST)/compiler $(HOST)/base
	cp $(HOST_SRCS) $(HOST)/compiler/
	cp $(HEADERS) $(HOST)/base/
	$(MAKE) -C $(HOST)/compiler Parser.tab.c
	$(MAKE) -C $(HOST)/compiler -j$(JOBS) all

