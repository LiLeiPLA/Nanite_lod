add_library(nanite-mesh-simplify STATIC
    bit_array.cpp
    hash_table.cpp
    heap.cpp
    mesh_simplify.cpp
)

target_include_directories(nanite-mesh-simplify PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nanite-mesh-simplify PUBLIC nanite-mesh)
target_compile_features(nanite-mesh-simplify PUBLIC cxx_std_20)
