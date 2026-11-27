#include "lod_viewer_mode.h"
#include "imgui_layer.h"
#include "log.h"
#include "../../vk/vk_context.h"
#include "../../vk/commit.h"
#include "../../vk/pipeline/graphics.h"
#include "../../vk/pipeline/compute.h"
#include "../../vk/shader.h"
#include "../../vk/descriptor_bindings.h"
#include "../../vk/query_pool.h"
#include "../../util/timer.h"
#include <imgui.h>
#include <fmt/core.h>
#include <fstream>
#include <cassert>

using namespace vk;
using namespace vk_win;
using namespace fmt;

static u32 as_uint(f32 x) { return *((u32*)&x); }

struct ConstContext { u32 num_swapchain_image; };

void LODViewerMode::init(ViewerModeInit init) {
    window_ = init.window;
    imgui_ = init.imgui;
    width_ = init.width;
    height_ = init.height;

    camera_.position = vec3{0, 0, 10};
    camera_.yaw = -90;
    camera_.pitch = 0;
    camera_.move_speed = 5.0f;

    cmd_allocator_ = CommandBufferAllocator::new_().unwrap();
    no_model_fence_ = vk::create_fence(false).unwrap();
    no_model_sem_ = vk::create_semaphore().unwrap();
    overlay_fence_ = vk::create_fence(false).unwrap();
    overlay_complete_sem_ = vk::create_semaphore().unwrap();
}

bool LODViewerMode::load_model(const char* path) {
    Timer timer;
    timer.reset();
    log_add("LODViewer: loading packed data from {}... ", path);

    std::ifstream file(path, std::ios::in | std::ios::binary);
    if (!file.is_open()) {
        log_add("FAILED (cannot open)\n");
        model_loaded_ = false;
        return false;
    }
    file.seekg(0, std::ios::end);
    std::streampos length = file.tellg();
    file.seekg(0, std::ios::beg);
    packed_data_.resize(length / sizeof(u32));
    file.read((char*)packed_data_.data(), length);

    if (packed_data_.empty()) {
        log_add("FAILED (empty)\n");
        model_loaded_ = false;
        return false;
    }
    log_add("{} us\n", timer.us());

    num_clusters_ = packed_data_[0];
    model_loaded_ = true;

    if (mode_resources_ready_) {
        cmds_.clear();
        mode_resources_ready_ = false;
        build_gpu_resources();
    }
    return true;
}

void LODViewerMode::on_activated() {
    if (mode_resources_ready_) {
        // Re-write bindless descriptors
        vk::update_bindless_descriptors(0, const_context_buffer_);
        vk::update_bindless_descriptors(1, indirect_buffers_.data(), indirect_buffers_.size());
        vk::update_bindless_descriptors(1 + vk::num_swapchain_image(), visiable_clusters_buffers_.data(), visiable_clusters_buffers_.size());
        vk::update_bindless_descriptors(1 + 2 * vk::num_swapchain_image(), frame_context_buffers_.data(), frame_context_buffers_.size());
        vk::update_bindless_descriptors(1 + 3 * vk::num_swapchain_image(), packed_buffer_);
        vk::update_bindless_descriptors(1 + 4 * vk::num_swapchain_image(), performance_buffers_.data(), performance_buffers_.size());
        window_->disable_cursor();
        return;
    }

    if (model_loaded_) {
        build_gpu_resources();
    }
}

void LODViewerMode::build_gpu_resources() {
    mode_resources_ready_ = false;
    Timer timer;
    timer.reset();

    packed_buffer_ = Buffer::from_iter(
        BufferAllocateInfo{
            .buffer_usage = BufferUsage::StorageBuffer,
            .memory_usage = MemoryUsage::Upload
        },
        packed_data_
    ).unwrap();

    // Const context
    std::vector<ConstContext> const_ctx = {{vk::num_swapchain_image()}};
    const_context_buffer_ = Buffer::from_iter(
        BufferAllocateInfo{
            .buffer_usage = BufferUsage::StorageBuffer,
            .memory_usage = MemoryUsage::Upload
        },
        const_ctx
    ).unwrap();

    // Frame context buffers
    frame_context_buffers_.resize(vk::num_swapchain_image());
    for (auto& buf : frame_context_buffers_) {
        buf = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer,
                .memory_usage = MemoryUsage::Upload
            },
            nullptr, sizeof(FrameContext), 0
        ).unwrap();
    }

    // Swapchain ID array
    std::vector<u32> id(vk::num_swapchain_image());
    for (u32 i = 0; i < vk::num_swapchain_image(); i++) id[i] = i;

    // Indirect buffers
    indirect_buffers_.resize(vk::num_swapchain_image());
    for (auto& buf : indirect_buffers_) {
        buf = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer | BufferUsage::IndirectBuffer,
                .memory_usage = MemoryUsage::Upload,
            },
            nullptr, 8 * sizeof(u32), 0
        ).unwrap();
    }

    // Visible clusters buffers
    visiable_clusters_buffers_.resize(vk::num_swapchain_image());
    for (auto& buf : visiable_clusters_buffers_) {
        buf = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer,
                .memory_usage = MemoryUsage::Download,
            },
            nullptr, (1 << 20), 0
        ).unwrap();
    }

    // Performance stats buffers
    performance_buffers_.resize(vk::num_swapchain_image());
    for (auto& buf : performance_buffers_) {
        PerformanceStats init_stats = {0, num_clusters_, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        buf = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer,
                .memory_usage = MemoryUsage::Upload,
            },
            &init_stats, sizeof(PerformanceStats), 0
        ).unwrap();
    }

    // Write bindless descriptors
    vk::update_bindless_descriptors(0, const_context_buffer_);
    vk::update_bindless_descriptors(1, indirect_buffers_.data(), indirect_buffers_.size());
    vk::update_bindless_descriptors(1 + vk::num_swapchain_image(), visiable_clusters_buffers_.data(), visiable_clusters_buffers_.size());
    vk::update_bindless_descriptors(1 + 2 * vk::num_swapchain_image(), frame_context_buffers_.data(), frame_context_buffers_.size());
    vk::update_bindless_descriptors(1 + 3 * vk::num_swapchain_image(), packed_buffer_);
    vk::update_bindless_descriptors(1 + 4 * vk::num_swapchain_image(), performance_buffers_.data(), performance_buffers_.size());

    // Pipelines
    time_query_pool_ = QueryPool::new_(
        QueryPoolCreateInfo{
            .query_type = QueryType::Timestamp,
            .query_count = vk::num_swapchain_image() * 4,
            .pipeline_statistics = PipelineStatistics{}
        }
    ).unwrap();

    g_ppl_ = GraphicsPipeline::new_()
        .render_pass(RenderingCreateInfo{
            .color_attachment_formats = {vk::swapchain_image_format()},
            .depth_attachment_format = Format::D32_SFLOAT
        })
        .push_constant_size(4)
        .input_assembly_state(PrimitiveTopology::TriangleList)
        .vertex_shader(ShaderModule::from_file("shader/lod_viewer_vert.spv").unwrap())
        .viewport_state(ViewportState::Default({Viewport::dimension((f32)width_, (f32)height_)}))
        .depth_stencil_state(DepthStencilState::reverse_z_test())
        .fragment_shader(ShaderModule::from_file("shader/lod_viewer_frag.spv").unwrap())
        .dynamic_state({DynamicState::Viewport})
        .build().unwrap();

    c_ppl_ = ComputePipeline::new_()
        .push_constant_size(16)
        .compute_shader(ShaderModule::from_file("shader/lod_culling_comp.spv").unwrap())
        .build().unwrap();

    depth_buffer_ = Image::AttachmentImage(
        width_, height_,
        Format::D32_SFLOAT,
        ImageUsage::DepthStencilAttachment
    ).unwrap();

    // Pre-record command buffers
    cmds_.clear();
    cmds_.resize(vk::num_swapchain_image());

    for (u32 i = 0; i < vk::num_swapchain_image(); i++) {
        u32 sidx = i;
        cmds_[i] = CommandBuffer::new_(cmd_allocator_).unwrap()
            .begin(CommandBufferUsage::SimultaneousUse).unwrap()
            .bind_descriptor_sets(PipelineBindPoint::Compute, c_ppl_.pipeline_layout, 0, vk::bindless_buffer_set())
            .reset_query_pool(time_query_pool_, i * 4, 4)
            .write_timestamp(time_query_pool_, i * 4 + 0, PipelineStage::TOP_OF_PIPE)
            .push_constant(c_ppl_.pipeline_layout, 16, &id[i])
            .pipeline_barrier(Dependency{
                .buffer_barriers = {BufferBarrier{
                    .buffer = indirect_buffers_[i],
                    .dst_stage = PipelineStage::COMPUTE_SHADER,
                    .dst_access = AccessFlag::SHADER_WRITE
                }}
            })
            .write_timestamp(time_query_pool_, i * 4 + 1, PipelineStage::COMPUTE_SHADER)
            .bind_compute_pipeline(c_ppl_.handle)
            .dispatch(num_clusters_ / 32 + 1, 1, 1)
            .pipeline_barrier(Dependency{
                .buffer_barriers = {BufferBarrier{
                    .buffer = indirect_buffers_[i],
                    .dst_stage = PipelineStage::DRAW_INDIRECT,
                    .dst_access = AccessFlag::INDIRECT_COMMAND_READ
                }},
                .image_barriers = {ImageBarrier{
                    .image = vk::swapchain_image(i),
                    .dst_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                    .dst_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                    .new_layout = ImageLayout::AttachmentOptimal,
                }}
            })
            .write_timestamp(time_query_pool_, i * 4 + 2, PipelineStage::COLOR_ATTACHMENT_OUTPUT)
            .begin_rendering(RenderingInfo{
                .render_area_extent = {.x = width_, .y = height_},
                .color_attachments = {RenderingAttachmentInfo{
                    .image_view = swapchain_image(i).image_view,
                    .load_op = LoadOp::Clear,
                }},
                .depth_attachment = Some(RenderingAttachmentInfo{
                    .image_view = depth_buffer_.image_view,
                    .load_op = LoadOp::Clear,
                })
            })
            .bind_descriptor_sets(PipelineBindPoint::Graphics, g_ppl_.pipeline_layout, 0, vk::bindless_buffer_set())
            .bind_graphics_pipeline(g_ppl_.handle)
            .set_viewport({Viewport::dimension((f32)width_, (f32)height_)})
            .draw_indirect(indirect_buffers_[i])
            .end_rendering()
            .write_timestamp(time_query_pool_, i * 4 + 3, PipelineStage::BOTTOM_OF_PIPE)
            .build().unwrap();
    }

    // Frame sync
    for (u32 i = 0; i < 3; i++) {
        sync_[i].acq_img = vk::create_semaphore().unwrap();
        sync_[i].cmd_exec = vk::create_semaphore().unwrap();
        sync_[i].cpu_wait_cmd = vk::create_fence(true).unwrap();
    }

    mode_resources_ready_ = true;
    window_->disable_cursor();
    log_add("LODViewer init: {} us\n", timer.us());
}

void LODViewerMode::on_deactivated() {
    window_->enable_cursor();
}

void LODViewerMode::update_and_render() {
    // No model loaded yet — just render ImGui overlay
    if (!model_loaded_) {
        u32 swapchain_idx = 0;
        vk::acquire_next_image(Some(no_model_sem_), None(), swapchain_idx);

        auto overlay_cmd = CommandBuffer::new_(cmd_allocator_).unwrap()
            .begin(CommandBufferUsage::OneTimeSubmit).unwrap()
            .pipeline_barrier(Dependency{
                .image_barriers = {ImageBarrier{
                    .image = vk::swapchain_image(swapchain_idx),
                    .dst_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                    .dst_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                    .new_layout = ImageLayout::AttachmentOptimal,
                }}
            });

        imgui_->render(overlay_cmd, swapchain_image(swapchain_idx).image_view, width_, height_);

        overlay_cmd.pipeline_barrier(Dependency{
            .image_barriers = {ImageBarrier{
                .image = vk::swapchain_image(swapchain_idx),
                .src_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                .src_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                .old_layout = ImageLayout::AttachmentOptimal,
                .new_layout = ImageLayout::PresentSrc
            }}
        });
        overlay_cmd.build().unwrap();

        vk::queue_submit(
            SubmitInfo{
                .waiting = {no_model_sem_},
                .command_buffers = {overlay_cmd}
            },
            no_model_fence_
        );
        vk::queue_present(PresentInfo{.swapchain_image_idx = swapchain_idx});
        vk::wait_for_fence(no_model_fence_);
        vk::reset_fence(no_model_fence_);
        return;
    }

    if (!mode_resources_ready_) return;

    static Timer frame_timer;
    f32 frame_time_ms = frame_timer.us() / 1000.f;
    f32 tick_time = frame_time_ms / 1000.f;
    frame_timer.reset();

    fps_timer_ += frame_time_ms;
    fps_frame_count_++;
    frame_counter_++;

    ImGuiIO& io = ImGui::GetIO();

    // Camera movement — only when ImGui isn't capturing keyboard
    if (!io.WantCaptureKeyboard) {
        if (window_->is_key_down('W')) camera_.move_front(tick_time);
        if (window_->is_key_down('S')) camera_.move_front(-tick_time);
        if (window_->is_key_down('A')) camera_.move_right(-tick_time);
        if (window_->is_key_down('D')) camera_.move_right(tick_time);
    }

    // View controls — always process
    if (window_->is_key_pressed_this_frame('J')) view_mode_ = (view_mode_ + 4 - 1) % 4;
    if (window_->is_key_pressed_this_frame('K')) view_mode_ = (view_mode_ + 1) % 4;
    if (window_->is_key_pressed_this_frame('L')) display_ext_edge_ ^= 1;
    if (window_->is_key_pressed_this_frame('B')) {
        is_cursor_disabled_ = !is_cursor_disabled_;
        if (is_cursor_disabled_) {
            window_->disable_cursor();
            lst_cursor_pos_ = window_->get_cursor_pos();
        } else {
            window_->enable_cursor();
            lst_cursor_pos_ = window_->get_cursor_pos();
        }
    }

    // Mouse camera rotation — only when cursor is hidden and ImGui isn't capturing mouse
    dvec2 cursor_pos = window_->get_cursor_pos();
    if (frame_cnt_ == 0) lst_cursor_pos_ = cursor_pos;
    if (is_cursor_disabled_ && !io.WantCaptureMouse)
        camera_.rotate_view((f32)(cursor_pos.x - lst_cursor_pos_.x),
                           (f32)(cursor_pos.y - lst_cursor_pos_.y));
    lst_cursor_pos_ = cursor_pos;

    mat4 v_mat = camera_.view_mat();
    mat4 p_mat = camera_.projection_mat(Camera::radians(40), (f32)width_ / height_);
    mat4 vp_mat = mul(p_mat, v_mat);

    vk::wait_for_fence(sync_[frame_idx_].cpu_wait_cmd);
    vk::reset_fence(sync_[frame_idx_].cpu_wait_cmd);

    u32 swapchain_idx = 0;
    vk::acquire_next_image(Some(sync_[frame_idx_].acq_img), None(), swapchain_idx);

    FrameContext fc{vp_mat, v_mat, view_mode_, display_ext_edge_};
    frame_context_buffers_[swapchain_idx].update(&fc, sizeof(FrameContext));

    // Reset indirect buffer draw params
    u32 zero_init[8] = {128 * 3, 0, 0, 0, 0, 0, 0, 0};
    indirect_buffers_[swapchain_idx].update(zero_init, 8 * sizeof(u32));

    // Submit
    vk::queue_submit(
        SubmitInfo{
            .waiting = {sync_[frame_idx_].acq_img},
            .command_buffers = {cmds_[swapchain_idx]},
            .signal = {sync_[frame_idx_].cmd_exec}
        },
        sync_[frame_idx_].cpu_wait_cmd
    );

    vk::wait_for_fence(sync_[frame_idx_].cpu_wait_cmd);

    // Read GPU timestamps and performance stats
    std::vector<u64> timestamps(4);
    vk::get_query_results(time_query_pool_, swapchain_idx * 4, 4, timestamps);

    PerformanceStats stats;
    vk::read_from_buffer(&stats, performance_buffers_[swapchain_idx], sizeof(PerformanceStats));

    if (fps_frame_count_ >= 60) {
        fps_ = 1000.0f / (fps_timer_ / fps_frame_count_);
        fps_timer_ = 0;
        fps_frame_count_ = 0;

        std::vector<u32> indirect_data(8);
        vk::read_from_buffer(indirect_data.data(), indirect_buffers_[swapchain_idx], 8 * sizeof(u32));

        f32 ts_period = vk::get_timestamp_period();
        f32 gpu_data_prep = f32(timestamps[1] - timestamps[0]) * ts_period / 1000000.0f;
        f32 gpu_compute = f32(timestamps[2] - timestamps[1]) * ts_period / 1000000.0f;
        f32 gpu_render = f32(timestamps[3] - timestamps[2]) * ts_period / 1000000.0f;
        f32 gpu_total = f32(timestamps[3] - timestamps[0]) * ts_period / 1000000.0f;

        stats.draw_calls = indirect_data[1];
        performance_buffers_[swapchain_idx].update(&stats, sizeof(PerformanceStats));
    }

    // Record and submit ImGui overlay + present

    auto overlay_cmd = CommandBuffer::new_(cmd_allocator_).unwrap()
        .begin(CommandBufferUsage::OneTimeSubmit).unwrap();

    imgui_->render(overlay_cmd, swapchain_image(swapchain_idx).image_view, width_, height_);

    overlay_cmd.pipeline_barrier(Dependency{
        .image_barriers = {ImageBarrier{
            .image = vk::swapchain_image(swapchain_idx),
            .src_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
            .src_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
            .old_layout = ImageLayout::AttachmentOptimal,
            .new_layout = ImageLayout::PresentSrc
        }}
    });

    overlay_cmd.build().unwrap();

    vk::reset_fence(overlay_fence_);
    vk::queue_submit(
        SubmitInfo{
            .waiting = {sync_[frame_idx_].cmd_exec},
            .command_buffers = {overlay_cmd},
            .signal = {overlay_complete_sem_}
        },
        overlay_fence_
    );

    vk::queue_present(PresentInfo{
        .waiting = {overlay_complete_sem_},
        .swapchain_image_idx = swapchain_idx
    });

    vk::wait_for_fence(overlay_fence_);

    frame_idx_ = (frame_idx_ + 1) % 3;
    frame_cnt_++;
}

void LODViewerMode::render_imgui() {
    if (!model_loaded_) {
        ImGui::Text("No model loaded.");
        ImGui::Text("Select a packed .txt file to render.");
        return;
    }

    ImGui::Text("View Mode:");
    const char* modes[] = {"Triangle", "Cluster", "Group", "Level"};
    if (ImGui::BeginCombo("##viewmode", modes[view_mode_])) {
        for (int i = 0; i < 4; i++) {
            if (ImGui::Selectable(modes[i], (u32)i == view_mode_)) {
                view_mode_ = i;
            }
        }
        ImGui::EndCombo();
    }

    ImGui::Checkbox("Ext Edges", (bool*)&display_ext_edge_);

    ImGui::Separator();
    ImGui::Text("Camera:");
    ImGui::SliderFloat("Move Speed", &camera_.move_speed, 0.1f, 50.0f, "%.1f");
    ImGui::SliderFloat("Rotate Speed", &camera_.rotate_speed, 0.01f, 0.5f, "%.2f");

    ImGui::Separator();
    ImGui::Text("Performance:");
    ImGui::Text("FPS: %.1f", fps_);
    ImGui::Text("Frame: %u", frame_counter_);

    ImGui::Separator();
    ImGui::Text("Controls: WASD=move, Mouse=look");
    ImGui::Text("J/K=view mode, L=edges");
    ImGui::Text("B=toggle cursor lock");
}

void LODViewerMode::cleanup() {
    mode_resources_ready_ = false;
}
