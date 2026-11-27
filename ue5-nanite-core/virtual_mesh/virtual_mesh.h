#pragma once

#include "../Ue5NaniteExport.h"
#include "cluster.h"
#include "../mesh/mesh.h"
#include "bvh.h"

/// CPU-side Nanite representation consumed by the Vulkan viewer.
struct UE5_NANITE_API VirtualMesh{
    std::vector<Cluster> clusters;
    std::vector<ClusterGroup> cluster_groups;
    u32 num_mip_level;
    std::vector<BVH> bvh_per_mip;  // ÿ��Mip�����BVH
    BVH bvh;

    /// Runs clustering, grouping, simplification, and parent-LOD generation.
    void build(Mesh& mesh);
    /// Builds the acceleration hierarchy used by GPU visibility tests.
    void build_bvh();
};