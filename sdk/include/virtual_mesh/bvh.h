// bvh.h
#pragma once

#include "bounds.h"
#include "cluster.h"
#include <vector>
#include <memory>
#include <limits>
#include <iostream>
#include <iomanip>
#include <unordered_map>
#include <optional>

// 命中信息结构
struct HitInfo {
    f32 t;
    vec3 position;
    vec3 normal;
    u32 cluster_id;
    u32 mip_level;
    u32 bounds_depth;
    u32 bounds_test_count;
    u32 triangle_test_count;
    u32 cluster_test_count;

    HitInfo() : t(0), position(0), normal(0), cluster_id(0), mip_level(0),
        bounds_depth(0), bounds_test_count(0), triangle_test_count(0),
        cluster_test_count(0) {
    }
};

// BVH树节点（构建时使用）
struct BVHTreeNode {
    Bounds bounds;
    std::vector<u32> cluster_indices;  // 存储cluster的索引
    BVHTreeNode* children[2] = { nullptr, nullptr };
    u32 depth = 0;
    u32 split_axis = 0;

    void updateClusterBounds(const std::vector<Cluster>& clusters) {
        bounds = Bounds();
        for (u32 cluster_idx : cluster_indices) {
            const auto& cluster = clusters[cluster_idx];
            bounds.expand(cluster.box_bounds.pmin);
            bounds.expand(cluster.box_bounds.pmax);
        }
    }
};

// 扁平化的BVH节点（运行时使用）
struct alignas(32) BVHNode {
    Bounds bounds;
    union {
        int child1_index;      // 右子节点索引（如果是内部节点）
        int cluster_index;     // cluster索引（如果是叶子节点）
    };
    u32 element_count;         // 如果是叶子节点，表示cluster数量
    u8 depth;                  // 节点深度
    u8 split_axis;             // 分割轴

    BVHNode() : bounds(), child1_index(0), element_count(0), depth(0), split_axis(0) {}
};

// BVH构建状态统计
struct BVHState {
    size_t total_node_count = 0;
    size_t leaf_node_count = 0;
    size_t max_leaf_node_cluster_count = 0;

    void addLeafNode(size_t cluster_count) {
        leaf_node_count++;
        max_leaf_node_cluster_count = std::max(max_leaf_node_cluster_count, cluster_count);
    }
};

// BVH树节点分配器
class BVHTreeNodeAllocator {
public:
    BVHTreeNodeAllocator() : ptr(4096) {}

    BVHTreeNode* allocate() {
        if (ptr == 4096) {
            nodes_list.push_back(new BVHTreeNode[4096]);
            ptr = 0;
        }
        return &(nodes_list.back()[ptr++]);
    }

    ~BVHTreeNodeAllocator() {
        for (auto* nodes : nodes_list) {
            delete[] nodes;
        }
        nodes_list.clear();
    }

private:
    size_t ptr;
    std::vector<BVHTreeNode*> nodes_list;
};

// 主BVH类
class BVH {
public:
    BVH() : root(nullptr) {}
    ~BVH() { clear(); }

    // 构建方法
    void build(const std::vector<Cluster>& clusters);

    // 相交测试
    std::optional<HitInfo> intersect(const Ray& ray, f32 t_min, f32 t_max) const;

    // 视锥体剔除测试（用于LOD查看器）
    void frustum_cull(const mat4& vp_matrix, std::vector<u32>& visible_clusters) const;

    // 获取内部数据
    const std::vector<Cluster>& get_ordered_clusters() const { return ordered_clusters; }
    const std::vector<BVHNode>& get_nodes() const { return nodes; }
    const std::vector<u32>& get_cluster_indices() const { return cluster_indices; }

    // 状态查询
    bool is_valid() const { return root != nullptr && !nodes.empty(); }
    size_t get_node_count() const { return nodes.size(); }
    size_t get_cluster_count() const { return ordered_clusters.size(); }

    // 统计信息
    void print_stats() const;
    void print_cluster_details() const;

    // 清理
    void clear() {
        root = nullptr;
        nodes.clear();
        ordered_clusters.clear();
        cluster_indices.clear();
    }

private:
    // 构建辅助函数
    void recursiveSplit(BVHTreeNode* node, BVHState& state, const std::vector<Cluster>& clusters);
    size_t recursiveFlatten(BVHTreeNode* node, const std::vector<Cluster>& clusters);

private:
    BVHTreeNodeAllocator allocator;
    BVHTreeNode* root;
    std::vector<BVHNode> nodes;
    std::vector<Cluster> ordered_clusters;  // 按BVH顺序排列的clusters
    std::vector<u32> cluster_indices;       // 叶子节点中的cluster索引
};