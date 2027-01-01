# The detector reuses the three LLM attention kernels. Keep the standalone
# module independent of LLM model files and avoid adding llm.m twice in all.
ifeq ($(filter llm,$(MODULES)),)
TEST_EXTRA += apps/llm/kernels/llm.m.c
endif
ifeq ($(filter color,$(MODULES)),)
TEST_EXTRA += apps/color/kernels/color.m.c
endif
# Only the optional whole-graph replay also builds the camera nodes.
ifneq ($(findstring -DZTA_CNN_REPLAY,$(EXTRA_CFLAGS)),)
TEST_EXTRA += apps/color/color.cpp apps/resize/resize.cpp apps/resize/kernels/resize.m.c
endif
