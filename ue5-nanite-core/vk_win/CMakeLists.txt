add_library(nanite-vk-win STATIC
    window.cpp
)

target_include_directories(nanite-vk-win PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nanite-vk-win PUBLIC glfw nanite-vk nanite-util)
target_compile_features(nanite-vk-win PUBLIC cxx_std_20)
