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

// ������Ϣ�ṹ
/// Result of a ray query, including debug counters used by the viewer.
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

// BVH���ڵ㣨����ʱʹ�ã�
struct BVHTreeNode {
    Bounds bounds;
    std::vector<u32> cluster_indices;  // �洢cluster������
    BVHTreeNode* children[2] = { nullptr, nullptr };
    u32 depth = 0;
    u32 split_axis = 0;

    void update_cluster_bounds(const std::vector<Cluster>& clusters) {
        bounds = Bounds();
        for (u32 cluster_idx : cluster_indices) {
            const auto& cluster = clusters[cluster_idx];
            bounds.expand(cluster.box_bounds.pmin);
            bounds.expand(cluster.box_bounds.pmax);
        }
    }
};

// ��ƽ����BVH�ڵ㣨����ʱʹ�ã�
struct alignas(32) BVHNode {
    Bounds bounds;
    union {
        int child1_index;      // ���ӽڵ�������������ڲ��ڵ㣩
        int cluster_index;     // cluster�����������Ҷ�ӽڵ㣩
    };
    u32 element_count;         // �����Ҷ�ӽڵ㣬��ʾcluster����
    u8 depth;                  // �ڵ����
    u8 split_axis;             // �ָ���

    BVHNode() : bounds(), child1_index(0), element_count(0), depth(0), split_axis(0) {}
};

// BVH����״̬ͳ��
struct BVHState {
    size_t total_node_count = 0;
    size_t leaf_node_count = 0;
    size_t max_leaf_node_cluster_count = 0;

    void add_leaf_node(size_t cluster_count) {
        leaf_node_count++;
        max_leaf_node_cluster_count = std::max(max_leaf_node_cluster_count, cluster_count);
    }
};

// BVH���ڵ������
class BvhTreeNodeAllocator {
public:
    BvhTreeNodeAllocator() : ptr(4096) {}

    BVHTreeNode* allocate() {
        if (ptr == 4096) {
            nodes_list.push_back(new BVHTreeNode[4096]);
            ptr = 0;
        }
        return &(nodes_list.back()[ptr++]);
    }

    ~BvhTreeNodeAllocator() {
        for (auto* nodes : nodes_list) {
            delete[] nodes;
        }
        nodes_list.clear();
    }

private:
    size_t ptr;
    std::vector<BVHTreeNode*> nodes_list;
};

// ��BVH��
/// Builds and queries the cluster bounding-volume hierarchy.
class BVH {
public:
    BVH() : root(nullptr) {}
    ~BVH() { clear(); }

    // ��������
    void build(const std::vector<Cluster>& clusters);

    // �ཻ����
    std::optional<HitInfo> intersect(const Ray& ray, f32 t_min, f32 t_max) const;

    // ��׶���޳����ԣ�����LOD�鿴����
    void frustum_cull(const mat4& vp_matrix, std::vector<u32>& visible_clusters) const;

    // ��ȡ�ڲ�����
    const std::vector<Cluster>& get_ordered_clusters() const { return ordered_clusters; }
    const std::vector<BVHNode>& get_nodes() const { return nodes; }
    const std::vector<u32>& get_cluster_indices() const { return cluster_indices; }

    // ״̬��ѯ
    bool is_valid() const { return root != nullptr && !nodes.empty(); }
    size_t get_node_count() const { return nodes.size(); }
    size_t get_cluster_count() const { return ordered_clusters.size(); }

    // ͳ����Ϣ
    void print_stats() const;
    void print_cluster_details() const;

    // ����
    void clear() {
        root = nullptr;
        nodes.clear();
        ordered_clusters.clear();
        cluster_indices.clear();
    }

private:
    // ������������
    void recursive_split(BVHTreeNode* node, BVHState& state, const std::vector<Cluster>& clusters);
    size_t recursive_flatten(BVHTreeNode* node, const std::vector<Cluster>& clusters);

private:
    BvhTreeNodeAllocator allocator;
    BVHTreeNode* root;
    std::vector<BVHNode> nodes;
    std::vector<Cluster> ordered_clusters;  // ��BVH˳�����е�clusters
    std::vector<u32> cluster_indices;       // Ҷ�ӽڵ��е�cluster����
};