add_library(le_dsp INTERFACE)
target_include_directories(le_dsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(le_dsp INTERFACE cxx_std_20)

# The library is header-only on purpose: every module is a class with
# prepare()/reset()/process(), no allocation after prepare(), no locks,
# no dependency outside the C++ standard library.
