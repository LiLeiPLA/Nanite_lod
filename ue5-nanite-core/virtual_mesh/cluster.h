#pragma once

#include "../Ue5NaniteExport.h"
#include "../util/vec_types.h"
#include <vector>
#include "bounds.h"

/// A self-contained meshlet: geometry, topology, bounds, and LOD metadata.
struct Cluster{
    static const u32 cluster_size=128;

    std::vector<vec3> verts;
    std::vector<vec2> verts_uv;
    std::vector<u32> indexes;
    std::vector<u32> external_edges;

    Bounds box_bounds;
    Sphere sphere_bounds;
    Sphere lod_bounds;
    f32 lod_error;
    u32 mip_level;
    u32 group_id;
};

/// A batch of clusters rendered and culled as one LOD unit.
struct ClusterGroup{
    // static const u32 min_group_size=8;
    static const u32 group_size=32;

    Sphere bounds;
    Sphere lod_bounds;
    f32 min_lod_error;
    f32 max_parent_lod_error;//父级group的最大lod_error
    u32 mip_level;
    std::vector<u32> clusters; //对cluster数组的下标
    std::vector<std::pair<u32,u32>> external_edges; //first: cluster id, second: edge id
};

/// Splits indexed triangles into bounded-size clusters without changing geometry.
UE5_NANITE_API void cluster_triangles(
    const std::vector<vec3>& verts,
    const std::vector<u32>& indexes,
    std::vector<Cluster>& clusters,
    const std::vector<vec2>* uvs = nullptr
);

/// Builds groups for one mip level and computes aggregate bounds/errors.
UE5_NANITE_API void group_clusters(
    std::vector<Cluster>& clusters,
    u32 offset,
    u32 num_cluster,
    std::vector<ClusterGroup>& cluster_groups,
    u32 mip_level
);

/// Generates a simplified parent cluster and links child metadata.
UE5_NANITE_API void build_parent_clusters(
    ClusterGroup& cluster_group,
    std::vector<Cluster>& clusters
);