#include "debug_viewer_mode.h"
#include "imgui_layer.h"
#include "log.h"
#include "../../vk/vk_context.h"
#include "../../vk/commit.h"
#include "../../vk/pipeline/graphics.h"
#include "../../vk/shader.h"
#include "../../vk/descriptor_bindings.h"
#include "../../vk/query_pool.h"
#include "../../util/timer.h"
#include "../../util/texture_loader.h"
#include <vulkan/vulkan.h>
#include <imgui.h>
#include <fmt/core.h>
#include <cassert>
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <fstream>

using namespace vk;
using namespace vk_win;
using namespace fmt;

static u32 as_uint(f32 x) { return *((u32*)&x); }

void DebugViewerMode::init(ViewerModeInit init) {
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
    upload_fence_ = vk::create_fence(false).unwrap();

    // Create fallback 1x1 white texture at bindless slot 0 (Chord pattern)
    // Ensures Texture mode always has a valid sampler even without a real texture
    {
        u8 white[4] = {255, 255, 255, 255};
        auto img_result = vk::create_image2d(vk::ImageDesc2D{
            .width = 1, .height = 1,
            .format = vk::Format::R8G8B8A8_UNORM,
            .usage = vk::ImageUsage::Sampled | vk::ImageUsage::TransferDst,
            .mip_levels = 1
        });
        if (img_result.is_ok()) {
            texture_image_ = img_result.unwrap();
            auto staging = vk::Buffer::from_raw(
                vk::BufferAllocateInfo{
                    .buffer_usage = vk::BufferUsage::TransferSrc,
                    .memory_usage = vk::MemoryUsage::Upload
                }, white, 4, 1
            ).unwrap();

            auto cmd = vk::CommandBuffer::new_(cmd_allocator_).unwrap()
                .begin(vk::CommandBufferUsage::OneTimeSubmit).unwrap()
                .pipeline_barrier(vk::Dependency{
                    .image_barriers = {vk::ImageBarrier{
                        .image = texture_image_,
                        .src_stage = vk::PipelineStage::TOP_OF_PIPE,
                        .dst_stage = vk::PipelineStage::TRANSFER,
                        .new_layout = vk::ImageLayout::TransferDstOptimal,
                    }}
                });

            VkBufferImageCopy region = {};
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.layerCount = 1;
            region.imageExtent = {1, 1, 1};
            vkCmdCopyBufferToImage(
                (VkCommandBuffer)cmd.handle,
                (VkBuffer)staging.handle,
                (VkImage)texture_image_.handle,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                1, &region);

            cmd = cmd.pipeline_barrier(vk::Dependency{
                .image_barriers = {vk::ImageBarrier{
                    .image = texture_image_,
                    .src_stage = vk::PipelineStage::TRANSFER,
                    .src_access = vk::AccessFlag::TRANSFER_WRITE,
                    .dst_stage = vk::PipelineStage::FRAGMENT_SHADER,
                    .dst_access = vk::AccessFlag::SHADER_READ,
                    .old_layout = vk::ImageLayout::TransferDstOptimal,
                    .new_layout = vk::ImageLayout::ShaderReadOnlyOptimal,
                }}
            }).build().unwrap();

            vk::queue_submit(vk::SubmitInfo{.command_buffers = {cmd}}, upload_fence_);
            vk::wait_for_fence(upload_fence_);
            vk::reset_fence(upload_fence_);

            auto view_result = texture_image_.view(vk::ImageViewDesc{
                .format = vk::Format::R8G8B8A8_UNORM,
                .mip_level = 0, .level_count = 1
            });
            if (view_result.is_ok()) {
                texture_view_ = view_result.unwrap();
            }

            create_texture_sampler_and_bind();
            log_add("Fallback white texture at bindless slot 0\n");
        }
    }
}

bool DebugViewerMode::load_model(const char* path) {
    Timer timer;
    timer.reset();
    log_add("DebugViewer: loading mesh from {}... ", path);
    std::string load_error;
    if (!mesh_.load_from_file(path, &load_error) || mesh_.indices.empty()) {
        log_add("FAILED to load model: {}\n", load_error);
        model_loaded_ = false;
        return false;
    }
    log_add("{} us\n", timer.us());

    vkDeviceWaitIdle((VkDevice)vk::device());
    model_path_ = path;
    lod_generated_ = false;
    bvh_built_ = false;
    view_mode_ = 7;
    level_ = 0;
    display_ext_edge_ = 0;
    vm_.clusters.clear();
    vm_.cluster_groups.clear();
    vm_.num_mip_level = 1;
    // Partition the original triangles only for upload; do not simplify or build LODs.
    cluster_triangles(mesh_.positions, mesh_.indices, vm_.clusters, &mesh_.uvs);
    for (auto& cluster : vm_.clusters) {
        cluster.mip_level = 0;
        cluster.group_id = 0;
    }
    model_loaded_ = true;

    // Try to load texture alongside the OBJ file
    texture_loaded_ = false;
    {
        // Try .bmp first, then .tga
        std::string base = std::string(path).substr(0, std::string(path).rfind('.'));
        TextureData tex_data;
        for (auto* ext : {".png", ".jpg", ".jpeg", ".bmp", ".tga"}) {
            std::string tex_path = base + ext;
            tex_data = load_texture(tex_path.c_str());
            if (tex_data.valid()) {
                log_add("Loaded texture: {} ({}x{})\n", tex_path, tex_data.width, tex_data.height);
                texture_pixels_ = std::move(tex_data.pixels);
                texture_width_ = tex_data.width;
                texture_height_ = tex_data.height;
                texture_loaded_ = true;
                break;
            }
        }
        // Also try "albedo" / "diffuse" texture alongside
        if (!texture_loaded_) {
            auto dir = std::string(path).substr(0, std::string(path).rfind('\\') + 1);
            for (auto* name : {"albedo.png", "albedo.jpg", "albedo.bmp", "albedo.tga",
                               "diffuse.png", "diffuse.jpg", "diffuse.bmp", "diffuse.tga",
                               "texture.png", "texture.jpg", "texture.bmp", "texture.tga"}) {
                std::string tex_path = dir + name;
                TextureData tex_data = load_texture(tex_path.c_str());
                if (tex_data.valid()) {
                    log_add("Loaded texture: {} ({}x{})\n", tex_path, tex_data.width, tex_data.height);
                    texture_pixels_ = std::move(tex_data.pixels);
                    texture_width_ = tex_data.width;
                    texture_height_ = tex_data.height;
                    texture_loaded_ = true;
                    break;
                }
            }
        }
        if (!texture_loaded_)
            log_add("No texture found alongside OBJ\n");
    }

    // If already activated, rebuild GPU resources
    if (mode_resources_ready_) {
        packed_clusters_.clear();
        frame_context_buffers_.clear();
        cmds_.clear();
        mode_resources_ready_ = false;
        build_gpu_resources();
    }


    return true;
}

void DebugViewerMode::generate_lod() {
    vkDeviceWaitIdle((VkDevice)vk::device());
    try {
        vm_.build(mesh_);
    } catch (const std::exception& error) {
        model_loaded_ = false;
        log_add("FAILED to build virtual mesh: {}\n", error.what());
        return;
    }
    model_loaded_ = true;

    // Build CPU BVH from cluster bounds for intersection test visualization
    std::vector<CpuBounds> cluster_bounds;
    for (auto& c : vm_.clusters) {
        CpuBounds b;
        vec3 cmin = c.sphere_bounds.center - vec3{c.sphere_bounds.radius, c.sphere_bounds.radius, c.sphere_bounds.radius};
        vec3 cmax = c.sphere_bounds.center + vec3{c.sphere_bounds.radius, c.sphere_bounds.radius, c.sphere_bounds.radius};
        b.b_min = cmin; b.b_max = cmax;
        cluster_bounds.push_back(b);
    }
    cpu_bvh_.build(cluster_bounds, cluster_bvh_depth_);

    // Build triangle BVH from mesh for ray intersection stats
    std::vector<u32> tri_depths;
    tri_bvh_.build_from_mesh(mesh_.positions, mesh_.indices, tri_depths);
    log_add("TriBVH: {} nodes, {} leaves, {} leaf tris, max depth {}\n",
            tri_bvh_.total_nodes(), tri_bvh_.leaf_nodes(),
            tri_bvh_.triangle_count(), tri_bvh_.max_depth());

    // Per-cluster BVH intersection stats via ray cast through triangle BVH
    cluster_bounds_test_count_.resize(vm_.clusters.size());
    cluster_tri_test_count_.resize(vm_.clusters.size());
    max_bounds_test_ = 0; max_tri_test_ = 0;
    for (u32 ci = 0; ci < (u32)vm_.clusters.size(); ci++) {
        auto& cluster = vm_.clusters[ci];
        u32 bounds_ct = 0, tri_ct = 0;
        if (cluster.indexes.size() >= 3) {
            u32 i0 = cluster.indexes[0], i1 = cluster.indexes[1], i2 = cluster.indexes[2];
            vec3 v0 = cluster.verts[i0];
            vec3 v1 = cluster.verts[i1];
            vec3 v2 = cluster.verts[i2];
            vec3 centroid = (v0 + v1 + v2) * (1.f / 3.f);
            vec3 n = normalize(cross(v1 - v0, v2 - v0));
            vec3 origin = centroid - n * 100.f;
            vec3 dir = n;
            CpuRay ray(origin, dir);
            auto stats = tri_bvh_.ray_intersect(ray, 0.f, 200.f);
            bounds_ct = stats.bounds_test_count;
            tri_ct = stats.triangle_test_count;
        }
        cluster_bounds_test_count_[ci] = bounds_ct;
        cluster_tri_test_count_[ci] = tri_ct;
        if (bounds_ct > max_bounds_test_) max_bounds_test_ = bounds_ct;
        if (tri_ct > max_tri_test_) max_tri_test_ = tri_ct;
    }
    max_bounds_test_ = max_bounds_test_ > 0 ? max_bounds_test_ : 1;
    max_tri_test_ = max_tri_test_ > 0 ? max_tri_test_ : 1;
    bvh_built_ = true;
    log_add("BVH: {} nodes, {} leaves, max depth {}, max_bounds_test {}, max_tri_test {}\n",
            cpu_bvh_.total_nodes(), cpu_bvh_.leaf_nodes(),
            cpu_bvh_.max_depth(), max_bounds_test_, max_tri_test_);

    lod_generated_ = true;
    level_ = 0;
    view_mode_ = 1;
    build_gpu_resources();
    const char* path = model_path_.c_str();
    // Auto-generate LOD txt file in asset folder for LOD Viewer
    {
        std::string obj_path(path);
        std::string base_name = obj_path.substr(obj_path.find_last_of("/\\") + 1);
        base_name = base_name.substr(0, base_name.find_last_of('.'));
        std::string txt_path = "program/asset/" + base_name + ".txt";
        pack_and_save_lod_txt(txt_path.c_str());
    }

}

void DebugViewerMode::on_activated() {
    if (mode_resources_ready_) {
        vk::update_bindless_descriptors(
            0,
            frame_context_buffers_.data(),
            frame_context_buffers_.size()
        );
        vk::update_bindless_descriptors(
            vk::num_swapchain_image(),
            packed_clusters_.data(),
            packed_clusters_.size()
        );
        window_->disable_cursor();
        return;
    }

    if (model_loaded_) {
        build_gpu_resources();
    }
}

void DebugViewerMode::build_gpu_resources() {
    mode_resources_ready_ = false;
    Timer timer;
    timer.reset();

    packed_clusters_.clear();
    for (u32 ci = 0; ci < (u32)vm_.clusters.size(); ci++) {
        auto& cluster = vm_.clusters[ci];
        std::vector<u32> packed_data;
        packed_data.push_back((u32)cluster.indexes.size() / 3);
        packed_data.push_back((u32)cluster.verts.size());
        packed_data.push_back(cluster.group_id);
        packed_data.push_back(cluster.mip_level);

        // BVH depth for this cluster (view_mode 4 heatmap)
        u32 bvh_depth = bvh_built_ && ci < cluster_bvh_depth_.size() ? cluster_bvh_depth_[ci] : 0;
        packed_data.push_back(bvh_depth);

        // BVH intersection stats (view_mode 5 / 6 heatmaps)
        u32 bounds_ct = bvh_built_ && ci < cluster_bounds_test_count_.size() ? cluster_bounds_test_count_[ci] : 0;
        u32 tri_ct = bvh_built_ && ci < cluster_tri_test_count_.size() ? cluster_tri_test_count_[ci] : 0;
        packed_data.push_back(bounds_ct);
        packed_data.push_back(tri_ct);

        packed_data.push_back(as_uint(cluster.sphere_bounds.center.x));
        packed_data.push_back(as_uint(cluster.sphere_bounds.center.y));
        packed_data.push_back(as_uint(cluster.sphere_bounds.center.z));
        packed_data.push_back(as_uint(cluster.sphere_bounds.radius));

        for (u32 i = 0; i < cluster.indexes.size() / 3; i++) {
            u32 i0 = cluster.indexes[i * 3];
            u32 i1 = cluster.indexes[i * 3 + 1];
            u32 i2 = cluster.indexes[i * 3 + 2];
            assert(i0 < 256 && i1 < 256 && i2 < 256);
            u32 packed_tri = (i0 | (i1 << 8) | (i2 << 16));
            packed_data.push_back(packed_tri);
        }
        for (u32 i = 0; i < cluster.verts.size(); i++) {
            packed_data.push_back(as_uint(cluster.verts[i].x));
            packed_data.push_back(as_uint(cluster.verts[i].y));
            packed_data.push_back(as_uint(cluster.verts[i].z));
            // UV data: pack as uints (float bits)
            f32 u = i < cluster.verts_uv.size() ? cluster.verts_uv[i].x : 0.f;
            f32 v = i < cluster.verts_uv.size() ? cluster.verts_uv[i].y : 0.f;
            packed_data.push_back(as_uint(u));
            packed_data.push_back(as_uint(v));
        }
        std::vector<u32> t(cluster.indexes.size());
        for (u32 i : cluster.external_edges) t[i] = 1;
        for (u32 x : t) packed_data.push_back(x);

        auto cluster_buffer = Buffer::from_iter(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer,
                .memory_usage = MemoryUsage::Upload
            },
            packed_data
        ).unwrap();
        packed_clusters_.push_back(cluster_buffer);
    }

    // Upload texture to GPU with mipmap generation (matching MiniEngine pipeline)
    if (texture_loaded_ && !texture_pixels_.empty()) {
        // Use only the base level for broad Vulkan compatibility.
        u32 mip_levels = 1;

        auto img_result = vk::create_image2d(vk::ImageDesc2D{
            .width = texture_width_,
            .height = texture_height_,
            .format = vk::Format::R8G8B8A8_UNORM,
            .usage = vk::ImageUsage::Sampled | vk::ImageUsage::TransferDst | vk::ImageUsage::TransferSrc,
            .mip_levels = mip_levels
        });
        if (img_result.is_ok()) {
            texture_image_ = img_result.unwrap();
            auto staging = vk::Buffer::from_raw(
                vk::BufferAllocateInfo{
                    .buffer_usage = vk::BufferUsage::TransferSrc,
                    .memory_usage = vk::MemoryUsage::Upload
                },
                texture_pixels_.data(),
                (u64)texture_pixels_.size(),
                1
            ).unwrap();

            auto upload_cmd = vk::CommandBuffer::new_(cmd_allocator_).unwrap()
                .begin(vk::CommandBufferUsage::OneTimeSubmit).unwrap();

            // Transition all mips: Undefined -> TransferDst
            upload_cmd = upload_cmd.pipeline_barrier(vk::Dependency{
                .image_barriers = {vk::ImageBarrier{
                    .image = texture_image_,
                    .src_stage = vk::PipelineStage::TOP_OF_PIPE,
                    .dst_stage = vk::PipelineStage::TRANSFER,
                    .new_layout = vk::ImageLayout::TransferDstOptimal,
                    .sub_range = Some(ImageSubRange{.base_mip_level = 0, .level_count = mip_levels}),
                }}
            });

            // Copy level 0 from staging buffer
            {
                VkBufferImageCopy region = {};
                region.bufferOffset = 0;
                region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                region.imageSubresource.mipLevel = 0;
                region.imageSubresource.layerCount = 1;
                region.imageExtent.width = texture_width_;
                region.imageExtent.height = texture_height_;
                region.imageExtent.depth = 1;
                vkCmdCopyBufferToImage(
                    (VkCommandBuffer)upload_cmd.handle,
                    (VkBuffer)staging.handle,
                    (VkImage)texture_image_.handle,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    1, &region);
            }

            // Generate mip chain via blits (matching MiniEngine's GenerateMips approach)
            i32 mip_w = (i32)texture_width_;
            i32 mip_h = (i32)texture_height_;
            for (u32 mip = 1; mip < mip_levels; mip++) {
                i32 next_w = mip_w > 1 ? mip_w / 2 : 1;
                i32 next_h = mip_h > 1 ? mip_h / 2 : 1;

                // Transition src mip (mip-1): TransferDst -> TransferSrc
                upload_cmd = upload_cmd.pipeline_barrier(vk::Dependency{
                    .image_barriers = {vk::ImageBarrier{
                        .image = texture_image_,
                        .src_stage = vk::PipelineStage::TRANSFER,
                        .src_access = vk::AccessFlag::TRANSFER_WRITE,
                        .dst_stage = vk::PipelineStage::TRANSFER,
                        .dst_access = vk::AccessFlag::TRANSFER_READ,
                        .old_layout = vk::ImageLayout::TransferDstOptimal,
                        .new_layout = vk::ImageLayout::TransferSrcOptimal,
                        .sub_range = Some(ImageSubRange{.base_mip_level = mip - 1, .level_count = 1}),
                    }}
                });

                VkImageBlit blit = {};
                blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                blit.srcSubresource.mipLevel = mip - 1;
                blit.srcSubresource.layerCount = 1;
                blit.srcOffsets[1] = {mip_w, mip_h, 1};
                blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                blit.dstSubresource.mipLevel = mip;
                blit.dstSubresource.layerCount = 1;
                blit.dstOffsets[1] = {next_w, next_h, 1};
                vkCmdBlitImage(
                    (VkCommandBuffer)upload_cmd.handle,
                    (VkImage)texture_image_.handle,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    (VkImage)texture_image_.handle,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    1, &blit, VK_FILTER_LINEAR);

                // Transition src mip back: TransferSrc -> ShaderReadOnly
                upload_cmd = upload_cmd.pipeline_barrier(vk::Dependency{
                    .image_barriers = {vk::ImageBarrier{
                        .image = texture_image_,
                        .src_stage = vk::PipelineStage::TRANSFER,
                        .src_access = vk::AccessFlag::TRANSFER_READ,
                        .dst_stage = vk::PipelineStage::FRAGMENT_SHADER,
                        .dst_access = vk::AccessFlag::SHADER_READ,
                        .old_layout = vk::ImageLayout::TransferSrcOptimal,
                        .new_layout = vk::ImageLayout::ShaderReadOnlyOptimal,
                        .sub_range = Some(ImageSubRange{.base_mip_level = mip - 1, .level_count = 1}),
                    }}
                });

                mip_w = next_w;
                mip_h = next_h;
            }

            // Transition last mip: TransferDst -> ShaderReadOnly
            upload_cmd = upload_cmd.pipeline_barrier(vk::Dependency{
                .image_barriers = {vk::ImageBarrier{
                    .image = texture_image_,
                    .src_stage = vk::PipelineStage::TRANSFER,
                    .src_access = vk::AccessFlag::TRANSFER_WRITE,
                    .dst_stage = vk::PipelineStage::FRAGMENT_SHADER,
                    .dst_access = vk::AccessFlag::SHADER_READ,
                    .old_layout = vk::ImageLayout::TransferDstOptimal,
                    .new_layout = vk::ImageLayout::ShaderReadOnlyOptimal,
                    .sub_range = Some(ImageSubRange{.base_mip_level = mip_levels - 1, .level_count = 1}),
                }}
            });

            upload_cmd = upload_cmd.build().unwrap();

            if (!upload_fence_.handle) {
                upload_fence_ = vk::create_fence(false).unwrap();
            }
            vk::queue_submit(
                vk::SubmitInfo{.command_buffers = {upload_cmd}},
                upload_fence_
            );
            vk::wait_for_fence(upload_fence_);
            vk::reset_fence(upload_fence_);

            // Create image view covering all mip levels
            auto view_result = texture_image_.view(vk::ImageViewDesc{
                .format = vk::Format::R8G8B8A8_UNORM,
                .mip_level = 0,
                .level_count = mip_levels
            });
            if (view_result.is_ok()) {
                texture_view_ = view_result.unwrap();
            }

            create_texture_sampler_and_bind();

            log_add("Texture uploaded to GPU ({}x{}) with {} mips\n",
                    texture_width_, texture_height_, mip_levels);
        }
    }

    std::vector<std::pair<u32, u32>> id(vk::num_swapchain_image());
    for (u32 i = 0; i < vk::num_swapchain_image(); i++) {
        id[i] = {i, vk::num_swapchain_image()};
    }

    frame_context_buffers_.resize(vk::num_swapchain_image());
    for (auto& buffer : frame_context_buffers_) {
        buffer = Buffer::from_raw(
            BufferAllocateInfo{
                .buffer_usage = BufferUsage::StorageBuffer,
                .memory_usage = MemoryUsage::Upload,
            },
            nullptr,
            sizeof(FrameContext),
            0
        ).unwrap();
    }

    vk::update_bindless_descriptors(
        0,
        frame_context_buffers_.data(),
        frame_context_buffers_.size()
    );
    vk::update_bindless_descriptors(
        vk::num_swapchain_image(),
        packed_clusters_.data(),
        packed_clusters_.size()
    );

    pipeline_ = GraphicsPipeline::new_()
        .render_pass(RenderingCreateInfo{
            .color_attachment_formats = {vk::swapchain_image_format()},
            .depth_attachment_format = Format::D32_SFLOAT
        })
        .push_constant_size(8)
        .input_assembly_state(PrimitiveTopology::TriangleList)
        .vertex_shader(ShaderModule::from_file("shader/debug_viewer_vert.spv").unwrap())
        .viewport_state(ViewportState::Default({Viewport::dimension((f32)width_, (f32)height_)}))
        .depth_stencil_state(DepthStencilState::reverse_z_test())
        .fragment_shader(ShaderModule::from_file("shader/debug_viewer_frag.spv").unwrap())
        .dynamic_state({DynamicState::Viewport})
        .build().unwrap();

    depth_buffer_ = Image::AttachmentImage(
        width_, height_,
        Format::D32_SFLOAT,
        ImageUsage::DepthStencilAttachment
    ).unwrap();

    cmds_.clear();
    cmds_.resize(vk::num_swapchain_image());

    for (u32 i = 0; i < vk::num_swapchain_image(); i++) {
        std::pair<u32, u32> ctx = id[i];
        cmds_[i] = CommandBuffer::new_(cmd_allocator_).unwrap()
            .begin(CommandBufferUsage::SimultaneousUse).unwrap()
            .pipeline_barrier(Dependency{
                .image_barriers = {ImageBarrier{
                    .image = vk::swapchain_image(i),
                    .dst_stage = PipelineStage::COLOR_ATTACHMENT_OUTPUT,
                    .dst_access = AccessFlag::COLOR_ATTACHMENT_WRITE,
                    .new_layout = ImageLayout::AttachmentOptimal,
                }}
            })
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
            .push_constant(pipeline_.pipeline_layout, 8, &ctx)
            .bind_graphics_pipeline(pipeline_.handle)
            .bind_descriptor_sets(PipelineBindPoint::Graphics, pipeline_.pipeline_layout, 0, vk::bindless_buffer_set())
            .bind_descriptor_sets(PipelineBindPoint::Graphics, pipeline_.pipeline_layout, 1, vk::bindless_image_set())
            .set_viewport({Viewport::dimension((f32)width_, (f32)height_)})
            .draw(128 * 3, (u32)vm_.clusters.size(), 0, 0)
            .end_rendering()
            .build().unwrap();
    }

    for (u32 i = 0; i < 3; i++) {
        sync_[i].acq_img = vk::create_semaphore().unwrap();
        sync_[i].cmd_exec = vk::create_semaphore().unwrap();
        sync_[i].cpu_wait_cmd = vk::create_fence(true).unwrap();
    }

    mode_resources_ready_ = true;

    window_->disable_cursor();

    log_add("DebugViewer init: {} us\n", timer.us());
}

void DebugViewerMode::create_texture_sampler_and_bind() {
    // Clean up old sampler if any
    // (texture_image_/texture_view_ lifecycle handled by load_model/build_gpu_resources)

    // Create sampler with current settings
    auto sampler_result = vk::create_sampler(vk::SamplerDesc{
        .linear_filter = texture_filter_ != 0,
        .repeat_address = texture_address_ != 0,
        .max_anisotropy = texture_filter_ != 0 ? 8.0f : 0.0f
    });
    if (sampler_result.is_ok()) {
        texture_sampler_ = sampler_result.unwrap();
    }

    // Re-bind to bindless image set at index 0
    if (texture_view_.handle) {
        vk::CombinedImageSampler cis{
            .sampler = &texture_sampler_,
            .image_view = &texture_view_
        };
        vk::update_bindless_descriptors(0, cis);
    }
}

void DebugViewerMode::upload_texture_to_gpu() {
    if (texture_pixels_.empty()) return;

    u32 mip_levels = 1;
    {
        u32 max_dim = texture_width_ > texture_height_ ? texture_width_ : texture_height_;
        while (max_dim > 1) { max_dim >>= 1; mip_levels++; }
    }

    auto img_result = vk::create_image2d(vk::ImageDesc2D{
        .width = texture_width_,
        .height = texture_height_,
        .format = vk::Format::R8G8B8A8_UNORM,
        .usage = vk::ImageUsage::Sampled | vk::ImageUsage::TransferDst | vk::ImageUsage::TransferSrc,
        .mip_levels = mip_levels
    });
    if (!img_result.is_ok()) return;
    texture_image_ = img_result.unwrap();

    auto staging = vk::Buffer::from_raw(
        vk::BufferAllocateInfo{
            .buffer_usage = vk::BufferUsage::TransferSrc,
            .memory_usage = vk::MemoryUsage::Upload
        },
        texture_pixels_.data(),
        (u64)texture_pixels_.size(),
        1
    ).unwrap();

    auto cmd = vk::CommandBuffer::new_(cmd_allocator_).unwrap()
        .begin(vk::CommandBufferUsage::OneTimeSubmit).unwrap()
        .pipeline_barrier(vk::Dependency{
            .image_barriers = {vk::ImageBarrier{
                .image = texture_image_,
                .src_stage = vk::PipelineStage::TOP_OF_PIPE,
                .dst_stage = vk::PipelineStage::TRANSFER,
                .new_layout = vk::ImageLayout::TransferDstOptimal,
                .sub_range = Some(ImageSubRange{.base_mip_level = 0, .level_count = mip_levels}),
            }}
        });

    VkBufferImageCopy region = {};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {texture_width_, texture_height_, 1};
    vkCmdCopyBufferToImage(
        (VkCommandBuffer)cmd.handle,
        (VkBuffer)staging.handle,
        (VkImage)texture_image_.handle,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region);

    // Generate mip chain
    i32 mip_w = (i32)texture_width_;
    i32 mip_h = (i32)texture_height_;
    for (u32 mip = 1; mip < mip_levels; mip++) {
        i32 next_w = mip_w > 1 ? mip_w / 2 : 1;
        i32 next_h = mip_h > 1 ? mip_h / 2 : 1;

        cmd = cmd.pipeline_barrier(vk::Dependency{
            .image_barriers = {vk::ImageBarrier{
                .image = texture_image_,
                .src_stage = vk::PipelineStage::TRANSFER,
                .src_access = vk::AccessFlag::TRANSFER_WRITE,
                .dst_stage = vk::PipelineStage::TRANSFER,
                .dst_access = vk::AccessFlag::TRANSFER_READ,
                .old_layout = vk::ImageLayout::TransferDstOptimal,
                .new_layout = vk::ImageLayout::TransferSrcOptimal,
                .sub_range = Some(ImageSubRange{.base_mip_level = mip - 1, .level_count = 1}),
            }}
        });

        VkImageBlit blit = {};
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.mipLevel = mip - 1;
        blit.srcSubresource.layerCount = 1;
        blit.srcOffsets[1] = {mip_w, mip_h, 1};
        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.mipLevel = mip;
        blit.dstSubresource.layerCount = 1;
        blit.dstOffsets[1] = {next_w, next_h, 1};
        vkCmdBlitImage(
            (VkCommandBuffer)cmd.handle,
            (VkImage)texture_image_.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            (VkImage)texture_image_.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1, &blit, VK_FILTER_LINEAR);

        cmd = cmd.pipeline_barrier(vk::Dependency{
            .image_barriers = {vk::ImageBarrier{
                .image = texture_image_,
                .src_stage = vk::PipelineStage::TRANSFER,
                .src_access = vk::AccessFlag::TRANSFER_READ,
                .dst_stage = vk::PipelineStage::FRAGMENT_SHADER,
                .dst_access = vk::AccessFlag::SHADER_READ,
                .old_layout = vk::ImageLayout::TransferSrcOptimal,
                .new_layout = vk::ImageLayout::ShaderReadOnlyOptimal,
                .sub_range = Some(ImageSubRange{.base_mip_level = mip - 1, .level_count = 1}),
            }}
        });
        mip_w = next_w; mip_h = next_h;
    }

    cmd = cmd.pipeline_barrier(vk::Dependency{
        .image_barriers = {vk::ImageBarrier{
            .image = texture_image_,
            .src_stage = vk::PipelineStage::TRANSFER,
            .src_access = vk::AccessFlag::TRANSFER_WRITE,
            .dst_stage = vk::PipelineStage::FRAGMENT_SHADER,
            .dst_access = vk::AccessFlag::SHADER_READ,
            .old_layout = vk::ImageLayout::TransferDstOptimal,
            .new_layout = vk::ImageLayout::ShaderReadOnlyOptimal,
            .sub_range = Some(ImageSubRange{.base_mip_level = mip_levels - 1, .level_count = 1}),
        }}
    }).build().unwrap();

    vk::queue_submit(vk::SubmitInfo{.command_buffers = {cmd}}, upload_fence_);
    vk::wait_for_fence(upload_fence_);
    vk::reset_fence(upload_fence_);

    auto view_result = texture_image_.view(vk::ImageViewDesc{
        .format = vk::Format::R8G8B8A8_UNORM,
        .mip_level = 0, .level_count = mip_levels
    });
    if (view_result.is_ok()) {
        texture_view_ = view_result.unwrap();
    }

    create_texture_sampler_and_bind();

    log_add("Texture uploaded to GPU ({}x{}) with {} mips\n",
            texture_width_, texture_height_, mip_levels);
}

void DebugViewerMode::on_deactivated() {
    window_->enable_cursor();
}

void DebugViewerMode::update_and_render() {
    if (!mode_resources_ready_ && !model_loaded_) {
        // No model loaded yet �?just render ImGui overlay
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
    f32 tick_time = frame_timer.us() / 1000000.f;
    frame_timer.reset();

    ImGuiIO& io = ImGui::GetIO();

    // Camera movement �?only when ImGui isn't capturing keyboard
    if (!io.WantCaptureKeyboard) {
        if (window_->is_key_down('W')) camera_.move_front(tick_time);
        if (window_->is_key_down('S')) camera_.move_front(-tick_time);
        if (window_->is_key_down('A')) camera_.move_right(-tick_time);
        if (window_->is_key_down('D')) camera_.move_right(tick_time);
    }

    // View controls �?always process even when ImGui panel is focused
    if (lod_generated_ && window_->is_key_pressed_this_frame('J')) view_mode_ = (view_mode_ + 8 - 1) % 8;
    if (lod_generated_ && window_->is_key_pressed_this_frame('K')) view_mode_ = (view_mode_ + 1) % 8;
    if (lod_generated_ && window_->is_key_pressed_this_frame('U')) level_ = (level_ + vm_.num_mip_level - 1) % vm_.num_mip_level;
    if (lod_generated_ && window_->is_key_pressed_this_frame('I')) level_ = (level_ + 1) % vm_.num_mip_level;
    if (lod_generated_ && window_->is_key_pressed_this_frame('L')) display_ext_edge_ ^= 1;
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

    // Mouse camera rotation �?only when ImGui isn't capturing mouse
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

    FrameContext fc{vp_mat, view_mode_, level_, display_ext_edge_,
                    cpu_bvh_.max_depth(), max_bounds_test_, max_tri_test_, compute_uv_};
    frame_context_buffers_[swapchain_idx].update(&fc, sizeof(FrameContext));

    // Submit 3D rendering
    vk::queue_submit(
        SubmitInfo{
            .waiting = {sync_[frame_idx_].acq_img},
            .command_buffers = {cmds_[swapchain_idx]},
            .signal = {sync_[frame_idx_].cmd_exec}
        },
        sync_[frame_idx_].cpu_wait_cmd
    );

    // Record and submit ImGui overlay + present
    vk::wait_for_fence(sync_[frame_idx_].cpu_wait_cmd);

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
            .signal = {overlay_complete_sem_},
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

void DebugViewerMode::render_imgui() {
    if (!model_loaded_) {
        ImGui::Text("No model loaded.");
        ImGui::Text("Select an OBJ file to render.");
        return;
    }

    if (!lod_generated_) {
        ImGui::Text("Original model (no LOD generated)");
        if (ImGui::Button("Debug / Generate LOD")) generate_lod();
    }
    ImGui::BeginDisabled(!lod_generated_);
    ImGui::Text("View Mode:");
    const char* modes[] = {"Triangle", "Cluster", "Group", "Sphere", "BVH Depth",
                           "Bounds Tests", "Tri Tests", "Texture"};
    if (ImGui::BeginCombo("##viewmode", modes[view_mode_])) {
        for (int i = 0; i < 8; i++) {
            if (ImGui::Selectable(modes[i], (u32)i == view_mode_)) {
                view_mode_ = i;
            }
        }
        ImGui::EndCombo();
    }

    if (bvh_built_) {
        ImGui::Text("BVH: %u nodes, max depth %u",
                    cpu_bvh_.total_nodes(), cpu_bvh_.max_depth());
        ImGui::Text("TriBVH: %u nodes, %u leaf tris",
                    tri_bvh_.total_nodes(), tri_bvh_.triangle_count());
        ImGui::Text("Max Bounds Tests: %u, Max Tri Tests: %u",
                    max_bounds_test_, max_tri_test_);
    }

    int lvl = (int)level_;
    ImGui::SliderInt("Mip Level", &lvl, 0, (int)vm_.num_mip_level - 1);
    level_ = (u32)lvl;

    ImGui::Checkbox("Ext Edges", (bool*)&display_ext_edge_);

    ImGui::EndDisabled();

    // Texture / Sampler settings (Chord-inspired controls)
    ImGui::Separator();
    ImGui::Text("Texture Sampler:");
    ImGui::Checkbox("Compute UV (Spherical)", (bool*)&compute_uv_);
    {
        const char* filter_modes[] = {"Nearest (Point)", "Linear + Aniso 8x"};
        int filter = (int)texture_filter_;
        if (ImGui::Combo("Filter", &filter, filter_modes, 2)) {
            texture_filter_ = (u32)filter;
            create_texture_sampler_and_bind();
        }
        const char* addr_modes[] = {"Clamp Edge", "Repeat"};
        int addr = (int)texture_address_;
        if (ImGui::Combo("Address", &addr, addr_modes, 2)) {
            texture_address_ = (u32)addr;
            create_texture_sampler_and_bind();
        }
    }
    if (texture_loaded_) {
        ImGui::Text("Tex: %ux%u", texture_width_, texture_height_);
    } else {
        ImGui::Text("Tex: fallback (1x1 white)");
    }

    // Texture file picker (MYvlukan approach: runtime user selection)
    if (ImGui::Button("Load Texture...")) {
        char filename[MAX_PATH] = "";
        OPENFILENAMEA ofn = {};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = (HWND)window_->get_native_handle();
        ofn.lpstrFilter =
            "Image Files\0*.png;*.jpg;*.jpeg;*.bmp;*.tga\0"
            "PNG\0*.png\0"
            "JPEG\0*.jpg;*.jpeg\0"
            "BMP\0*.bmp\0"
            "TGA\0*.tga\0"
            "All Files\0*.*\0";
        ofn.lpstrFile = filename;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        ofn.lpstrInitialDir = nullptr;
        if (GetOpenFileNameA(&ofn)) {
            TextureData tex_data = load_texture(filename);
            if (tex_data.valid()) {
                texture_pixels_ = std::move(tex_data.pixels);
                texture_width_ = tex_data.width;
                texture_height_ = tex_data.height;
                texture_loaded_ = true;
                upload_texture_to_gpu();
                log_add("Loaded texture: {} ({}x{})\n",
                        filename, texture_width_, texture_height_);
            }
        }
    }

    ImGui::Separator();
    ImGui::Text("Camera:");
    ImGui::SliderFloat("Move Speed", &camera_.move_speed, 0.1f, 50.0f, "%.1f");
    ImGui::SliderFloat("Rotate Speed", &camera_.rotate_speed, 0.01f, 0.5f, "%.2f");

    ImGui::Separator();
    ImGui::Text("Controls: WASD=move, Mouse=look");
    ImGui::Text("J/K=view mode, U/I=level, L=edges");
    ImGui::Text("B=toggle cursor lock");
}

void DebugViewerMode::pack_and_save_lod_txt(const char* output_path) {
    if (!model_loaded_) {
        log_add("No model loaded. Cannot generate LOD txt.\n");
        return;
    }

    Timer timer;
    timer.reset();

    // Pack virtual mesh data in the format expected by LODViewer
    std::vector<u32> packed_data;
    packed_data.clear();

    // Header: [num_clusters, 0, group_data_ofs, 0]
    packed_data.push_back((u32)vm_.clusters.size());
    packed_data.push_back(0);
    packed_data.push_back(0);  // will patch with group data offset
    packed_data.push_back(0);

    // Per-cluster data (16 u32s per cluster)
    for (auto& cluster : vm_.clusters) {
        packed_data.push_back((u32)cluster.verts.size());       // num vert
        packed_data.push_back(0);                                 // vert data ofs (patch later)
        packed_data.push_back((u32)cluster.indexes.size() / 3); // num tri
        packed_data.push_back(0);                                 // tri data ofs (patch later)

        // LOD bounds
        packed_data.push_back(as_uint(cluster.lod_bounds.center.x));
        packed_data.push_back(as_uint(cluster.lod_bounds.center.y));
        packed_data.push_back(as_uint(cluster.lod_bounds.center.z));
        packed_data.push_back(as_uint(cluster.lod_bounds.radius));

        // Parent LOD bounds (from cluster group)
        Sphere parent_lod_bounds = vm_.cluster_groups[cluster.group_id].lod_bounds;
        f32 max_parent_lod_error = vm_.cluster_groups[cluster.group_id].max_parent_lod_error;
        packed_data.push_back(as_uint(parent_lod_bounds.center.x));
        packed_data.push_back(as_uint(parent_lod_bounds.center.y));
        packed_data.push_back(as_uint(parent_lod_bounds.center.z));
        packed_data.push_back(as_uint(parent_lod_bounds.radius));

        packed_data.push_back(as_uint(cluster.lod_error));
        packed_data.push_back(as_uint(max_parent_lod_error));
        packed_data.push_back(cluster.group_id);
        packed_data.push_back(cluster.mip_level);
    }

    // Patch group data offset
    packed_data[2] = (u32)packed_data.size();

    // Cluster group data (8 u32s per group)
    for (auto& group : vm_.cluster_groups) {
        packed_data.push_back((u32)group.clusters.size());  // num clusters in group
        packed_data.push_back(0);                             // cluster data ofs (patch later)
        packed_data.push_back(as_uint(group.max_parent_lod_error));
        packed_data.push_back(0);                             // padding

        packed_data.push_back(as_uint(group.lod_bounds.center.x));
        packed_data.push_back(as_uint(group.lod_bounds.center.y));
        packed_data.push_back(as_uint(group.lod_bounds.center.z));
        packed_data.push_back(as_uint(group.lod_bounds.radius));
    }

    // Write vertex data and triangle data, patch offsets
    for (u32 i = 0; i < (u32)vm_.clusters.size(); i++) {
        auto& cluster = vm_.clusters[i];
        u32 ofs = 4 + 16 * i;

        // Patch vertex data offset
        packed_data[ofs + 1] = (u32)packed_data.size();
        for (vec3 p : cluster.verts) {
            packed_data.push_back(as_uint(p.x));
            packed_data.push_back(as_uint(p.y));
            packed_data.push_back(as_uint(p.z));
        }

        // Patch triangle data offset
        packed_data[ofs + 3] = (u32)packed_data.size();
        for (u32 t = 0; t < cluster.indexes.size() / 3; t++) {
            u32 i0 = cluster.indexes[t * 3];
            u32 i1 = cluster.indexes[t * 3 + 1];
            u32 i2 = cluster.indexes[t * 3 + 2];
            assert(i0 < 256 && i1 < 256 && i2 < 256);
            u32 packed_tri = (i0 | (i1 << 8) | (i2 << 16));
            packed_data.push_back(packed_tri);
        }
    }

    // Patch cluster group offsets
    for (u32 i = 0; i < (u32)vm_.cluster_groups.size(); i++) {
        auto& group = vm_.cluster_groups[i];
        u32 ofs = packed_data[2] + 8 * i;
        packed_data[ofs + 1] = (u32)packed_data.size();
        for (u32 x : group.clusters) {
            packed_data.push_back(x);
        }
    }

    log_add("Packing: {} bytes, time: {} us\n", packed_data.size() * 4, timer.us());

    // Write to file
    timer.reset();
    std::ofstream file(output_path, std::ios::out | std::ios::binary);
    if (!file.is_open()) {
        log_add("FAILED to open output file: {}\n", output_path);
        return;
    }
    file.write((char*)packed_data.data(), packed_data.size() * sizeof(u32));
    file.close();
    log_add("Written to: {}, {} us\n", output_path, timer.us());
}

void DebugViewerMode::cleanup() {
    mode_resources_ready_ = false;
}
