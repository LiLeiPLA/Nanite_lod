#include "main_viewer_mode.h"
#include "imgui_layer.h"
#include "log.h"
#include "../../vk/vk_context.h"
#include "../../vk/commit.h"
#include "../../vk/pipeline/graphics.h"
#include "../../vk/pipeline/compute.h"
#include "../../vk/shader.h"
#include "../../vk/sampler.h"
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
static f32 as_float(u32 x) { return *((f32*)&x); }

static u32 high_bit(u32 x) {
    u32 res = 0, t = 16, y = 0;
    y = -((x >> t) != 0), res += y & t, x >>= y & t, t >>= 1;
    y = -((x >> t) != 0), res += y & t, x >>= y & t, t >>= 1;
    y = -((x >> t) != 0), res += y & t, x >>= y & t, t >>= 1;
    y = -((x >> t) != 0), res += y & t, x >>= y & t, t >>= 1;
    y = (x >> t) != 0, res += y;
    return res;
}

struct ConstContext { u32 num_swapchain_image; };

void MainViewerMode::init(ViewerModeInit init) {
    window_ = init.window;
    imgui_ = init.imgui;
    width_ = init.width;
    height_ = init.height;

    camera_.position = vec3{0, 0, -10};
    camera_.pitch = 0;
    camera_.yaw = 90;
    camera_.move_speed = 5.0f;

    camera2_.position = vec3{50, 100, 50};
    camera2_.pitch = -89;
    camera2_.yaw = 0;
    camera2_.move_speed = 5.0f;

    cmd_allocator_ = CommandBufferAllocator::new_().unwrap();
    no_model_fence_ = vk::create_fence(false).unwrap();
    no_model_sem_ = vk::create_semaphore().unwrap();
    overlay_fence_ = vk::create_fence(false).unwrap();
    overlay_complete_sem_ = vk::create_semaphore().unwrap();
}

bool MainViewerMode::load_model(const char* path) {
    Timer timer;
    timer.reset();
    log_add("MainViewer: loading packed data from {}... ", path);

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
    num_groups_ = packed_data_[1];
    model_loaded_ = true;

    if (mode_resources_ready_) {
        cmds_.clear();
        mode_resources_ready_ = false;
        build_gpu_resources();
    }
    return true;
}

void MainViewerMode::on_activated() {
    if (mode_resources_ready_) {
        // Re-write bindless descriptors
        vk::update_bindless_descriptors(0, const_context_buffer_);
        vk::update_bindless_descriptors(1, indirect_buffers_.data(), indirect_buffers_.size());
        vk::update_bindless_descriptors(1 + vk::num_swapchain_image(), visiable_clusters_buffers_.data(), visiable_clusters_buffers_.size());
        vk::update_bindless_descriptors(1 + 2 * vk::num_swapchain_image(), frame_context_buffers_.data(), frame_context_buffers_.size());
        vk::update_bindless_descriptors(1 + 3 * vk::num_swapchain_image(), packed_buffer_);
        vk::update_bindless_descriptors(2 + 3 * vk::num_swapchain_image(), instance_buffer_);
        vk::update_bindless_descriptors(3 + 3 * vk::num_swapchain_image(), performance_buffers_.data(), performance_buffers_.size());
        // Re-write image samplers
        Sampler unnorm_sampler = vk::create_sampler(SamplerDesc{.unnorm_coord = true}).unwrap();
        Sampler hzb_sampler = vk::create_sampler(SamplerDesc{.unnorm_coord = false}).unwrap();
        std::vector<CombinedImageSampler> img_samplers;
        for (auto& v : dep_level_views_) {
            img_samplers.push_back({&unnorm_sampler, &v});
        }
        vk::update_bindless_descriptors(0, img_samplers.data(), img_samplers.size());
        vk::update_bindless_descriptors(img_samplers.size(), CombinedImageSampler{&hzb_sampler, &hzb_view_});
        window_->disable_cursor();
        return;
    }

    if (model_loaded_) {
        build_gpu_resources();
    }
}

void MainViewerMode::build_gpu_resources() {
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

    // Indirect buffers
    indirect_buffers_.resize(vk::num_swapchain_image());
    for (auto& buf : indirect_buffers_) {
        buf = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer | BufferUsage::IndirectBuffer,
                .memory_usage = MemoryUsage::Download,
            },
            nullptr, 4 * sizeof(u32), 0
        ).unwrap();
    }

    // Visible clusters buffers
    visiable_clusters_buffers_.resize(vk::num_swapchain_image());
    for (auto& buf : visiable_clusters_buffers_) {
        buf = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer,
                .memory_usage = MemoryUsage::GpuOnly
            },
            nullptr, (1 << 22), 0
        ).unwrap();
    }

    // Performance stats buffers
    performance_buffers_.resize(vk::num_swapchain_image());
    for (auto& buf : performance_buffers_) {
        PerformanceStats init_stats = {0, num_clusters_, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, {0, 0, 0}};
        buf = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer,
                .memory_usage = MemoryUsage::Upload,
            },
            &init_stats, sizeof(PerformanceStats), 0
        ).unwrap();
    }

    // Instance data (15x15x4 grid)
    std::vector<vec3> instance_data;
    for (u32 i = 0; i < 15; i++)
        for (u32 j = 0; j < 15; j++)
            for (u32 k = 0; k < 4; k++)
                instance_data.push_back({i * 5.0f, k * 7.0f, j * 5.0f});
    instance_buffer_ = Buffer::from_iter(
        BufferAllocateInfo{
            .buffer_usage = BufferUsage::StorageBuffer,
            .memory_usage = MemoryUsage::Upload
        },
        instance_data
    ).unwrap();

    // HZB and depth images
    dep_img_ = vk::create_image2d(ImageDesc2D{
        .width = width_, .height = height_,
        .format = Format::D32_SFLOAT,
        .usage = ImageUsage::DepthStencilAttachment | ImageUsage::Sampled,
        .mip_levels = 1
    }).unwrap();

    view2_img_ = vk::create_image2d(ImageDesc2D{
        .width = width_, .height = height_,
        .format = Format::B8G8R8A8_UNORM,
        .usage = ImageUsage::ColorAttachment | ImageUsage::TransferSrc,
        .mip_levels = 1
    }).unwrap();

    hzb_mip_levels_ = high_bit(1024) + 1;
    hzb_img_ = vk::create_image2d(ImageDesc2D{
        .width = 1024, .height = 1024,
        .format = Format::D32_SFLOAT,
        .usage = ImageUsage::DepthStencilAttachment | ImageUsage::Sampled,
        .mip_levels = hzb_mip_levels_
    }).unwrap();

    // Depth level views
    dep_level_views_.resize(hzb_mip_levels_ + 1);
    dep_level_views_[0] = dep_img_.view(ImageViewDesc{
        .format = dep_img_.format, .mip_level = 0, .level_count = 1
    }).unwrap();
    for (u32 i = 1; i <= hzb_mip_levels_; i++) {
        dep_level_views_[i] = hzb_img_.view(ImageViewDesc{
            .format = hzb_img_.format, .mip_level = i - 1, .level_count = 1
        }).unwrap();
    }

    Sampler unnorm_sampler = vk::create_sampler(SamplerDesc{.unnorm_coord = true}).unwrap();
    Sampler hzb_sampler = vk::create_sampler(SamplerDesc{.unnorm_coord = false}).unwrap();

    std::vector<CombinedImageSampler> img_samplers;
    for (auto& v : dep_level_views_) img_samplers.push_back({&unnorm_sampler, &v});
    vk::update_bindless_descriptors(0, img_samplers.data(), img_samplers.size());

    hzb_view_ = hzb_img_.view(ImageViewDesc{
        .format = hzb_img_.format, .mip_level = 0, .level_count = hzb_img_.mip_levels
    }).unwrap();
    vk::update_bindless_descriptors(img_samplers.size(), CombinedImageSampler{&hzb_sampler, &hzb_view_});

    // Bindless buffer writes
    vk::update_bindless_descriptors(0, const_context_buffer_);
    vk::update_bindless_descriptors(1, indirect_buffers_.data(), indirect_buffers_.size());
    vk::update_bindless_descriptors(1 + vk::num_swapchain_image(), visiable_clusters_buffers_.data(), visiable_clusters_buffers_.size());
    vk::update_bindless_descriptors(1 + 2 * vk::num_swapchain_image(), frame_context_buffers_.data(), frame_context_buffers_.size());
    vk::update_bindless_descriptors(1 + 3 * vk::num_swapchain_image(), packed_buffer_);
    vk::update_bindless_descriptors(2 + 3 * vk::num_swapchain_image(), instance_buffer_);
    vk::update_bindless_descriptors(3 + 3 * vk::num_swapchain_image(), performance_buffers_.data(), performance_buffers_.size());

    // Pipelines
    time_query_pool_ = QueryPool::new_(
        QueryPoolCreateInfo{
            .query_type = QueryType::Timestamp,
            .query_count = vk::num_swapchain_image() * 7,
            .pipeline_statistics = PipelineStatistics{}
        }
    ).unwrap();

    g_ppl_ = GraphicsPipeline::new_()
        .render_pass(RenderingCreateInfo{
            .color_attachment_formats = {vk::swapchain_image_format()},
            .depth_attachment_format = Format::D32_SFLOAT
        })
        .push_constant_size(8)
        .input_assembly_state(PrimitiveTopology::TriangleList)
        .vertex_shader(ShaderModule::from_file("shader/main_viewer_vert.spv").unwrap())
        .viewport_state(ViewportState::Default({Viewport::dimension((f32)width_, (f32)height_)}))
        .depth_stencil_state(DepthStencilState::reverse_z_test())
        .fragment_shader(ShaderModule::from_file("shader/main_viewer_frag.spv").unwrap())
        .dynamic_state({DynamicState::Viewport})
        .build().unwrap();

    c_ppl_ = ComputePipeline::new_()
        .push_constant_size(4)
        .compute_shader(ShaderModule::from_file("shader/main_culling_comp.spv").unwrap())
        .build().unwrap();

    hzb_ppl_ = GraphicsPipeline::new_()
        .render_pass(RenderingCreateInfo{
            .depth_attachment_format = Format::D32_SFLOAT
        })
        .push_constant_size(4)
        .input_assembly_state(PrimitiveTopology::TriangleList)
        .vertex_shader(ShaderModule::from_file("shader/main_fullscreen_vert.spv").unwrap())
        .viewport_state(ViewportState::Default({Viewport::dimension((f32)width_, (f32)height_)}))
        .depth_stencil_state(DepthStencilState::always())
        .fragment_shader(ShaderModule::from_file("shader/main_hzb_frag.spv").unwrap())
        .dynamic_state({DynamicState::Viewport})
        .build().unwrap();

    // Pre-record command buffers
    cmds_.clear();
    cmds_.resize(vk::num_swapchain_image());

    for (u32 i = 0; i < vk::num_swapchain_image(); i++) {
        u32 ctx[2] = {i, 0};

        auto cmd = CommandBuffer::new_(cmd_allocator_).unwrap();
        cmd.begin(CommandBufferUsage::SimultaneousUse).unwrap()
            .reset_query_pool(time_query_pool_, i * 7, 7)
            .write_timestamp(time_query_pool_, i * 7 + 0, PipelineStage::TOP_OF_PIPE)
            .bind_descriptor_sets(PipelineBindPoint::Compute, c_ppl_.pipeline_layout, 0, vk::bindless_buffer_set())
            .bind_descriptor_sets(PipelineBindPoint::Compute, c_ppl_.pipeline_layout, 1, vk::bindless_image_set())
            .push_constant(c_ppl_.pipeline_layout, 4, &i)
            .pipeline_barrier(Dependency{
                .buffer_barriers = {BufferBarrier{
                    .buffer = indirect_buffers_[i],
                    .dst_stage = PipelineStage::COMPUTE_SHADER,
                    .dst_access = AccessFlag::SHADER_WRITE
                }}
            })
            .write_timestamp(time_query_pool_, i * 7 + 1, PipelineStage::COMPUTE_SHADER)
            .bind_compute_pipeline(c_ppl_.handle)
            .dispatch(num_groups_ * instance_data.size() / 32 + 1, 1, 1)
            .write_timestamp(time_query_pool_, i * 7 + 2, PipelineStage::COMPUTE_SHADER)
            .pipeline_barrier(Dependency{
                .buffer_barriers = {BufferBarrier{
                    .buffer = indirect_buffers_[i],
                    .dst_stage = PipelineStage::DRAW_INDIRECT,
                    .dst_access = AccessFlag::INDIRECT_COMMAND_READ
                }},
                .image_barriers = {
                    ImageBarrier{
                        .image = vk::swapchain_image(i),
                        .dst_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                        .dst_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                        .new_layout = ImageLayout::AttachmentOptimal,
                    },
                    ImageBarrier{
                        .image = dep_img_,
                        .dst_stage = PipelineStage::EARLY_FRAGMENT_TESTS,
                        .dst_access = AccessFlag::DEPTH_STENCIL_ATTACHMENT_WRITE,
                        .new_layout = ImageLayout::AttachmentOptimal,
                    }
                }
            })
            .write_timestamp(time_query_pool_, i * 7 + 3, PipelineStage::COLOR_ATTACHMENT_OUTPUT)
            .begin_rendering(RenderingInfo{
                .render_area_extent = {.x = width_, .y = height_},
                .color_attachments = {RenderingAttachmentInfo{
                    .image_view = swapchain_image(i).image_view,
                    .load_op = LoadOp::Clear,
                }},
                .depth_attachment = Some(RenderingAttachmentInfo{
                    .image_view = dep_level_views_[0].handle,
                    .load_op = LoadOp::Clear,
                })
            })
            .push_constant(g_ppl_.pipeline_layout, 8, ctx)
            .bind_descriptor_sets(PipelineBindPoint::Graphics, g_ppl_.pipeline_layout, 0, vk::bindless_buffer_set())
            .bind_graphics_pipeline(g_ppl_.handle)
            .set_viewport({Viewport::dimension((f32)width_, (f32)height_)})
            .draw_indirect(indirect_buffers_[i])
            .end_rendering()
            .write_timestamp(time_query_pool_, i * 7 + 4, PipelineStage::EARLY_FRAGMENT_TESTS)
            .pipeline_barrier(Dependency{
                .image_barriers = {
                    ImageBarrier{
                        .image = vk::swapchain_image(i),
                        .src_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                        .src_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                        .dst_stage = PipelineStage::TRANSFER,
                        .dst_access = AccessFlag::TRANSFER_WRITE,
                        .old_layout = ImageLayout::AttachmentOptimal,
                        .new_layout = ImageLayout::TransferDstOptimal
                    },
                    ImageBarrier{
                        .image = dep_img_,
                        .src_stage = PipelineStage::LATE_FRAGMENT_TESTS,
                        .src_access = AccessFlag::DEPTH_STENCIL_ATTACHMENT_WRITE,
                        .dst_stage = PipelineStage::FRAGMENT_SHADER,
                        .dst_access = AccessFlag::SHADER_READ,
                        .old_layout = ImageLayout::AttachmentOptimal,
                        .new_layout = ImageLayout::ShaderReadOnlyOptimal,
                    }
                }
            });

        cmd.bind_descriptor_sets(PipelineBindPoint::Graphics, hzb_ppl_.pipeline_layout, 1, vk::bindless_image_set());

        // HZB mip chain generation
        for (u32 mip = 0, cw = 1024, ch = 1024; mip < hzb_mip_levels_; mip++, cw >>= 1, ch >>= 1) {
            cmd.pipeline_barrier(Dependency{
                .image_barriers = {ImageBarrier{
                    .image = hzb_img_,
                    .dst_stage = PipelineStage::EARLY_FRAGMENT_TESTS,
                    .dst_access = AccessFlag::DEPTH_STENCIL_ATTACHMENT_WRITE,
                    .new_layout = ImageLayout::AttachmentOptimal,
                    .sub_range = Some(ImageSubRange{.base_mip_level = mip, .level_count = 1})
                }}
            })
            .begin_rendering(RenderingInfo{
                .render_area_extent = {.x = cw, .y = ch},
                .depth_attachment = Some(RenderingAttachmentInfo{
                    .image_view = dep_level_views_[mip + 1].handle,
                    .load_op = LoadOp::Clear,
                })
            })
            .bind_graphics_pipeline(hzb_ppl_.handle)
            .set_viewport({Viewport::dimension((f32)cw, (f32)ch)})
            .push_constant(hzb_ppl_.pipeline_layout, 4, &mip)
            .draw(6, 1, 0, 0)
            .end_rendering()
            .pipeline_barrier(Dependency{
                .image_barriers = {ImageBarrier{
                    .image = hzb_img_,
                    .src_stage = PipelineStage::LATE_FRAGMENT_TESTS,
                    .src_access = AccessFlag::DEPTH_STENCIL_ATTACHMENT_WRITE,
                    .dst_stage = PipelineStage::FRAGMENT_SHADER,
                    .dst_access = AccessFlag::SHADER_READ,
                    .old_layout = ImageLayout::AttachmentOptimal,
                    .new_layout = ImageLayout::ShaderReadOnlyOptimal,
                    .sub_range = Some(ImageSubRange{.base_mip_level = mip, .level_count = 1})
                }}
            });
        }

        // Second pass: render to view2_img with HZB culling, then blit
        ctx[1] = 1;
        cmd.write_timestamp(time_query_pool_, i * 7 + 5, PipelineStage::LATE_FRAGMENT_TESTS)
            .pipeline_barrier(Dependency{
                .image_barriers = {
                    ImageBarrier{
                        .image = view2_img_,
                        .dst_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                        .dst_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                        .new_layout = ImageLayout::AttachmentOptimal,
                    },
                    ImageBarrier{
                        .image = dep_img_,
                        .src_stage = PipelineStage::FRAGMENT_SHADER,
                        .src_access = AccessFlag::SHADER_READ,
                        .dst_stage = PipelineStage::EARLY_FRAGMENT_TESTS,
                        .dst_access = AccessFlag::DEPTH_STENCIL_ATTACHMENT_WRITE,
                        .old_layout = ImageLayout::ShaderReadOnlyOptimal,
                        .new_layout = ImageLayout::AttachmentOptimal,
                    }
                }
            })
            .begin_rendering(RenderingInfo{
                .render_area_extent = {.x = width_, .y = height_},
                .color_attachments = {RenderingAttachmentInfo{
                    .image_view = view2_img_.image_view,
                    .load_op = LoadOp::Clear,
                }},
                .depth_attachment = Some(RenderingAttachmentInfo{
                    .image_view = dep_level_views_[0].handle,
                    .load_op = LoadOp::Clear,
                })
            })
            .push_constant(g_ppl_.pipeline_layout, 8, ctx)
            .bind_descriptor_sets(PipelineBindPoint::Graphics, g_ppl_.pipeline_layout, 0, vk::bindless_buffer_set())
            .bind_graphics_pipeline(g_ppl_.handle)
            .set_viewport({Viewport::dimension((f32)width_, (f32)height_)})
            .draw_indirect(indirect_buffers_[i])
            .end_rendering()
            .pipeline_barrier(Dependency{
                .image_barriers = {ImageBarrier{
                    .image = view2_img_,
                    .src_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                    .src_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                    .dst_stage = PipelineStage::TRANSFER,
                    .dst_access = AccessFlag::TRANSFER_READ,
                    .old_layout = ImageLayout::AttachmentOptimal,
                    .new_layout = ImageLayout::TransferSrcOptimal
                }}
            })
            .blit_image(
                view2_img_,
                vk::swapchain_image(i),
                ivec4{0, 0, (i32)width_, (i32)height_},
                ivec4{0, (i32)height_ * 3 / 4, (i32)width_ / 4, (i32)height_}
            )
            .pipeline_barrier(Dependency{
                .image_barriers = {ImageBarrier{
                    .image = vk::swapchain_image(i),
                    .src_stage = PipelineStage::TRANSFER,
                    .src_access = AccessFlag::TRANSFER_WRITE,
                    .old_layout = ImageLayout::TransferDstOptimal,
                    .new_layout = ImageLayout::AttachmentOptimal
                }}
            })
            .write_timestamp(time_query_pool_, i * 7 + 6, PipelineStage::BOTTOM_OF_PIPE);

        cmds_[i] = cmd.build().unwrap();
    }

    // Frame sync
    for (u32 i = 0; i < 3; i++) {
        sync_[i].acq_img = vk::create_semaphore().unwrap();
        sync_[i].cmd_exec = vk::create_semaphore().unwrap();
        sync_[i].cpu_wait_cmd = vk::create_fence(true).unwrap();
    }

    mode_resources_ready_ = true;
    window_->disable_cursor();
    log_add("MainViewer init: {} us\n", timer.us());
}

void MainViewerMode::on_deactivated() {
    window_->enable_cursor();
}

void MainViewerMode::update_and_render() {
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

    mat4 v_mat2 = camera2_.view_mat();
    mat4 p_mat2 = camera2_.projection_mat(Camera::radians(40), (f32)width_ / height_);
    mat4 vp_mat2 = mul(p_mat2, v_mat2);

    vk::wait_for_fence(sync_[frame_idx_].cpu_wait_cmd);
    vk::reset_fence(sync_[frame_idx_].cpu_wait_cmd);

    u32 swapchain_idx = 0;
    vk::acquire_next_image(Some(sync_[frame_idx_].acq_img), None(), swapchain_idx);

    FrameContext fc{vp_mat, v_mat, p_mat, vp_mat2, view_mode_};
    frame_context_buffers_[swapchain_idx].update(&fc, sizeof(FrameContext));

    // Reset indirect buffer
    u32 c[4] = {128 * 3, 0, 0, 0};
    indirect_buffers_[swapchain_idx].update(c, sizeof(u32) * 4);

    static Timer cull_timer;
    cull_timer.reset();

    vk::queue_submit(
        SubmitInfo{
            .waiting = {sync_[frame_idx_].acq_img},
            .command_buffers = {cmds_[swapchain_idx]},
            .signal = {sync_[frame_idx_].cmd_exec}
        },
        sync_[frame_idx_].cpu_wait_cmd
    );

    f32 cpu_cull_time = cull_timer.us() / 1000.f;

    vk::wait_for_fence(sync_[frame_idx_].cpu_wait_cmd);

    // GPU timestamps
    std::vector<u64> timestamps(7);
    vk::get_query_results(time_query_pool_, swapchain_idx * 7, 7, timestamps);

    std::vector<u32> tmp(4);
    vk::read_from_buffer(tmp.data(), indirect_buffers_[swapchain_idx], sizeof(u32) * 4);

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

void MainViewerMode::render_imgui() {
    if (!model_loaded_) {
        ImGui::Text("No model loaded.");
        ImGui::Text("Select a packed .txt file to render.");
        return;
    }

    ImGui::Text("View Mode:");
    const char* modes[] = {"Triangle", "Cluster", "Group", "Mip Level"};
    if (ImGui::BeginCombo("##viewmode", modes[view_mode_])) {
        for (int i = 0; i < 4; i++) {
            if (ImGui::Selectable(modes[i], (u32)i == view_mode_)) {
                view_mode_ = i;
            }
        }
        ImGui::EndCombo();
    }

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
    ImGui::Text("J/K=view mode");
    ImGui::Text("B=toggle cursor lock");
}

void MainViewerMode::cleanup() {
    mode_resources_ready_ = false;
}
