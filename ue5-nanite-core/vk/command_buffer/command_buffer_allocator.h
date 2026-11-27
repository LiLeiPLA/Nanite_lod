#pragma once
#include "../../util/types.h"
#include "../error.h"
#include "../../rlib/result.h"//<result.h>

namespace vk{

struct CommandBufferAllocator{
    u64 handle;

    static auto new_()->Result<CommandBufferAllocator,Error>;
};

}