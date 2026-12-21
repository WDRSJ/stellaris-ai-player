cmake_minimum_required(VERSION 3.20)
project(StellarisAiPlayer VERSION 1.0.0 LANGUAGES C CXX)

if(NOT WIN32 OR NOT MSVC OR NOT (CMAKE_SIZEOF_VOID_P EQUAL 8))
    message(FATAL_ERROR "Stellaris AI Player requires the Visual Studio 2022 x64 MSVC toolchain")
endif()
if(MSVC_VERSION LESS 1930)
    message(FATAL_ERROR "Use the MSVC toolset from Visual Studio 2022 or newer")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Pinned files are vendored so the native build can run without network access.
set(MINHOOK_DIR "${PROJECT_SOURCE_DIR}/third_party/minhook")
add_library(minhook STATIC
    "${MINHOOK_DIR}/src/buffer.c"
    "${MINHOOK_DIR}/src/hook.c"
    "${MINHOOK_DIR}/src/trampoline.c"
    "${MINHOOK_DIR}/src/hde/hde64.c"
)
target_include_directories(minhook PUBLIC "${MINHOOK_DIR}/include")

add_subdirectory(bridge)
