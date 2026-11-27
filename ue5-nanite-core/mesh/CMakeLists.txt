add_library(nanite-mesh STATIC
    mesh.cpp
)

target_include_directories(nanite-mesh PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nanite-mesh PUBLIC assimp::assimp nanite-util)
target_compile_features(nanite-mesh PUBLIC cxx_std_20)
target_compile_definitions(nanite-mesh PRIVATE NOMINMAX)
