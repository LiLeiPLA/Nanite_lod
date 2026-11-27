add_library(nanite-virtual-mesh STATIC
    bounds.cpp
    bvh.cpp
    cluster.cpp
    partitioner.cpp
    virtual_mesh.cpp
)

target_include_directories(nanite-virtual-mesh PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nanite-virtual-mesh PUBLIC metis nanite-mesh-simplify fmt::fmt)
target_compile_features(nanite-virtual-mesh PUBLIC cxx_std_20)
