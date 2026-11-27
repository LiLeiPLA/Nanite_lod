add_library(nanite-vk STATIC
    vk_context.cpp
    commit.cpp
    buffer/buffer.cpp
    command_buffer/command_buffer.cpp
    command_buffer/command_buffer_allocator.cpp
    command_buffer/commands/barrier.cpp
    command_buffer/commands/bind_push.cpp
    command_buffer/commands/drawcall.cpp
    command_buffer/commands/render_pass.cpp
    command_buffer/commands/set_state.cpp
    image/image.cpp
    image/swapchain.cpp
    memory_allocator.cpp
    pipeline/graphics.cpp
    pipeline/compute.cpp
    query_pool.cpp
    sampler.cpp
    shader.cpp
    descriptor_bindings.cpp
)

target_include_directories(nanite-vk PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nanite-vk PUBLIC Vulkan::Vulkan nanite-rlib nanite-util)
target_compile_features(nanite-vk PUBLIC cxx_std_20)
target_compile_definitions(nanite-vk PRIVATE NOMINMAX)
