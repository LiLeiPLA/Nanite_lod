#include "sampler.h"
#include <vulkan/vulkan.h>
#include "vk_context.h"

namespace vk{

Result<Sampler,Error> create_sampler(SamplerDesc sampler_desc){
    Sampler sampler{
        .unnorm_coord=sampler_desc.unnorm_coord
    };
    VkFilter filter = sampler_desc.linear_filter ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    VkSamplerAddressMode addr = sampler_desc.repeat_address
        ? VK_SAMPLER_ADDRESS_MODE_REPEAT
        : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    VkSamplerCreateInfo vk_sampler_desc{
        .sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter=filter,
        .minFilter=filter,
        .mipmapMode=sampler_desc.linear_filter
            ? VK_SAMPLER_MIPMAP_MODE_LINEAR
            : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU=addr,
        .addressModeV=addr,
        .addressModeW=addr,
        .maxLod=sampler_desc.unnorm_coord?0:VK_LOD_CLAMP_NONE,
        .unnormalizedCoordinates=sampler_desc.unnorm_coord
    };
    if(sampler_desc.max_anisotropy > 0.0f){
        vk_sampler_desc.anisotropyEnable = VK_TRUE;
        vk_sampler_desc.maxAnisotropy = sampler_desc.max_anisotropy;
    }
    auto res=vkCreateSampler((VkDevice)device(),&vk_sampler_desc,nullptr,(VkSampler*)&sampler.handle);
    if(res) return Err(Error(res));
    return Ok(sampler);
}

}