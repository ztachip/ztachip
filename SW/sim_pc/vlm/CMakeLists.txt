cmake_minimum_required(VERSION 3.21)
project(ztachip_vlm LANGUAGES CXX)

# Build the platform services once. Linking zta_sim_pc supplies the SW
# include directory, C++17, ZTA_SIM and the host compiler settings.
add_subdirectory(../base "${CMAKE_CURRENT_BINARY_DIR}/sim_pc_base")

# Compile the shared inference sources directly. The kernel API selects
# llm_sim.h, and llm_ref.c supplies the CPU implementations. Compile the
# C source as C++ for the inline numeric helpers in base/util.h.
get_filename_component(LLM "${CMAKE_CURRENT_SOURCE_DIR}/../../apps/llm" ABSOLUTE)
set_source_files_properties("${LLM}/reference/llm_ref.c" PROPERTIES LANGUAGE CXX)
add_executable(vlm
    main.cpp photo.cpp photo.h
    ../kernels/llm_sim.h
    "${LLM}/llm.cpp"
    "${LLM}/vision_encoder.cpp"
    "${LLM}/tokenizer.cpp"
    "${LLM}/gguf/zuf.cpp"
    "${LLM}/reference/llm_ref.c")
target_link_libraries(vlm PRIVATE zta_sim_pc)

# Use the same relative model and BMP paths as the VS Code launch profiles.
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT vlm)
set_target_properties(vlm PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
