# The compact two-pass fixture is also checked independently by GDB.
$(OBJDIR)/apps/resize/test/small.o: $(OBJDIR)/resize_data.h
$(OBJDIR)/resize_fixture: apps/resize/test/host/fixture.cpp apps/resize/reference/resize_ref.c \
    apps/resize/reference/resize_ref.h apps/resize/kernels/resize.h base/zta.h base/config.h | $(OBJDIR)
	g++ -O2 -std=c++17 -I. "$<" -o "$@"
ifeq ($(wildcard $(OBJDIR)/expected.bin),)
.PHONY: rebuild-resize-fixture
$(OBJDIR)/resize_data.h: rebuild-resize-fixture
endif
$(OBJDIR)/resize_data.h: $(OBJDIR)/resize_fixture
	cd "$(OBJDIR)" && ./resize_fixture > resize_data.tmp && mv resize_data.tmp resize_data.h
