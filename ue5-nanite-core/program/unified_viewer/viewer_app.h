#pragma once
#include "../../vk/vk.h"
#include "../../vk_win/window.h"
#include "viewer_mode.h"
#include "imgui_layer.h"
#include <vector>
#include <memory>

class UnifiedViewerApp {
public:
    void run();

private:
    void init_vulkan();
    void init_imgui();
    void main_loop();
    void render_mode_selector();
    void switch_mode(int new_mode_idx);

    vk_win::Window window_;
    std::unique_ptr<ImGuiLayer> imgui_layer_;

    std::vector<std::unique_ptr<ViewerMode>> modes_;
    int current_mode_index_ = -1;

    u32 width_ = 1920;
    u32 height_ = 1080;
};
