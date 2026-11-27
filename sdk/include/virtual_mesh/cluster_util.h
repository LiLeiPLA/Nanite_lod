// cluster_util.h
#pragma once
#include "cluster.h"
#include "../mesh_simplify/hash_table.h"
#include "../util/vec_math.h"
#include <span>

// 前置声明哈希函数
inline u32 hash(vec3 v);
inline u32 hash(std::pair<vec3, vec3> e);

// 明确指定使用全局命名空间的hash
#define HASH_NS ::

inline void build_adjacency_edge_link(
    const std::vector<vec3>& verts,
    const std::vector<u32>& indexes,
    Graph& edge_link)
{
    HashTable edge_ht(indexes.size());
    edge_link.init(indexes.size());

    for (u32 i = 0; i < indexes.size(); i++) {
        vec3 p0 = verts[indexes[i]];
        vec3 p1 = verts[indexes[cycle3(i)]];

        // 明确指定使用全局命名空间的hash
        edge_ht.add(HASH_NS hash(std::make_pair(p0, p1)), i);

        // 反向查找使用相同哈希函数
        for (u32 j : edge_ht[HASH_NS hash(std::make_pair(p1, p0))]) {
            if (p1 == verts[indexes[j]] && p0 == verts[indexes[cycle3(j)]]) {
                edge_link.increase_edge_cost(i, j, 1);
                edge_link.increase_edge_cost(j, i, 1);
            }
        }
    }
}

inline void build_adjacency_graph(
    const Graph& edge_link,
    Graph& graph)
{
    graph.init(edge_link.g.size() / 3);
    u32 u = 0;
    for (const auto& mp : edge_link.g) {
        for (auto [v, w] : mp) {
            graph.increase_edge_cost(u / 3, v / 3, 1);
        }
        u++;
    }
}

// 在文件底部定义哈希函数
namespace cluster_util {
    inline u32 hash(vec3 v) {
        union { f32 f; u32 u; } x, y, z;
        x.f = (v.x == 0.f ? 0 : v.x);
        y.f = (v.y == 0.f ? 0 : v.y);
        z.f = (v.z == 0.f ? 0 : v.z);
        return murmur_mix(murmur_add(murmur_add(x.u, y.u), z.u));
    }

    inline u32 hash(std::pair<vec3, vec3> e) {
        u32 h0 = ::hash(e.first); // 强制使用全局版本
        u32 h1 = ::hash(e.second);
        return murmur_mix(murmur_add(h0, h1));
    }
}

// 为pair类型提供特化版本
namespace std {
    template<>
    struct hash<std::pair<vec3, vec3>> {
        size_t operator()(const std::pair<vec3, vec3>& e) const {
            return cluster_util::hash(e);
        }
    };
}