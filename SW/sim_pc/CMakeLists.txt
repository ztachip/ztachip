cmake_minimum_required(VERSION 3.21)
project(ztachip_sim_pc LANGUAGES C CXX)

# Prefer an installed SDL2 (e.g. libsdl2-dev). A fresh Visual Studio setup
# can also build a pinned, static SDL2 without adding a DLL to PATH.
find_package(SDL2 2.0.18 CONFIG QUIET)
if(NOT TARGET SDL2::SDL2 AND NOT TARGET SDL2::SDL2-static)
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(SDL2
        URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-2.30.12.tar.gz
        URL_HASH SHA256=560da2e54dd8af933e35bd08fb1b6cf80d4f6938c67710fecf13b7e9bdd6c47e)
    FetchContent_MakeAvailable(SDL2)
endif()

get_filename_component(SW "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(APPS "${SW}/apps")
if(NOT ZTA_MICROPY_LIB)
    set(ZTA_MAIN "${SW}/src/main.cpp" CACHE FILEPATH "Bare-metal application entry point")
    get_filename_component(ZTA_MAIN "${ZTA_MAIN}" ABSOLUTE)
    if(NOT EXISTS "${ZTA_MAIN}")
        message(FATAL_ERROR "Application entry point does not exist: ${ZTA_MAIN}")
    endif()
endif()
option(ZTA_HAL_TESTS "Build the headless HAL and SDL device checks" OFF)
if(ZTA_HAL_TESTS)
    enable_testing()
endif()
add_subdirectory(base)

# The application entry point, graph nodes, tensor math and SSD interpreter
# are the same sources used by the board. Only the kernel dispatch changes.
set_source_files_properties("${APPS}/llm/reference/llm_ref.c" PROPERTIES LANGUAGE CXX)
add_executable(sim_pc
    ../apps/gdi/gdi.cpp
    ../apps/equalize/equalize.cpp
    ../apps/yolo/yolo.cpp
    ../apps/yolo/attention.cpp
    ../apps/yolo/reference/yolo_ref.cpp
    ../apps/nn/nn.cpp
    ../apps/nn/nn_add.cpp
    ../apps/nn/nn_concat.cpp
    ../apps/nn/nn_conv2d.cpp
    ../apps/nn/nn_logistic.cpp
    ../apps/nn/nn_objdect.cpp
    ../apps/nn/nn_poolavg.cpp
    ../apps/nn/nn_reshape.cpp
    ../apps/nn/nn_util.cpp
    ../apps/nn/tf.cpp
    ../apps/nn/tf_util.cpp
    ../apps/nn/reference/nn_ref.c
    ../apps/equalize/reference/equalize_ref.c
    ../apps/llm/llm.cpp
    ../apps/llm/vision_encoder.cpp
    ../apps/llm/tokenizer.cpp
    ../apps/llm/reference/llm_ref.c)
foreach(node canny color gaussian harris of resize)
    target_sources(sim_pc PRIVATE "${APPS}/${node}/${node}.cpp"
        "${APPS}/${node}/reference/${node}_ref.c")
endforeach()
target_include_directories(sim_pc PRIVATE "${APPS}/nn/flatbuffer" "${SW}/src")
if(ZTA_MICROPY_LIB)
    # The port archive provides main() and the native zta module.
    target_sources(sim_pc PRIVATE "${SW}/src/mpy.cpp")
    target_link_libraries(sim_pc PRIVATE "${ZTA_MICROPY_LIB}")
    target_compile_definitions(zta_sim_pc PRIVATE ZTA_PC_REPL)
else()
    target_sources(sim_pc PRIVATE "${ZTA_MAIN}" "${SW}/src/vision_ai.cpp")
    if(ZTA_MAIN STREQUAL "${SW}/src/main.cpp")
        # The host CRT already owns __dso_handle.
        set_property(SOURCE "${ZTA_MAIN}" APPEND PROPERTY COMPILE_DEFINITIONS
            __dso_handle=zta_unused_board_dso_handle)
    endif()
endif()
if(ZTA_MICROPY_LIB OR ZTA_MAIN STREQUAL "${SW}/src/main.cpp")
    target_compile_definitions(zta_sim_pc PRIVATE
        ZTA_DEMO_FS="${SW}/fs" ZTA_CAMERA_DIR="${SW}/sim_pc"
        ZTA_MODEL_DIR="${APPS}/llm/models/generated_pc")
endif()
target_link_libraries(sim_pc PRIVATE zta_sim_pc)
target_compile_definitions(sim_pc PRIVATE SIM_PC_FS_DIR="${SW}/fs")
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT sim_pc)
set_target_properties(sim_pc PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

# Headless detector test. Use the same runtime and CPU kernels as sim_pc.
add_executable(yolo_check EXCLUDE_FROM_ALL
    ../apps/yolo/models/pc.cpp ../apps/yolo/yolo.cpp ../apps/yolo/attention.cpp
    ../apps/llm/reference/llm_ref.c
    ../apps/yolo/reference/yolo_ref.cpp ../apps/resize/resize.cpp
    ../apps/resize/reference/resize_ref.c)
target_include_directories(yolo_check PRIVATE "${SW}/src")
target_link_libraries(yolo_check PRIVATE zta_sim_pc)
target_sources(zta_sim_pc PRIVATE "${SW}/base/zuf.cpp")
