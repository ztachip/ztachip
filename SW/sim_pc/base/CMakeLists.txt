# Reusable PC runtime. Applications supply their own graph nodes and kernels.
# The same ZTA_SIM setting must reach the runtime and all of its consumers.
get_filename_component(SW "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set_source_files_properties("${SW}/base/util.c" PROPERTIES LANGUAGE CXX)
add_library(zta_sim_pc STATIC
    sim_pc.cpp sim_pc.h
    "${SW}/base/graph.cpp"
    "${SW}/base/tensor.cpp"
    "${SW}/base/util.c")
target_include_directories(zta_sim_pc PUBLIC "${SW}")
target_compile_features(zta_sim_pc PUBLIC cxx_std_17)
target_compile_definitions(zta_sim_pc PUBLIC ZTA_SIM=1)

# Shared numeric helpers in base/util.h run in both the runtime and the
# application. Compile all callers with the same floating-point settings.
if(MSVC)
    target_compile_options(zta_sim_pc PUBLIC /utf-8 /EHsc)
    target_compile_definitions(zta_sim_pc PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    # BF16 conversions access float storage through uint16_t pointers.
    target_compile_options(zta_sim_pc PUBLIC -fno-strict-aliasing -ffp-contract=off)
endif()
