cmake_minimum_required(VERSION 3.22)
project(LittleElephant VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(LE_BUILD_TESTS  "Build the offline DSP test harness (Catch2)" ON)
option(LE_BUILD_TOOLS  "Build the command-line renderer"             ON)
option(LE_BUILD_PLUGIN "Build the JUCE VST3/AU/Standalone plugin"    ON)

# The DSP core: a plain C++20 static library that knows nothing about JUCE,
# hosts or UIs. Everything audible lives here and is testable offline.
add_subdirectory(dsp)

if(LE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(LE_BUILD_TOOLS)
  add_subdirectory(tools)
endif()

if(LE_BUILD_PLUGIN)
  add_subdirectory(plugin)
endif()
