add_executable(le_render render.cpp)
target_link_libraries(le_render PRIVATE le_dsp)
target_compile_options(le_render PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -O2>)

add_executable(le_probe probe.cpp)
target_link_libraries(le_probe PRIVATE le_dsp)
target_compile_options(le_probe PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -O2>)
