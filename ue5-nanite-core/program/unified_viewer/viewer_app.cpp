#include "viewer_app.h"
#include "debug_viewer_mode.h"
#include "lod_viewer_mode.h"
#include "main_viewer_mode.h"
#include "file_dialog.h"
#include "log.h"
#include "../../vk/vk_context.h"
#include "../../vk/commit.h"
#include "../../util/timer.h"

#include <imgui.h>
#include <fmt/core.h>
#include <exception>

using namespace vk;
using namespace vk_win;
using namespace fmt;

void UnifiedViewerApp::run() {
    init_vulkan();
    init_imgui();

    modes_.push_back(std::make_unique<DebugViewerMode>());
    modes_.push_back(std::make_unique<LODViewerMode>());
    modes_.push_back(std::make_unique<MainViewerMode>());

    for (auto& mode : modes_) {
        ViewerModeInit init{&window_, imgui_layer_.get(), width_, height_};
        mode->init(init);
    }

    switch_mode(0);
    main_loop();

    for (auto& mode : modes_) {
        if (mode) mode->cleanup();
    }
    imgui_layer_->cleanup();
    vk::cleanup();
}

void UnifiedViewerApp::init_vulkan() {
    vk::init();

    window_ = Window::create_window(width_, height_, "UE5 Nanite Unified Viewer");

    // Get actual framebuffer size (may differ from requested due to window decorations)
    window_.get_framebuffer_size(width_, height_);
    window_.width = width_;
    window_.height = height_;

    window_.create_vulkan_surface(vk::instance());
    vk::init_surface(window_.surface, window_.width, window_.height);
}

void UnifiedViewerApp::init_imgui() {
    imgui_layer_ = std::make_unique<ImGuiLayer>();
    imgui_layer_->init(window_, vk::num_swapchain_image(),
                       vk::swapchain_image_format(), Format::D32_SFLOAT);
}

void UnifiedViewerApp::switch_mode(int new_mode_idx) {
    if (current_mode_index_ >= 0 && current_mode_index_ < (int)modes_.size()) {
        modes_[current_mode_index_]->on_deactivated();
    }

    current_mode_index_ = new_mode_idx;
    if (current_mode_index_ >= 0 && current_mode_index_ < (int)modes_.size()) {
        modes_[current_mode_index_]->on_activated();
    }
}

void UnifiedViewerApp::render_mode_selector() {
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(280, (float)height_), ImGuiCond_Once);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar;
    ImGui::Begin("Mode Selector", nullptr, flags);

    ImGui::Text("UE5 Nanite Viewer");
    ImGui::Separator();
    ImGui::Text("Select Mode:");

    for (int i = 0; i < (int)modes_.size(); i++) {
        bool is_active = (i == current_mode_index_);
        if (is_active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.6f, 0.2f, 1.0f));
        }

        if (ImGui::Button(modes_[i]->name(), ImVec2(260, 32))) {
            if (i != current_mode_index_) {
                switch_mode(i);
            }
        }

        if (is_active) {
            ImGui::PopStyleColor();
        }
    }

    ImGui::Separator();
    ImGui::Text("Model:");
    ImGui::Separator();

    if (current_mode_index_ >= 0 && current_mode_index_ < (int)modes_.size()) {
        auto* active_mode = modes_[current_mode_index_].get();

        if (ImGui::Button("Load Model...", ImVec2(260, 32))) {
            std::string path = open_file_dialog(
                active_mode->model_filter_name(),
                active_mode->model_filter_pattern(),
                "Select Model File"
            );
            bool model_loaded = false;
            try {
                model_loaded = !path.empty() && active_mode->load_model(path.c_str());
            } catch (const std::exception& error) {
                log_add("Model load exception: {}\n", error.what());
            }
            if (model_loaded) {
                log_add("Viewer: model load succeeded\n");
                // The active mode may have been initialized before a model was loaded.
                // Activate it once so its GPU resources are created.
                try {
                    active_mode->on_activated();
                } catch (const std::exception& error) {
                    log_add("GPU resource activation exception: {}\n", error.what());
                }
            }
        }

        ImGui::Separator();
        ImGui::Text("Mode Controls:");
        ImGui::Separator();

        active_mode->render_imgui();
    }

    ImGui::Separator();
    ImGui::Text("Log Output:");
    ImGui::SameLine();
    if (ImGui::Button("Clear##log", ImVec2(60, 18))) {
        log_clear();
    }

    ImGui::BeginChild("LogScroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    for (const auto& entry : g_log_entries) {
        ImGui::TextUnformatted(entry.c_str());
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f || g_log_entries.size() == 1) {
        ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();

    ImGui::End();
}

void UnifiedViewerApp::main_loop() {
    while (!window_.should_close()) {
        window_.poll_window_events();

        imgui_layer_->new_frame();
        render_mode_selector();

        if (window_.is_key_down('Q')) break;

        if (current_mode_index_ >= 0 && current_mode_index_ < (int)modes_.size()) {
            try {
                modes_[current_mode_index_]->update_and_render();
            } catch (const std::exception& error) {
                log_add("Render exception: {}\n", error.what());
            }
        }
    }
}
