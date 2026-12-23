cmake_minimum_required(VERSION 3.24)

# ST Shell — shared foundation for ST audio plugins.
#
# Consumers add this directory (add_subdirectory or FetchContent) and then call
# st_add_plugin(...) from their own CMakeLists.txt. See README.md.

project(STShell VERSION 0.1.0 LANGUAGES C CXX)

set(ST_SHELL_ROOT "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL "")

# Windows: link the C++ runtime into each plug-in, so users don't have to install the Visual C++ redistributable.
# A cache variable, because the plug-in's own targets are created in the parent scope. Override on the command line.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "MSVC runtime (static)")
endif()

# Linux: the same idea. Link st::st_portable into everything that ships (st_add_plugin does): the C++ runtime comes from
# inside the binary, the libraries in it don't show up as symbols of the plug-in, and a missing symbol fails the build
# instead of the user's DAW. The C library and the desktop's own libraries (freetype, fontconfig, ALSA) stay outside.
add_library(st_portable INTERFACE)
add_library(st::st_portable ALIAS st_portable)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(st_portable INTERFACE -static-libstdc++ -static-libgcc "LINKER:--exclude-libs,ALL" "LINKER:-z,defs")
endif()

# ---------------------------------------------------------------------------
# JUCE
# ---------------------------------------------------------------------------
set(ST_JUCE_VERSION "9.0.5" CACHE STRING "JUCE git tag used when fetching")
set(ST_JUCE_DIR "" CACHE PATH "Path to an existing JUCE checkout (optional)")

if(NOT TARGET juce::juce_core)
    if(ST_JUCE_DIR STREQUAL "" AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../.st-deps/JUCE-${ST_JUCE_VERSION}/CMakeLists.txt")
        set(ST_JUCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../.st-deps/JUCE-${ST_JUCE_VERSION}")
    endif()

    if(NOT ST_JUCE_DIR STREQUAL "")
        message(STATUS "ST Shell: using JUCE at ${ST_JUCE_DIR}")
        add_subdirectory("${ST_JUCE_DIR}" "${CMAKE_BINARY_DIR}/_deps/juce-build" EXCLUDE_FROM_ALL)
    else()
        message(STATUS "ST Shell: fetching JUCE ${ST_JUCE_VERSION}")
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG        ${ST_JUCE_VERSION}
            GIT_SHALLOW    TRUE)
        FetchContent_MakeAvailable(juce)
    endif()
endif()

# ---------------------------------------------------------------------------
# Shell module + shared binary resources (fonts)
# ---------------------------------------------------------------------------
juce_add_module("${CMAKE_CURRENT_LIST_DIR}/modules/st_shell" ALIAS_NAMESPACE st)

if(MSVC)
    target_compile_options(st_shell INTERFACE /utf-8)   # sources are UTF-8 without a BOM
endif()

if(NOT TARGET st_shell_resources)
    juce_add_binary_data(st_shell_resources
        HEADER_NAME   STShellBinary.h
        NAMESPACE     STShellBinary
        SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/resources/fonts/Inter-Regular.ttf"
            "${CMAKE_CURRENT_LIST_DIR}/resources/fonts/Inter-Medium.ttf"
            "${CMAKE_CURRENT_LIST_DIR}/resources/fonts/Inter-SemiBold.ttf"
            "${CMAKE_CURRENT_LIST_DIR}/resources/fonts/Inter-Bold.ttf")
    set_target_properties(st_shell_resources PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/cmake/STShell.cmake")

option(ST_SHELL_BUILD_TESTS "Build ST Shell unit tests" OFF)
if(ST_SHELL_BUILD_TESTS)
    add_subdirectory(tests)
endif()
