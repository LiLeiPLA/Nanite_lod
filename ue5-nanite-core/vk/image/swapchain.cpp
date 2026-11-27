#include "swapchain.h"
#include <vulkan/vulkan.h>
#include "../vk_context.h"
#include <stdexcept>
#include <string>
#include <fstream>

namespace vk{

void acquire_next_image(Option<Semaphore> semaphore,Option<Fence> fence,u32& image_idx){
    auto result = vkAcquireNextImageKHR(
        (VkDevice)device(),
        (VkSwapchainKHR)swapchain(),
        (u64)(-1),
        semaphore.is_some()?(VkSemaphore)semaphore.unwrap().handle:nullptr,
        fence.is_some()?(VkFence)fence.unwrap().handle:nullptr,
        &image_idx);
    std::ofstream("vk_render.log", std::ios::app) << "acquire result=" << result << " image=" << image_idx << "\n";
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        throw std::runtime_error("vkAcquireNextImageKHR failed with VkResult " + std::to_string(result));
    }
}

}
