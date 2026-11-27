add_library(nanite-util INTERFACE)
target_include_directories(nanite-util INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(nanite-util INTERFACE cxx_std_20)
