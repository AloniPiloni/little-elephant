include(FetchContent)
FetchContent_Declare(Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG        v3.7.1
  GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Catch2)

add_executable(le_tests
  test_polyblep.cpp
  test_halfband.cpp
  test_oscillator.cpp
  test_voice.cpp
  test_modsources.cpp
  test_regressions.cpp)
target_link_libraries(le_tests PRIVATE le_dsp Catch2::Catch2WithMain)
target_compile_options(le_tests PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -O2>)

list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(le_tests)

# Parity harness: Electron worklet (Node) vs the port, numerically. Needs
# node, python3, numpy and scipy; skipped when they are missing.
find_program(LE_NODE node)
find_program(LE_PYTHON3 python3)
if(LE_NODE AND LE_PYTHON3 AND LE_BUILD_TOOLS)
  add_test(NAME parity_vs_elephant
           COMMAND ${LE_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/parity/compare.py --render $<TARGET_FILE:le_render> --probe $<TARGET_FILE:le_probe>)
  set_tests_properties(parity_vs_elephant PROPERTIES TIMEOUT 1200)
endif()

# The panel draws the envelope and the filter response itself (in JavaScript).
# This checks those drawings against the engine, so the pictures cannot drift from the sound.
if(LE_NODE AND LE_BUILD_TOOLS)
  add_test(NAME panel_curves_vs_engine
           COMMAND ${LE_NODE} ${CMAKE_SOURCE_DIR}/tools/ui/check_curves.js ${CMAKE_SOURCE_DIR}/plugin/ui/index.html $<TARGET_FILE:le_probe>)
endif()
