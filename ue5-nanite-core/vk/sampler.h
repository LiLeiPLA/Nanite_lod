#pragma once
#include "../util/types.h"
#include "../rlib/result.h"//<result.h>
#include "error.h"

namespace vk{

struct SamplerDesc{
    bool unnorm_coord = false;
    bool linear_filter = false;     // true = VK_FILTER_LINEAR, false = VK_FILTER_NEAREST
    bool repeat_address = false;    // true = VK_SAMPLER_ADDRESS_MODE_REPEAT, false = CLAMP_TO_BORDER
    f32 max_anisotropy = 0.0f;     // 0 = disabled, typical values: 4, 8, 16
};

struct Sampler{
    u64 handle;
    bool unnorm_coord;
};

Result<Sampler,Error> create_sampler(SamplerDesc sampler_desc);

}