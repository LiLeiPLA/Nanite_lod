#pragma once
#include "../util/types.h"
#include "../rlib/result.h"//<result.h>
#include "error.h"

namespace vk{

struct SamplerDesc{
    bool unnorm_coord;
};

struct Sampler{
    u64 handle;
    bool unnorm_coord;
};

Result<Sampler,Error> create_sampler(SamplerDesc sampler_desc);

}