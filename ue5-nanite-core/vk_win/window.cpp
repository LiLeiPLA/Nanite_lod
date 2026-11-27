#include "window.h"
#define GLFW_INCLUDE_VULKAN
#include "GLFW/glfw3.h"
#define GLFW_EXPOSE_NATIVE_WIN32
#include "GLFW/glfw3native.h"
#include "../vk/vk_check.h"

namespace vk_win{

struct WindowContext{
    u32 key_state[26]={0};
    bool is_key_trans[26]={0};
};

Window Window::create_window(u32 width,u32 height,const char* name){
    Window window{};
    window.width=width;
    window.height=height;
    window.context=new WindowContext;

    glfwInit();
    glfwWindowHint(GLFW_CLIENT_API,GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE,GLFW_FALSE);

    window.handle=(u64)glfwCreateWindow(width,height,name,nullptr, nullptr); //wislon
    return window;
}

void Window::create_vulkan_surface(u64 instance){
    VkSurfaceKHR surface;
    VK_CHECK(glfwCreateWindowSurface((VkInstance)instance,(GLFWwindow*)handle,nullptr,&surface));
    this->surface=(u64)surface;
}

bool Window::should_close(){
    return glfwWindowShouldClose((GLFWwindow*)handle);
}
void Window::poll_window_events(){
    glfwPollEvents();
    for(u32 i=0;i<26;i++){
        int state=glfwGetKey((GLFWwindow*)handle,'A'+i);
        context->is_key_trans[i]=context->key_state[i]!=state;
        context->key_state[i]=state;
    }
}

bool Window::is_key_down(char c){
    return context->key_state[c-'A']==GLFW_PRESS;
}

bool Window::is_key_pressed_this_frame(char c){
    return context->is_key_trans[c-'A']&&context->key_state[c-'A']==GLFW_PRESS;
}

bool Window::is_key_released_this_frame(char c){
    return context->is_key_trans[c-'A']&&context->key_state[c-'A']==GLFW_RELEASE;
}

dvec2 Window::get_cursor_pos(){
    dvec2 p;
    glfwGetCursorPos((GLFWwindow*)handle,&p.x,&p.y);
    return p;
}

void Window::disable_cursor(){
    glfwSetInputMode((GLFWwindow*)handle,GLFW_CURSOR,GLFW_CURSOR_DISABLED);
}

void Window::enable_cursor(){
    glfwSetInputMode((GLFWwindow*)handle,GLFW_CURSOR,GLFW_CURSOR_NORMAL);
}

void Window::center_cursor(){
    glfwSetCursorPos((GLFWwindow*)handle, (f64)width / 2.0, (f64)height / 2.0);
}

void Window::get_framebuffer_size(u32& out_width, u32& out_height) {
    int w, h;
    glfwGetFramebufferSize((GLFWwindow*)handle, &w, &h);
    out_width = (u32)w;
    out_height = (u32)h;
}

void* Window::get_native_handle() {
    return glfwGetWin32Window((GLFWwindow*)handle);
}

}