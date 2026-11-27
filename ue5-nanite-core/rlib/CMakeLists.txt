add_library(nanite-rlib INTERFACE)
target_include_directories(nanite-rlib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(nanite-rlib INTERFACE cxx_std_20)
