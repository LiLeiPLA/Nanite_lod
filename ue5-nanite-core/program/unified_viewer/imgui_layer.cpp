#include "imgui_layer.h"
#include "../../vk/vk_context.h"
#include "../../vk/vk_check.h"
#include "../../vk/commit.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

static void check_vk_result(VkResult err) {
    if (err != VK_SUCCESS) {
        fprintf(stderr, "ImGui Vulkan error: %d\n", err);
    }
}

void ImGuiLayer::init(vk_win::Window& window, u32 swapchain_image_count,
                      vk::Format color_format, vk::Format depth_format) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();

    // Pass false: don't install GLFW callbacks. GLFW_CURSOR_DISABLED reports
    // virtual cursor positions that would crash ImGui's mouse button callback.
    // ImGui_ImplGlfw_NewFrame() polls glfwGetCursorPos/glfwGetMouseButton directly.
    ImGui_ImplGlfw_InitForVulkan((GLFWwindow*)window.handle, false);
    glfw_window_ = (GLFWwindow*)window.handle;

    // Create descriptor pool for ImGui
    VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 }
    };
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 1000 * IM_ARRAYSIZE(pool_sizes);
    pool_info.poolSizeCount = (u32)IM_ARRAYSIZE(pool_sizes);
    pool_info.pPoolSizes = pool_sizes;
    vkCreateDescriptorPool((VkDevice)vk::device(), &pool_info, nullptr, &descriptor_pool_);

    VkPipelineRenderingCreateInfoKHR pipeline_rendering{};
    pipeline_rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
    color_format_ = VkFormat(color_format);
    VkFormat fmt = VkFormat(color_format);
    pipeline_rendering.colorAttachmentCount = 1;
    pipeline_rendering.pColorAttachmentFormats = &fmt;

    ImGui_ImplVulkan_InitInfo init_info{};
    init_info.Instance = (VkInstance)vk::instance();
    init_info.PhysicalDevice = (VkPhysicalDevice)vk::physical_device();
    init_info.Device = (VkDevice)vk::device();
    init_info.QueueFamily = vk::queue_family();
    init_info.Queue = (VkQueue)vk::queue();
    init_info.PipelineCache = VK_NULL_HANDLE;
    init_info.DescriptorPool = descriptor_pool_;
    init_info.Subpass = 0;
    init_info.MinImageCount = swapchain_image_count;
    init_info.ImageCount = swapchain_image_count;
    init_info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    init_info.Allocator = nullptr;
    init_info.CheckVkResultFn = check_vk_result;
    init_info.UseDynamicRendering = true;
    init_info.PipelineRenderingCreateInfo = pipeline_rendering;
    init_info.MinAllocationSize = 1024 * 1024;

    ImGui_ImplVulkan_Init(&init_info);

    ImGui_ImplVulkan_CreateFontsTexture();
}

void ImGuiLayer::new_frame() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();

    // ImGui_ImplGlfw_NewFrame() polls mouse position+buttons from GLFW.
    // With GLFW_CURSOR_DISABLED, position is virtual but button state is correct.
    // Without GLFW callbacks, we must feed button transitions manually so
    // quick clicks between frames aren't missed.
    if (glfw_window_) {
        ImGuiIO& io = ImGui::GetIO();
        static bool prev[5] = {};
        for (int i = 0; i < 5; i++) {
            bool down = glfwGetMouseButton(glfw_window_, i) == GLFW_PRESS;
            if (down != prev[i]) {
                io.AddMouseButtonEvent(i, down);
                prev[i] = down;
            }
        }
    }

    ImGui::NewFrame();
}

void ImGuiLayer::render(vk::CommandBuffer& cmd, u64 swapchain_image_view, u32 width, u32 height) {
    ImGui::Render();
    ImDrawData* draw_data = ImGui::GetDrawData();

    if (draw_data && draw_data->TotalVtxCount > 0) {
        cmd.begin_rendering(vk::RenderingInfo{
            .render_area_extent = {width, height},
            .color_attachments = {vk::RenderingAttachmentInfo{
                .image_view = swapchain_image_view,
                .load_op = vk::LoadOp::Load,
                .store_op = vk::StoreOp::Store,
            }},
        });
        ImGui_ImplVulkan_RenderDrawData(draw_data, (VkCommandBuffer)cmd.handle, VK_NULL_HANDLE);
        cmd.end_rendering();
    }
}

void ImGuiLayer::cleanup() {
    vk::wait_for_fence(vk::create_fence(true).unwrap());
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    vkDestroyDescriptorPool((VkDevice)vk::device(), descriptor_pool_, nullptr);
}
