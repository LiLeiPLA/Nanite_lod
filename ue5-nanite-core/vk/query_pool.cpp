#include "query_pool.h"
#include "vk_context.h"
#include <vulkan/vulkan.h>
#include <vector>

namespace {
    PFN_vkCmdResetQueryPool g_vkCmdResetQueryPoolFn = nullptr;
    PFN_vkCmdWriteTimestamp2 g_vkCmdWriteTimestamp2Fn = nullptr;
}

namespace vk {

    auto QueryPool::new_(QueryPoolCreateInfo create_info) -> Result<QueryPool, Error> {
        VkQueryPoolCreateInfo pool_info = {
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .queryType = (VkQueryType)create_info.query_type,
            .queryCount = create_info.query_count,
        };

        // ������ˮ��ͳ�Ʋ�ѯ�������ˮ��ͳ�Ʊ�־
        if (create_info.query_type == QueryType::PipelineStatistics) {
            VkQueryPipelineStatisticFlags stats_flags = 0;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::InputAssemblyVertices)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_VERTICES_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::InputAssemblyPrimitives)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::VertexShaderInvocations)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::GeometryShaderInvocations)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_INVOCATIONS_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::GeometryShaderPrimitives)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_PRIMITIVES_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::ClippingInvocations)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_CLIPPING_INVOCATIONS_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::ClippingPrimitives)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_CLIPPING_PRIMITIVES_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::FragmentShaderInvocations)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::TessellationControlShaderPatches)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_TESSELLATION_CONTROL_SHADER_PATCHES_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::TessellationEvaluationShaderInvocations)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_TESSELLATION_EVALUATION_SHADER_INVOCATIONS_BIT;
            if (create_info.pipeline_statistics.flags & PipelineStatistics::ComputeShaderInvocations)
                stats_flags |= VK_QUERY_PIPELINE_STATISTIC_COMPUTE_SHADER_INVOCATIONS_BIT;

            pool_info.pipelineStatistics = stats_flags;
        }
        else {
            // ���ڷ���ˮ��ͳ�Ʋ�ѯ�����뽫 pipelineStatistics ����Ϊ 0
            pool_info.pipelineStatistics = 0;
        }

        VkQueryPool vk_query_pool;
        auto res = vkCreateQueryPool((VkDevice)device(), &pool_info, nullptr, &vk_query_pool);
        if (res != VK_SUCCESS) {
            return Err(Error(res));
        }

        // ��ȡ����ָ��
        g_vkCmdResetQueryPoolFn = (PFN_vkCmdResetQueryPool)vkGetDeviceProcAddr((VkDevice)device(), "vkCmdResetQueryPool");
        g_vkCmdWriteTimestamp2Fn = (PFN_vkCmdWriteTimestamp2)vkGetDeviceProcAddr((VkDevice)device(), "vkCmdWriteTimestamp2");

        // ֻ��ʱ�����ѯ�ز���Ҫ���ò�ѯ
        if (create_info.query_type == QueryType::Timestamp && g_vkCmdResetQueryPoolFn) {
            // ����һ����ʱ�������
            VkCommandPoolCreateInfo pool_create_info = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                .queueFamilyIndex = queue_family(),
            };

            VkCommandPool temp_pool;
            auto pool_res = vkCreateCommandPool((VkDevice)device(), &pool_create_info, nullptr, &temp_pool);
            if (pool_res != VK_SUCCESS) {
                vkDestroyQueryPool((VkDevice)device(), vk_query_pool, nullptr);
                return Err(Error(pool_res));
            }

            VkCommandBufferAllocateInfo alloc_info = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = temp_pool,
                .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                .commandBufferCount = 1,
            };

            VkCommandBuffer cmd;
            auto alloc_res = vkAllocateCommandBuffers((VkDevice)device(), &alloc_info, &cmd);
            if (alloc_res != VK_SUCCESS) {
                vkDestroyCommandPool((VkDevice)device(), temp_pool, nullptr);
                vkDestroyQueryPool((VkDevice)device(), vk_query_pool, nullptr);
                return Err(Error(alloc_res));
            }

            VkCommandBufferBeginInfo begin_info = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
            };
            vkBeginCommandBuffer(cmd, &begin_info);
            g_vkCmdResetQueryPoolFn(cmd, vk_query_pool, 0, create_info.query_count);
            vkEndCommandBuffer(cmd);

            VkSubmitInfo submit_info = {
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                .commandBufferCount = 1,
                .pCommandBuffers = &cmd,
            };
            vkQueueSubmit((VkQueue)queue(), 1, &submit_info, VK_NULL_HANDLE);
            vkQueueWaitIdle((VkQueue)queue());

            vkFreeCommandBuffers((VkDevice)device(), temp_pool, 1, &cmd);
            vkDestroyCommandPool((VkDevice)device(), temp_pool, nullptr);
        }

        QueryPool query_pool = {
            .handle = (u64)vk_query_pool,
            .query_type = create_info.query_type,
            .query_count = create_info.query_count
        };

        return Ok(query_pool);
    }

    void write_timestamp(u64 cmd, QueryPool query_pool, u32 query_index, u32 pipeline_stage) {
        // ����ѯ�������Ƿ���ȷ
        if (query_pool.query_type != QueryType::Timestamp) {
            return; // ���߷��ش���
        }

        if (g_vkCmdWriteTimestamp2Fn) {
            g_vkCmdWriteTimestamp2Fn((VkCommandBuffer)cmd,
                (VkPipelineStageFlags2)pipeline_stage,
                (VkQueryPool)query_pool.handle,
                query_index);
        }
        else {
            // ���˵��ɵ�API�������Ҫ��
            vkCmdWriteTimestamp((VkCommandBuffer)cmd,
                (VkPipelineStageFlagBits)pipeline_stage,
                (VkQueryPool)query_pool.handle,
                query_index);
        }
    }

    bool get_query_results(QueryPool query_pool, u32 first_query, u32 query_count, std::vector<u64>& data) {
        data.resize(query_count);

        VkQueryResultFlags flags = VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT;
        VkResult res = vkGetQueryPoolResults(
            (VkDevice)device(),
            (VkQueryPool)query_pool.handle,
            first_query,
            query_count,
            query_count * sizeof(u64),
            data.data(),
            sizeof(u64),
            flags
        );

        return res == VK_SUCCESS;
    }

    f32 get_timestamp_period() {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties((VkPhysicalDevice)physical_device(), &properties);
        return properties.limits.timestampPeriod; // ����/����
    }

    void reset_query_pool(u64 cmd, QueryPool query_pool, u32 first_query, u32 query_count) {
        if (g_vkCmdResetQueryPoolFn) {
            g_vkCmdResetQueryPoolFn((VkCommandBuffer)cmd,
                (VkQueryPool)query_pool.handle,
                first_query,
                query_count);
        }
        else {
            // ���˵��ɵ�API�������Ҫ��
            vkCmdResetQueryPool((VkCommandBuffer)cmd,
                (VkQueryPool)query_pool.handle,
                first_query,
                query_count);
        }
    }

} // namespace vk