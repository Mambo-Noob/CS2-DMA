cmake_minimum_required(VERSION 3.20)
project(cs2ext)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_definitions(
        -DNOMINMAX
        -DIMGUI_DISABLE_DEMO_WINDOWS
        -DIMGUI_DISABLE_DEBUG_TOOLS
)

include(FetchContent)

FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.90.4
)

FetchContent_Declare(
        json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.11.3
)

FetchContent_MakeAvailable(imgui json)

add_library(imgui_lib
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)

target_include_directories(imgui_lib PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
)

# ── metics DMA library (vmm/leechcore loaded at runtime via LoadLibraryA) ──
set(DMA_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../DMALibrary-Master/DMALibrary)

add_library(dma_lib STATIC
        ${DMA_ROOT}/pch.cpp
        ${DMA_ROOT}/Memory/Memory.cpp
        ${DMA_ROOT}/Memory/InputManager.cpp
        ${DMA_ROOT}/Memory/Registry.cpp
        ${DMA_ROOT}/Memory/Shellcode.cpp
)

target_include_directories(dma_lib PUBLIC
        ${DMA_ROOT}
        ${DMA_ROOT}/libs
)

target_compile_definitions(dma_lib PUBLIC
        WIN32_LEAN_AND_MEAN
        NOMINMAX
)

if (MSVC)
    target_compile_options(dma_lib PRIVATE /EHsc /W3)
endif()

# ── makcu hardware mouse library ──────────────────────────────────────────
set(MAKCU_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../makcu-cpp-main/makcu-cpp)

add_library(makcu_lib STATIC
        ${MAKCU_ROOT}/src/makcu.cpp
        ${MAKCU_ROOT}/src/serialport.cpp
)

target_include_directories(makcu_lib PUBLIC
        ${MAKCU_ROOT}/include
)

if (MSVC)
    target_compile_options(makcu_lib PRIVATE /EHsc /W3)
endif()

# ── Main executable ────────────────────────────────────────────────────────
add_executable(${PROJECT_NAME} main.cpp)

target_link_libraries(${PROJECT_NAME}
        imgui_lib
        nlohmann_json::nlohmann_json
        dma_lib
        makcu_lib
        d3d11
        d3dcompiler
        dwmapi
        windowscodecs
        ole32
        dxgi
        dcomp
)

# Compiler specific flags
if (MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE
            /EHsc
            /Ob2
            /Oi
            /GL
            /GS-
            /Gy
            /Gw
    )
else()
    target_compile_options(${PROJECT_NAME} PRIVATE
            -Os
            -ffunction-sections
            -fdata-sections
    )

    target_link_options(${PROJECT_NAME} PRIVATE
            -static-libgcc
            -static-libstdc++
            -static
            -Wl,--gc-sections
            -s
    )
endif()

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/icons $<TARGET_FILE_DIR:${PROJECT_NAME}>/icons
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/grenades.json $<TARGET_FILE_DIR:${PROJECT_NAME}>/grenades.json
)
