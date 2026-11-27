#pragma once

#include "../Ue5NaniteExport.h"
#include "cluster.h"
#include "../mesh/mesh.h"
#include "bvh.h"

struct UE5_NANITE_API VirtualMesh{
    std::vector<Cluster> clusters;
    std::vector<ClusterGroup> cluster_groups;
    u32 num_mip_level;
    std::vector<BVH> bvh_per_mip;  // 每个Mip级别的BVH
    BVH bvh;

    void build(Mesh& mesh);
    void build_bvh();
};