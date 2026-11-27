#pragma once
#include <vulkan/vulkan.h>
#include "../../vk/vk.h"
#include "../../vk_win/window.h"

class ImGuiLayer {
public:
    void init(vk_win::Window& window, u32 swapchain_image_count,
              vk::Format color_format, vk::Format depth_format);
    void new_frame();
    void render(vk::CommandBuffer& cmd, u64 swapchain_image_view,
                u32 width, u32 height);
    void cleanup();

private:
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkFormat color_format_ = VK_FORMAT_UNDEFINED;
    GLFWwindow* glfw_window_ = nullptr;
};
