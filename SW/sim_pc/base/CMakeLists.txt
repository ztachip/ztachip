# Host devices, synchronous job queues and shared graph support. Compile the
# common SPU builder from ztalib.c so lookup tables match the hardware build.
set_source_files_properties("${SW}/base/util.c" PROPERTIES LANGUAGE CXX)
add_library(zta_sim_pc STATIC
    sim_pc.c sim_pc.h
    "${SW}/base/graph.cpp"
    "${SW}/base/tensor.cpp"
    "${SW}/base/util.c"
    "${SW}/base/ztalib.c")
target_include_directories(zta_sim_pc PUBLIC "${SW}")
target_compile_features(zta_sim_pc PUBLIC cxx_std_17 c_std_11)
target_compile_definitions(zta_sim_pc PUBLIC ZTA_SIM=1)
if(TARGET SDL2::SDL2-static AND (WIN32 OR NOT TARGET SDL2::SDL2))
    target_link_libraries(zta_sim_pc PRIVATE SDL2::SDL2-static)
else()
    target_link_libraries(zta_sim_pc PRIVATE SDL2::SDL2)
endif()

if(MSVC)
    target_compile_options(zta_sim_pc PUBLIC /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
    target_compile_definitions(zta_sim_pc PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    # BF16 conversions access float storage through uint16_t pointers.
    target_compile_options(zta_sim_pc PUBLIC -fno-strict-aliasing -ffp-contract=off)
endif()
