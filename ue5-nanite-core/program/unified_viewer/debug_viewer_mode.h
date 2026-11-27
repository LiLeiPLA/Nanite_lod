#pragma once
#include "viewer_mode.h"
#include "camera.h"
#include "../../mesh/mesh.h"
#include "../../virtual_mesh/virtual_mesh.h"
#include "../../bvh/cpu_bvh.h"
#include <vector>

class DebugViewerMode : public ViewerMode {
public:
    const char* name() const override { return "Debug Viewer"; }
    void init(ViewerModeInit init) override;
    void on_activated() override;
    void on_deactivated() override;
    void update_and_render() override;
    void render_imgui() override;
    void cleanup() override;
    bool load_model(const char* path) override;
    void build_gpu_resources();
    void pack_and_save_lod_txt(const char* output_path);
    bool has_model() const override { return model_loaded_; }
    const char* model_filter_name() const override { return "OBJ Files (*.obj)"; }
    const char* model_filter_pattern() const override { return "*.obj"; }

private:
    struct FrameContext {
        mat4 vp_mat;
        u32 view_mode;
        u32 level;
        u32 display_ext_edge;
        u32 bvh_max_depth;
        u32 bvh_max_bounds_test;   // max bounds_test_count across clusters
        u32 bvh_max_tri_test;      // max tri_test_count across clusters
        u32 compute_uv;
    };

    void generate_lod();
    bool lod_generated_ = false;
    std::string model_path_;
    Mesh mesh_;
    VirtualMesh vm_;
    std::vector<vk::Buffer> packed_clusters_;
    std::vector<vk::Buffer> frame_context_buffers_;
    vk::GraphicsPipeline pipeline_;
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
    u32 level_ = 0;
    u32 display_ext_edge_ = 0;

    // BVH intersection test data
    CpuBVH cpu_bvh_;                  // cluster-AABB BVH
    CpuBVH tri_bvh_;                  // triangle BVH (for ray intersection stats)
    std::vector<u32> cluster_bvh_depth_;
    std::vector<u32> cluster_bounds_test_count_;
    std::vector<u32> cluster_tri_test_count_;
    u32 max_bounds_test_ = 1;
    u32 max_tri_test_ = 1;
    bool bvh_built_ = false;
    // Texture data
    std::vector<u8> texture_pixels_;
    u32 texture_width_ = 0, texture_height_ = 0;
    vk::Image texture_image_{};
    vk::ImageView texture_view_{};
    vk::Sampler texture_sampler_{};
    vk::Fence upload_fence_{};
    bool texture_loaded_ = false;
    u32 texture_filter_ = 1;   // 0=Nearest, 1=Linear+Anisotropic
    u32 texture_address_ = 1;  // 0=ClampEdge, 1=Repeat
    u32 compute_uv_ = 0;       // 0=mesh UV, 1=spherical UV from position

    void create_texture_sampler_and_bind();
    void upload_texture_to_gpu();

    vk::Fence no_model_fence_{};
    vk::Semaphore no_model_sem_{};
    vk::Fence overlay_fence_{};
    vk::Semaphore overlay_complete_sem_{};

    bool model_loaded_ = false;
    bool mode_resources_ready_ = false;
};
