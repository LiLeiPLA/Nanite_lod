#pragma once
#include "../util/types.h"
#include "error.h"
#include "../rlib/result.h"
#include <vector>

using namespace vk;

namespace vk {

    enum class QueryType {
        Occlusion = 0,
        PipelineStatistics = 1,
        Timestamp = 2
    };

    struct PipelineStatistics {
        u32 flags = 0;

        static const u32 InputAssemblyVertices = 0x00000001;
        static const u32 InputAssemblyPrimitives = 0x00000002;
        static const u32 VertexShaderInvocations = 0x00000004;
        static const u32 GeometryShaderInvocations = 0x00000008;
        static const u32 GeometryShaderPrimitives = 0x00000010;
        static const u32 ClippingInvocations = 0x00000020;
        static const u32 ClippingPrimitives = 0x00000040;
        static const u32 FragmentShaderInvocations = 0x00000080;
        static const u32 TessellationControlShaderPatches = 0x00000100;
        static const u32 TessellationEvaluationShaderInvocations = 0x00000200;
        static const u32 ComputeShaderInvocations = 0x00000400;
    };

    struct QueryPoolCreateInfo {
        QueryType query_type;
        u32 query_count;
        PipelineStatistics pipeline_statistics;

    };

    struct QueryPool {
        u64 handle;
        QueryType query_type;
        u32 query_count;

        static auto new_(QueryPoolCreateInfo create_info) -> Result<QueryPool, Error>;
    };

    // ʱ�����ѯ��غ���
    void write_timestamp(u64 cmd, QueryPool query_pool, u32 query_index, u32 pipeline_stage);
    bool get_query_results(QueryPool query_pool, u32 first_query, u32 query_count, std::vector<u64>& data);
    f32 get_timestamp_period();
    void reset_query_pool(u64 cmd, QueryPool query_pool, u32 first_query, u32 query_count);

} // namespace vk