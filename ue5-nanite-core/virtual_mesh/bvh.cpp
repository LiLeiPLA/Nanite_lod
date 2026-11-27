// bvh.cpp
#include "bvh.h"
#include "../util/vec_math.h"
#include <algorithm>
#include <iostream>
#include <iomanip>
#include <unordered_map>
#include <array>

void BVH::build(const std::vector<Cluster>& clusters) {
    clear();

    if (clusters.empty()) {
        std::cerr << "Warning: Building BVH with empty clusters!" << std::endl;
        return;
    }

    // ����clusters
    ordered_clusters = clusters;
    std::cout << "BVH: received " << ordered_clusters.size() << " clusters" << std::endl;

    // ��֤cluster����
    for (size_t i = 0; i < ordered_clusters.size(); ++i) {
        const auto& cluster = ordered_clusters[i];
        if (cluster.verts.empty() || cluster.indexes.empty()) {
            std::cerr << "Warning: Cluster " << i << " has empty data" << std::endl;
        }
    }

    // �������ڵ�
    root = allocator.allocate();
    root->cluster_indices.reserve(ordered_clusters.size());
    for (size_t i = 0; i < ordered_clusters.size(); ++i) {
        root->cluster_indices.push_back(static_cast<u32>(i));
    }
    root->update_cluster_bounds(ordered_clusters);
    root->depth = 1;

    BVHState state;
    size_t cluster_count = root->cluster_indices.size();
    std::cout << "Starting BVH build with " << cluster_count << " clusters" << std::endl;

    recursive_split(root, state, ordered_clusters);

    std::cout << "BVH Statistics:" << std::endl;
    std::cout << "Total Node Count: " << state.total_node_count << std::endl;
    std::cout << "Leaf Node Count: " << state.leaf_node_count << std::endl;
    std::cout << "Cluster Count: " << cluster_count << std::endl;
    std::cout << "Mean Leaf Node Cluster Count: "
        << static_cast<f32>(cluster_count) / static_cast<f32>(state.leaf_node_count) << std::endl;
    std::cout << "Max Leaf Node Cluster Count: " << state.max_leaf_node_cluster_count << std::endl;

    nodes.reserve(state.total_node_count);
    size_t flattened_count = recursive_flatten(root, ordered_clusters);

    // ��֤��ƽ�����BVH
    std::cout << "BVH Flattened: " << nodes.size() << " nodes" << std::endl;

    // �ռ�����Ҷ�ӽڵ��cluster����
    for (const auto& node : nodes) {
        if (node.element_count > 0) {
            // ���ڼ򻯰汾��ÿ��Ҷ�ӽڵ�ֻ�洢һ��cluster
            cluster_indices.push_back(static_cast<u32>(node.cluster_index));
        }
    }
}

void BVH::recursive_split(BVHTreeNode* node, BVHState& state, const std::vector<Cluster>& clusters) {
    state.total_node_count++;

    // ��ֹ�������ڵ���cluster����̫�ٻ���ȹ���
    if (node->cluster_indices.size() <= 1 || node->depth > 32) {
        state.add_leaf_node(node->cluster_indices.size());
        return;
    }

    constexpr size_t BUCKET_COUNT = 12;
    auto diag = node->bounds.diagonal();

    f32 min_cost = std::numeric_limits<f32>::max();
    u32 min_split_index = 0;
    u32 min_split_axis = 0;
    Bounds min_left_bounds, min_right_bounds;
    size_t min_left_count = 0, min_right_count = 0;

    // Ϊÿ������㻮�ַ���
    for (u32 axis = 0; axis < 3; axis++) {
        // Ϊÿ��Ͱ����cluster
        Bounds bucket_bounds[BUCKET_COUNT];
        size_t bucket_counts[BUCKET_COUNT] = { 0 };

        for (u32 cluster_idx : node->cluster_indices) {
            const auto& cluster = clusters[cluster_idx];

            // ����cluster����
            vec3 center = (cluster.box_bounds.pmin + cluster.box_bounds.pmax) * 0.5f;

            // ȷ��Ͱ����
            if (diag[axis] == 0.0f) {
                bucket_counts[0]++;
                bucket_bounds[0].expand(cluster.box_bounds.pmin);
                bucket_bounds[0].expand(cluster.box_bounds.pmax);
            }
            else {
                f32 normalized = (center[axis] - node->bounds.pmin[axis]) / diag[axis];
                size_t bucket_idx = static_cast<size_t>(std::floor(normalized * BUCKET_COUNT));
                bucket_idx = std::min(bucket_idx, BUCKET_COUNT - 1);

                bucket_bounds[bucket_idx].expand(cluster.box_bounds.pmin);
                bucket_bounds[bucket_idx].expand(cluster.box_bounds.pmax);
                bucket_counts[bucket_idx]++;
            }
        }

        // �������п��ܵĻ��ֵ�
        Bounds left_bounds;
        size_t left_count = 0;

        for (size_t split = 0; split < BUCKET_COUNT - 1; split++) {
            // �ۼ����
            left_bounds.expand(bucket_bounds[split]);
            left_count += bucket_counts[split];

            if (left_count == 0) continue;

            // �����Ҳ�İ�Χ�к�����
            Bounds right_bounds;
            size_t right_count = 0;

            for (size_t i = split + 1; i < BUCKET_COUNT; i++) {
                right_bounds.expand(bucket_bounds[i]);
                right_count += bucket_counts[i];
            }

            if (right_count == 0) continue;

            f32 cost = left_count * left_bounds.area() + right_count * right_bounds.area();

            if (cost < min_cost) {
                min_cost = cost;
                min_split_index = split + 1;  // ���ֵ���split֮��
                min_split_axis = axis;
                min_left_bounds = left_bounds;
                min_right_bounds = right_bounds;
                min_left_count = left_count;
                min_right_count = right_count;
            }
        }
    }

    // ���û���ҵ��õĻ��֣�����Ҷ�ӽڵ�
    if (min_split_index == 0) {
        state.add_leaf_node(node->cluster_indices.size());
        return;
    }

    // �����ӽڵ�
    node->split_axis = min_split_axis;
    node->children[0] = allocator.allocate();
    node->children[1] = allocator.allocate();

    auto* left_child = node->children[0];
    auto* right_child = node->children[1];

    left_child->depth = node->depth + 1;
    right_child->depth = node->depth + 1;

    left_child->bounds = min_left_bounds;
    right_child->bounds = min_right_bounds;

    // ���ݻ��ַ���cluster
    f32 split_pos = node->bounds.pmin[min_split_axis] +
        (min_split_index / static_cast<f32>(BUCKET_COUNT)) * diag[min_split_axis];

    for (u32 cluster_idx : node->cluster_indices) {
        const auto& cluster = clusters[cluster_idx];
        vec3 center = (cluster.box_bounds.pmin + cluster.box_bounds.pmax) * 0.5f;

        if (center[min_split_axis] < split_pos) {
            left_child->cluster_indices.push_back(cluster_idx);
        }
        else {
            right_child->cluster_indices.push_back(cluster_idx);
        }
    }

    // ��֤����
    if (left_child->cluster_indices.size() + right_child->cluster_indices.size() != node->cluster_indices.size()) {
        std::cerr << "Error: cluster����������ƥ�䣡" << std::endl;
    }

    // ��ո��ڵ��cluster����
    node->cluster_indices.clear();
    node->cluster_indices.shrink_to_fit();

    // �ݹ鴦���ӽڵ�
    recursive_split(left_child, state, clusters);
    recursive_split(right_child, state, clusters);
}

size_t BVH::recursive_flatten(BVHTreeNode* node, const std::vector<Cluster>& clusters) {
    size_t node_idx = nodes.size();

    BVHNode flat_node;
    flat_node.bounds = node->bounds;
    flat_node.depth = static_cast<u8>(node->depth);
    flat_node.split_axis = static_cast<u8>(node->split_axis);

    bool is_leaf = (node->children[0] == nullptr && node->children[1] == nullptr);

    if (is_leaf) {
        // Ҷ�ӽڵ㣺�洢cluster
        if (!node->cluster_indices.empty()) {
            flat_node.element_count = static_cast<u32>(node->cluster_indices.size());
            // ���ڼ򻯰汾��ֻ�洢��һ��cluster
            flat_node.cluster_index = static_cast<int>(node->cluster_indices[0]);
        }
        else {
            flat_node.element_count = 0;
            flat_node.cluster_index = 0;
        }
    }
    else {
        // �ڲ��ڵ�
        flat_node.element_count = 0;
    }

    nodes.push_back(flat_node);

    if (!is_leaf) {
        // �ݹ鴦���ӽڵ�
        if (node->children[0]) {
            recursive_flatten(node->children[0], clusters);
        }
        if (node->children[1]) {
            nodes[node_idx].child1_index = static_cast<int>(recursive_flatten(node->children[1], clusters));
        }
    }

    return node_idx;
}

std::optional<HitInfo> BVH::intersect(const Ray& ray, f32 t_min, f32 t_max) const {
    if (nodes.empty() || ordered_clusters.empty()) {
        return std::nullopt;
    }

    std::optional<HitInfo> closest_hit;
    size_t bounds_test_count = 0;
    size_t triangle_test_count = 0;
    size_t cluster_test_count = 0;

    bool dir_is_neg[3] = { ray.direction.x < 0, ray.direction.y < 0, ray.direction.z < 0 };

    // ʹ��ջ���е�������
    std::array<size_t, 32> stack{};
    size_t stack_ptr = 0;
    stack[stack_ptr++] = 0;  // �Ӹ��ڵ㿪ʼ

    while (stack_ptr > 0) {
        size_t node_idx = stack[--stack_ptr];
        const BVHNode& node = nodes[node_idx];

        bounds_test_count++;

        // ���Խڵ��Χ��
        if (!node.bounds.intersect(ray, t_min, t_max)) {
            continue;
        }

        if (node.element_count > 0) {
            // Ҷ�ӽڵ㣺����cluster
            cluster_test_count++;

            u32 cluster_idx = static_cast<u32>(node.cluster_index);
            if (cluster_idx < ordered_clusters.size()) {
                const auto& cluster = ordered_clusters[cluster_idx];

                // ���Ȳ���cluster��Χ��
                if (!cluster.box_bounds.intersect(ray, t_min, t_max)) {
                    continue;
                }

                // ����������cluster�������ε��ཻ����
                // ����������Ŀ��û��Triangle�࣬����ֻ���԰�Χ��
                if (closest_hit) {
                    // �򵥲��ԣ�ʹ�ð�Χ��������Ϊ����
                    vec3 center = cluster.box_bounds.center();
                    f32 t = dot(center - ray.origin, ray.direction) / dot(ray.direction, ray.direction);

                    if (t > t_min && t < t_max) {
                        HitInfo hit;
                        hit.t = t;
                        hit.position = ray.origin + ray.direction * t;
                        hit.normal = normalize(hit.position - center);
                        hit.cluster_id = cluster_idx;
                        hit.mip_level = cluster.mip_level;
                        hit.bounds_depth = node.depth;
                        hit.bounds_test_count = bounds_test_count;
                        hit.cluster_test_count = cluster_test_count;

                        if (!closest_hit || t < closest_hit->t) {
                            closest_hit = hit;
                            t_max = t;
                        }
                    }
                }
            }
        }
        else {
            // �ڲ��ڵ㣺���ݹ��߷����������˳��
            size_t left_idx = node_idx + 1;
            size_t right_idx = node.child1_index;

            if (dir_is_neg[node.split_axis]) {
                // ���߷���Ϊ�������Һ���
                stack[stack_ptr++] = left_idx;
                stack[stack_ptr++] = right_idx;
            }
            else {
                // ���߷���Ϊ�����������
                stack[stack_ptr++] = right_idx;
                stack[stack_ptr++] = left_idx;
            }
        }
    }

    if (closest_hit) {
        closest_hit->bounds_test_count = bounds_test_count;
        closest_hit->triangle_test_count = triangle_test_count;
        closest_hit->cluster_test_count = cluster_test_count;
    }

    return closest_hit;
}

void BVH::frustum_cull(const mat4& vp_matrix, std::vector<u32>& visible_clusters) const {
    if (nodes.empty()) return;

    visible_clusters.clear();

    // ʹ��ջ���е�������
    std::array<size_t, 32> stack;
    size_t stack_ptr = 0;
    stack[stack_ptr++] = 0;  // �Ӹ��ڵ㿪ʼ

    // �򵥵���׶����ԣ�����Χ���Ƿ��ڲü�ռ���
    while (stack_ptr > 0) {
        size_t node_idx = stack[--stack_ptr];
        const BVHNode& node = nodes[node_idx];

        // ����Ӧ��ʵ����������׶���޳�
        // �򻯰汾��ֻ���ڵ��Ƿ�����׶����

        if (node.element_count > 0) {
            // Ҷ�ӽڵ㣺���cluster
            u32 cluster_idx = static_cast<u32>(node.cluster_index);
            if (cluster_idx < ordered_clusters.size()) {
                visible_clusters.push_back(cluster_idx);
            }
        }
        else {
            // �ڲ��ڵ㣺����ӽڵ㵽ջ
            size_t left_idx = node_idx + 1;
            size_t right_idx = node.child1_index;

            stack[stack_ptr++] = left_idx;
            stack[stack_ptr++] = right_idx;
        }
    }
}

void BVH::print_stats() const {
    std::cout << "\n=== BVH Statistics ===" << std::endl;
    std::cout << "Total Nodes: " << nodes.size() << std::endl;
    std::cout << "Total Clusters: " << ordered_clusters.size() << std::endl;

    // ͳ��Ҷ�ӽڵ�ֲ�
    size_t leaf_count = 0;
    size_t internal_count = 0;
    size_t max_depth = 0;

    for (const auto& node : nodes) {
        if (node.element_count > 0) {
            leaf_count++;
        }
        else {
            internal_count++;
        }
        max_depth = std::max(max_depth, static_cast<size_t>(node.depth));
    }

    std::cout << "Leaf Nodes: " << leaf_count << std::endl;
    std::cout << "Internal Nodes: " << internal_count << std::endl;
    std::cout << "Max Depth: " << max_depth << std::endl;

    // ͳ�Ƹ���mip level��cluster����
    std::unordered_map<u32, size_t> mip_level_count;
    std::unordered_map<u32, size_t> mip_level_triangles;
    std::unordered_map<u32, size_t> mip_level_vertices;

    for (const auto& cluster : ordered_clusters) {
        mip_level_count[cluster.mip_level]++;
        mip_level_triangles[cluster.mip_level] += cluster.indexes.size() / 3;
        mip_level_vertices[cluster.mip_level] += cluster.verts.size();
    }

    std::cout << "\nCluster Distribution by Mip Level:" << std::endl;
    for (const auto& [mip, count] : mip_level_count) {
        std::cout << "  Mip Level " << mip << ": " << count << " clusters, "
            << mip_level_triangles[mip] << " triangles, "
            << mip_level_vertices[mip] << " vertices" << std::endl;
    }
}

void BVH::print_cluster_details() const {
    std::cout << "\n=== Detailed Cluster Information ===" << std::endl;

    for (size_t i = 0; i < ordered_clusters.size(); ++i) {
        const auto& cluster = ordered_clusters[i];
        std::cout << "Cluster " << i << ":" << std::endl;
        std::cout << "  Mip Level: " << cluster.mip_level << std::endl;
        std::cout << "  Group ID: " << cluster.group_id << std::endl;
        std::cout << "  Vertices: " << cluster.verts.size() << std::endl;
        std::cout << "  Triangles: " << cluster.indexes.size() / 3 << std::endl;
        std::cout << "  External Edges: " << cluster.external_edges.size() << std::endl;
        std::cout << "  LOD Error: " << cluster.lod_error << std::endl;

        // ��Χ����Ϣ
        std::cout << "  Bounds - Box: min("
            << std::fixed << std::setprecision(2) << cluster.box_bounds.pmin.x << ", "
            << cluster.box_bounds.pmin.y << ", " << cluster.box_bounds.pmin.z
            << "), max(" << cluster.box_bounds.pmax.x << ", "
            << cluster.box_bounds.pmax.y << ", " << cluster.box_bounds.pmax.z << ")" << std::endl;

        std::cout << "  Bounds - Sphere: center("
            << cluster.sphere_bounds.center.x << ", "
            << cluster.sphere_bounds.center.y << ", " << cluster.sphere_bounds.center.z
            << "), radius: " << cluster.sphere_bounds.radius << std::endl;

        std::cout << "  Bounds - LOD Sphere: center("
            << cluster.lod_bounds.center.x << ", "
            << cluster.lod_bounds.center.y << ", " << cluster.lod_bounds.center.z
            << "), radius: " << cluster.lod_bounds.radius << std::endl;

        std::cout << std::endl;
    }
}