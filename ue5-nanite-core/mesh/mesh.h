#pragma once

#include "../Ue5NaniteExport.h"
#include <vector>
#include <string>
#include <filesystem>
#include "../util/types.h"
#include "../util/vec_types.h"
#include "../vk/pipeline/vertex_input.h"

/// CPU mesh representation shared by import, simplification, and clustering.
struct UE5_NANITE_API Mesh{
    std::vector<vec3> positions;
    std::vector<vec2> uvs;
    std::vector<u32> indices;

    /// Describes the position-only vertex layout used by Vulkan pipelines.
    static auto vertex_desc(){
        std::vector<vk::VertexMemberInfo> member{
            vk::VertexMemberInfo{
                .offset=0,
                .format=vk::Format::R32G32B32_SFLOAT
            }
        };
        return std::vector<vk::VertexBufferDescription>{vk::VertexBufferDescription{
            .member=member,
            .stride=sizeof(vec3),
            .input_rate=vk::VertexInputRate::Vertex
        }};
    }

    /// Imports a model file and replaces the current vertex/index arrays.
    bool load_from_file(const std::string& path, std::string* error_message = nullptr);

    /// Expands indexed triangles into a sequential vertex stream.
    std::vector<vec3> flatten_vertices(){
        std::vector<vec3> vertices;
        for(auto idx: indices){
            vertices.push_back(positions[idx]);
        }
        return vertices;
    }
};
