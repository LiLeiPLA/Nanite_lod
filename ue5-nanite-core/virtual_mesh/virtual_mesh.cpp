#include "virtual_mesh.h"
#include "../mesh_simplification/mesh_simplify.h"
#include "../util/timer.h"
#include <fmt/core.h>
#include <assert.h>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <string>

using namespace fmt;

void ExportLODModel(const std::string& filename, const std::vector<Cluster>& clusters, const std::vector<ClusterGroup>& cluster_groups, u32 level) {
    std::ofstream file(filename);
    if (!file.is_open()) {
        std::cerr << "Failed to open file for export: " << filename << "\n";
        return;
    }

    // 收集所有唯一顶点及其索引
    std::unordered_map<u32, u32> global_vertex_mapping; // 全局顶点映射
    std::vector<vec3> unique_vertices;                  // 唯一顶点列表
    std::vector<u32> indices;                           // 索引列表

    // 遍历每个簇组
    for (const auto& group : cluster_groups) {
        if (group.mip_level == level) {
            for (u32 cluster_id : group.clusters) {
                const auto& cluster = clusters[cluster_id];

                for (size_t v_idx = 0; v_idx < cluster.verts.size(); ++v_idx) {
                    // 如果是新顶点，则插入全局映射并添加到唯一顶点列表
                    auto result = global_vertex_mapping.emplace(reinterpret_cast<u32>(&cluster.verts[v_idx]), static_cast<u32>(unique_vertices.size()));
                    if (result.second) { // 如果是新顶点，则插入
                        unique_vertices.push_back(cluster.verts[v_idx]);
                    }
                }

                // 添加索引
                for (size_t i = 0; i < cluster.indexes.size(); ++i) {
                    u32 cluster_index = cluster.indexes[i];
                    // 查找全局映射中的索引
                    auto it = global_vertex_mapping.find(reinterpret_cast<u32>(&cluster.verts[cluster_index]));
                    if (it != global_vertex_mapping.end()) {
                        indices.push_back(it->second); // OBJ文件索引从1开始
                    }
                }
            }
        }
    }

    // 写入顶点数据
    for (const auto& vertex : unique_vertices) {
        file << "v " << vertex.x << " " << vertex.y << " " << vertex.z << "\n";
    }

    // 写入面数据
    for (size_t i = 0; i < indices.size(); i += 3) {
        file << "f " << indices[i] + 1 << " " << indices[i + 1] + 1 << " " << indices[i + 2] + 1 << "\n";
    }

    file.close();
    std::cout << "Exported LOD level " << level << " to " << filename << "\n";
}

void log_cluster_size(Cluster* clusters,u32 begin,u32 end){
    f32 maxsz=0,minsz=100000,avgsz=0;
    for(u32 i=begin;i<end;i++){
        auto& cluster=clusters[i];
        if (cluster.verts.size() >= 256) {
            print("Assertion failed for cluster index {}: size={}\n", i, cluster.verts.size());
        }
        assert(cluster.verts.size()<256); //  nanite技术限制要求，超过限制说明模型有问题
        
        f32 sz=cluster.indexes.size()/3.0;   // 计算当前簇的三角形数量（每个三角形由 3 个索引组成）
        if(sz>maxsz) maxsz=sz;
        if(sz<minsz) minsz=sz;
        avgsz+=sz;
    }
    avgsz/=end-begin;
    print("cluster size: max={}, min={}, avg={}\n",maxsz,minsz,avgsz);
}

void log_group_size(ClusterGroup* groups,u32 begin,u32 end){
    f32 maxsz=0,minsz=100000,avgsz=0;
    for(u32 i=begin;i<end;i++){
        f32 sz=groups[i].clusters.size();   // 获取当前组的簇数量
        if(sz>maxsz) maxsz=sz;
        if(sz<minsz) minsz=sz;
        avgsz+=sz;
    }
    avgsz/=end-begin;
    print("group size: max={}, min={}, avg={}\n",maxsz,minsz,avgsz);  // 输出组的大小信息
}

void VirtualMesh::build_bvh() {
    Timer timer;
    print("Building BVH: ");

    if (clusters.empty()) {
        print("No clusters to build BVH\n");
        return;
    }

    bvh.build(clusters);

    print("{} us\n", timer.us());
    bvh.print_stats();
}
//建簇（clusters）DAG（有向无环图）
void VirtualMesh::build(Mesh& mesh) {
    Timer timer; // 初始化计时器
    Timer total_timer; // 添加总计时器
    print("\n# begin building virtual mesh\n\n"); // 开始构建虚拟网格的提示

    auto& pos = mesh.positions;
    auto& idx = mesh.indices;
    auto& uvs = mesh.uvs;
    timer.reset(); // 重置计时器
    print("fixup mesh: ");

    // 使用简化器并设置大于三角形数目的目标，去除重复点与三角形
    MeshSimplifier simplifier(pos.data(), pos.size(), idx.data(), idx.size());
    simplifier.simplify(idx.size()); // 对网格进行简化
    pos.resize(simplifier.remaining_vertex_count()); // 根据简化结果调整顶点数量
    idx.resize(simplifier.remaining_triangle_count() * 3); // 根据简化结果调整三角形数量
    // Note: UVs are not carried through simplification — they're only valid for LOD 0

    print("{} us\n", timer.us()); // 输出简化过程所花费的时间
    print("verts: {}, tris: {}\n\n", pos.size(), idx.size() / 3); // 输出简化后的顶点和三角形数量

    timer.reset(); // 重置计时器
    print("clustering triangles: ");

    // 将三角形分组为三角形簇，带上UV数据（仅LOD0）
    const std::vector<vec2>* uv_ptr = uvs.empty() ? nullptr : &uvs;
    cluster_triangles(pos, idx, clusters, uv_ptr); // 调用函数将三角形聚类
    print("{} us\n\n", timer.us()); // 输出聚类过程所花费的时间

    u32 level_offset = 0, mip_level = 0; // 初始化层级偏移和 Mip 级别

    print("begin building cluster DAG\n\n"); // 开始构建簇 DAG 的提示
    while (1) {
        print("### level {} ###\n", mip_level); // 输出当前层级
        print("num clusters: {}\n", clusters.size() - level_offset); // 输出当前层级簇的数量
        log_cluster_size(clusters.data(), level_offset, clusters.size()); // 记录簇的大小信息

        u32 num_level_clusters = clusters.size() - level_offset; // 当前层级的簇数量
        if (num_level_clusters <= 1) break; // 如果簇数量小于等于 1，退出循环

        u32 prev_cluster_num = clusters.size(); // 记录之前的簇数量
        u32 prev_group_num = cluster_groups.size(); // 记录之前的组数量

        // 将簇分组
        timer.reset();
        print("grouping clusters: ");
        group_clusters(clusters, level_offset, num_level_clusters, cluster_groups, mip_level); // 聚类操作
        print("{} us\n", timer.us()); // 输出聚类所花费的时间
        print("num groups: {}\n", cluster_groups.size() - prev_group_num); // 输出当前组的数量
        log_group_size(cluster_groups.data(), prev_group_num, cluster_groups.size()); // 记录组的大小信息

        // 将组内簇合并并简化，生成上一级簇
        timer.reset();
        print("building parent clusters: ");
        for (u32 i = prev_group_num; i < cluster_groups.size(); i++) {
            build_parent_clusters(cluster_groups[i], clusters); // 构建父簇
        }
        print("{} us\n", timer.us()); // 输出合并所花费的时间

        //LOD导出
        std::string filename = fmt::format("LOD_level_{}.obj", mip_level);
        ExportLODModel(filename, clusters, cluster_groups, mip_level);

        level_offset = prev_cluster_num; // 更新层级偏移
        mip_level++; // 增加 Mip 级别

        print("\n");
    }
    num_mip_level = mip_level + 1; // 更新 Mip 级别数量
    build_bvh();
    print("end building cluster DAG\n");
    print("total clusters: {}\n\n", clusters.size()); // 输出总簇数量
    print("# end build virtual mesh, total time: {} us\n\n", total_timer.us());
    print("# end build virtual mesh\n\n"); // 结束构建虚拟网格的提示
}
