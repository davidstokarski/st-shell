# PluginBench: runs any ST plug-in on the same made-up music and writes what comes out, how long it took and the latency.
# Two builds of a plug-in (before / after an optimisation) are then compared with compare.py. See README.md here.
#   cmake -S tools/bench -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release -DPLUGIN_DIR=<plug-in repo> -DPLUGIN_TARGET=STComp
cmake_minimum_required(VERSION 3.24)
project(PluginBench VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
set(CMAKE_OSX_ARCHITECTURES "${CMAKE_HOST_SYSTEM_PROCESSOR}" CACHE STRING "")
set(PLUGIN_DIR "" CACHE PATH "The plug-in's repository")
set(PLUGIN_TARGET "" CACHE STRING "Its CMake target, e.g. STEQ")
set(ST_SHELL_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." CACHE PATH "The st-shell to build it with")
set(ST_COPY_AFTER_BUILD OFF CACHE BOOL "" FORCE)      # never installs anything
set(ST_BUILD_STANDALONE OFF CACHE BOOL "" FORCE)

add_subdirectory("${PLUGIN_DIR}" plugin)

juce_add_console_app(PluginBench PRODUCT_NAME "PluginBench")
target_sources(PluginBench PRIVATE PluginBench.cpp)
target_compile_features(PluginBench PRIVATE cxx_std_20)
target_link_libraries(PluginBench PRIVATE ${PLUGIN_TARGET})
target_include_directories(PluginBench PRIVATE $<TARGET_PROPERTY:${PLUGIN_TARGET},INCLUDE_DIRECTORIES>)
target_compile_definitions(PluginBench PRIVATE $<TARGET_PROPERTY:${PLUGIN_TARGET},COMPILE_DEFINITIONS> $<TARGET_PROPERTY:${PLUGIN_TARGET},INTERFACE_COMPILE_DEFINITIONS>)
if(APPLE)
    target_link_libraries(PluginBench PRIVATE "-framework CoreFoundation")
endif()
