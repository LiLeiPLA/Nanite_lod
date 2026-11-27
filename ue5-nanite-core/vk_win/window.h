#pragma once
#include "../util/vec_types.h"

namespace vk_win{

struct WindowContext;

struct Window{
    u64 handle;
    u32 width;
    u32 height;
    u64 surface;
    WindowContext* context;
    
    /// Creates a GLFW window and initializes input state.
    static Window create_window(u32 width,u32 height,const char* name);

    /// Creates the Vulkan surface associated with this native window.
    void create_vulkan_surface(u64 instance);

    bool should_close();
    void poll_window_events();

    bool is_key_down(char c);
    bool is_key_pressed_this_frame(char c);
    bool is_key_released_this_frame(char c);

    dvec2 get_cursor_pos();

    void disable_cursor();
    void enable_cursor();
    void center_cursor();
    void* get_native_handle();

    void get_framebuffer_size(u32& out_width, u32& out_height);
};

}