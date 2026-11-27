#pragma once
#include "../../vk/vk.h"
#include "../../vk_win/window.h"
#include "../../util/types.h"

class ImGuiLayer;

struct ViewerModeInit {
    vk_win::Window* window;
    ImGuiLayer* imgui;
    u32 width;
    u32 height;
};

class ViewerMode {
public:
    virtual ~ViewerMode() = default;

    virtual const char* name() const = 0;
    virtual void init(ViewerModeInit init) = 0;
    virtual void on_activated() = 0;
    virtual void on_deactivated() {}
    virtual void update_and_render() = 0;
    virtual void render_imgui() = 0;
    virtual void cleanup() = 0;

    // Load a model from a local file path. Returns true on success.
    virtual bool load_model(const char* path) = 0;
    virtual bool has_model() const = 0;
    virtual const char* model_filter_name() const = 0;
    virtual const char* model_filter_pattern() const = 0;

protected:
    vk_win::Window* window_ = nullptr;
    ImGuiLayer* imgui_ = nullptr;
    u32 width_ = 0;
    u32 height_ = 0;
};
