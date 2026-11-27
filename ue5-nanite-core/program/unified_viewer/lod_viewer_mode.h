#pragma once
#include "viewer_mode.h"
#include "camera.h"
#include <vector>

class LODViewerMode : public ViewerMode {
public:
    const char* name() const override { return "LOD Viewer"; }
    void init(ViewerModeInit init) override;
    void on_activated() override;
    void on_deactivated() override;
    void update_and_render() override;
    void render_imgui() override;
    void cleanup() override;
    bool load_model(const char* path) override;
    bool has_model() const override { return model_loaded_; }
    const char* model_filter_name() const override { return "Packed Data (*.txt)"; }
    const char* model_filter_pattern() const override { return "*.txt"; }
    void build_gpu_resources();

private:
    struct FrameContext {
        mat4 vp_mat;
        mat4 v_mat;
        u32 view_mode;
        u32 display_ext_edge;
    };

    struct PerformanceStats {
        u32 visible_clusters;
        u32 total_clusters;
        u32 frame_number;
        u32 draw_calls;
        u32 frustum_culled;
        u32 lod_culled;
        u32 bvh_nodes_tested;
        u32 bvh_leaves_visited;
        f32 cpu_cull_time_ms;
        f32 gpu_data_prep_time_ms;
        f32 gpu_render_time_ms;
        f32 gpu_total_time_ms;
        f32 frame_time_ms;
        u32 padding;
    };

    std::vector<u32> packed_data_;
    u32 num_clusters_ = 0;

    vk::Buffer packed_buffer_;
    vk::Buffer const_context_buffer_;
    std::vector<vk::Buffer> frame_context_buffers_;
    std::vector<vk::Buffer> indirect_buffers_;
    std::vector<vk::Buffer> visiable_clusters_buffers_;
    std::vector<vk::Buffer> performance_buffers_;

    vk::GraphicsPipeline g_ppl_;
    vk::ComputePipeline c_ppl_;
    vk::QueryPool time_query_pool_;

    vk::CommandBufferAllocator cmd_allocator_;
    std::vector<vk::CommandBuffer> cmds_;
    vk::Image depth_buffer_;

    struct FrameSync {
        vk::Semaphore acq_img;
        vk::Semaphore cmd_exec;
        vk::Fence cpu_wait_cmd;
    };
    FrameSync sync_[3];
    u32 frame_idx_ = 0;
    u32 frame_cnt_ = 0;

    Camera camera_;
    bool is_cursor_disabled_ = true;
    dvec2 lst_cursor_pos_;
    u32 view_mode_ = 0;
    u32 display_ext_edge_ = 0;

    u32 frame_counter_ = 0;
    f32 fps_timer_ = 0;
    u32 fps_frame_count_ = 0;
    f32 fps_ = 0;

    vk::Fence no_model_fence_{};
    vk::Semaphore no_model_sem_{};
    vk::Fence overlay_fence_{};
    vk::Semaphore overlay_complete_sem_{};

    bool model_loaded_ = false;
    bool mode_resources_ready_ = false;
};
