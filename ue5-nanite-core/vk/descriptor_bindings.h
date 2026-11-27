#pragma once
#include "buffer/buffer.h"
#include "image/image_view.h"
#include "sampler.h"
#include "descriptor_set.h"

namespace vk{

/// Pair of Vulkan sampler and image view written as one descriptor.
struct CombinedImageSampler{
    Sampler* sampler;
    ImageView* image_view;
};

/// Updates bindless descriptor slots without changing descriptor layout.
void update_bindless_descriptors(u32 idx,Buffer buffer);
/// Updates bindless descriptor slots without changing descriptor layout.
void update_bindless_descriptors(u32 idx,Buffer* buffer,u32 buffer_count);
// /// Updates bindless descriptor slots without changing descriptor layout.
void update_bindless_descriptors(u32 idx,ImageView imgv);
// /// Updates bindless descriptor slots without changing descriptor layout.
void update_bindless_descriptors(u32 idx,ImageView* imgv,u32 imgv_count);

/// Updates bindless descriptor slots without changing descriptor layout.
void update_bindless_descriptors(u32 idx,CombinedImageSampler img_sampler);
/// Updates bindless descriptor slots without changing descriptor layout.
void update_bindless_descriptors(u32 idx,CombinedImageSampler* img_sampler,u32 img_sampler_count);

}