#pragma once

#include "../Ue5NaniteExport.h"
#include <vector>
#include <string>
#include "../util/types.h"
#include "../util/vec_types.h"
#include "../vk/pipeline/vertex_input.h"

struct UE5_NANITE_API Mesh{
    std::vector<vec3> positions;//网格顶点向量
    std::vector<u32> indices; //网格顶点索引的向量

    static auto vertex_desc(){
        std::vector member{//点的属性
            vk::VertexMemberInfo{
                .offset=0, // 顶点属性的偏移量（从位置0开始）
                .format=vk::Format::R32G32B32_SFLOAT     // 顶点格式为三维浮点数
            }
        };
        return std::vector{vk::VertexBufferDescription{
            .member=member,
            .stride=sizeof(vec3),
            .input_rate=vk::VertexInputRate::Vertex   // 顶点输入速率为每个顶点
        }};
    }

    void load(std::string path);
    // void from_fbx(std::string path);

    // 定义一个flatten函数，将索引展开为实际的顶点列表
    std::vector<vec3> flatten(){
        std::vector<vec3> vertices;       // 定义一个空的vector用于存储结果顶点

        // 遍历每个索引，根据索引获取相应的顶点位置，并将其添加到vertices向量中
        for(auto idx: indices){
            vertices.push_back(positions[idx]);
        }
        return vertices;
    }
};