# Shader compilation function
function(add_shader TARGET_NAME SRC_FILE DST_FILE)
    get_filename_component(SHADER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/shader/${SRC_FILE}" ABSOLUTE)
    get_filename_component(SHADER_DST "${CMAKE_CURRENT_BINARY_DIR}/shader/${DST_FILE}" ABSOLUTE)
    add_custom_command(
        OUTPUT ${SHADER_DST}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shader"
        COMMAND ${GLSLANG_VALIDATOR} -V -o ${SHADER_DST} ${SHADER_SRC}
        DEPENDS ${SHADER_SRC}
        COMMENT "Compiling ${SRC_FILE} -> ${DST_FILE}"
    )
    list(APPEND ALL_SPV_FILES ${SHADER_DST})
    set(ALL_SPV_FILES ${ALL_SPV_FILES} PARENT_SCOPE)
endfunction()

# Debug viewer shaders
add_shader(debug_vert debug_viewer.vert debug_viewer_vert.spv)
add_shader(debug_frag debug_viewer.frag debug_viewer_frag.spv)

# LOD viewer shaders
add_shader(lod_vert lod_viewer.vert lod_viewer_vert.spv)
add_shader(lod_frag lod_viewer.frag lod_viewer_frag.spv)
add_shader(lod_culling lod_culling.comp lod_culling_comp.spv)

# Main viewer shaders
add_shader(main_vert main_viewer.vert main_viewer_vert.spv)
add_shader(main_frag main_viewer.frag main_viewer_frag.spv)
add_shader(main_culling main_culling.comp main_culling_comp.spv)
add_shader(main_fullscreen main_fullscreen.vert main_fullscreen_vert.spv)
add_shader(main_hzb main_hzb.frag main_hzb_frag.spv)

# Create a target that depends on all shaders
add_custom_target(nanite-shaders ALL DEPENDS ${ALL_SPV_FILES})

add_executable(nanite-unified-viewer
    main.cpp
    viewer_app.cpp
    imgui_layer.cpp
    file_dialog.cpp
    debug_viewer_mode.cpp
    lod_viewer_mode.cpp
    main_viewer_mode.cpp
    ../../util/texture_loader.cpp
)

# Ensure shaders are compiled before the executable
add_dependencies(nanite-unified-viewer nanite-shaders)

target_include_directories(nanite-unified-viewer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(nanite-unified-viewer PRIVATE
    nanite-vk
    nanite-vk-win
    nanite-mesh
    nanite-mesh-simplify
    nanite-virtual-mesh
    fmt::fmt
    imgui::imgui
    comdlg32
)

target_compile_features(nanite-unified-viewer PRIVATE cxx_std_20)
target_compile_definitions(nanite-unified-viewer PRIVATE
    NOMINMAX
    _SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING
    IDXTYPEWIDTH=32
    REALTYPEWIDTH=32
)

# Copy assets directory to build output
add_custom_command(TARGET nanite-unified-viewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/../asset"
    "$<TARGET_FILE_DIR:nanite-unified-viewer>/program/asset"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_BINARY_DIR}/shader"
    "$<TARGET_FILE_DIR:nanite-unified-viewer>/shader"
)
