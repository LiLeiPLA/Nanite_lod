#include "cluster.h"
#include "../mesh_simplification/mesh_simplify.h"
#include "partitioner.h"
#include "../mesh_simplification/hash_table.h"
#include "../mesh/mesh_util.h"
#include "../util/vec_math.h"
#include "bounds.h"
#include <assert.h>
#include <span>
#include <unordered_map>

using namespace std;

inline u32 hash(vec3 v){
    union {f32 f;u32 u;} x,y,z;
    x.f=(v.x==0.f?0:v.x);
    y.f=(v.y==0.f?0:v.y);
    z.f=(v.z==0.f?0:v.z);
    return murmur_mix(murmur_add(murmur_add(x.u,y.u),z.u));
}

inline u32 hash(pair<vec3,vec3> e){
    u32 h0=::hash(e.first);
    u32 h1=::hash(e.second);
    return murmur_mix(murmur_add(h0,h1));
}

//将原来的数位以2个0分隔：10111->1000001001001，用于生成莫顿码 
inline u32 expand_bits(u32 v){
	v=(v*0x00010001u)&0xFF0000FFu;
    v=(v*0x00000101u)&0x0F00F00Fu;
    v=(v*0x00000011u)&0xC30C30C3u;
    v=(v*0x00000005u)&0x49249249u;
    return v;
}
//莫顿码，要求 0<=x,y,z<=1
u32 morton3D(vec3 p){
    u32 x=p.x*1023,y=p.y*1023,z=p.z*1023;
	x=expand_bits(x);
	y=expand_bits(y);
	z=expand_bits(z);
	return (x<<2)|(y<<1)|(z<<1);
}

//边哈希，找到共享顶点且相反的边，代表两三角形相邻
void build_adjacency_edge_link(
    const vector<vec3>& verts,
    const vector<u32>& indexes,
    Graph& edge_link
){
    HashTable edge_ht(indexes.size());
    edge_link.init(indexes.size());

    for(u32 i=0;i<indexes.size();i++){
        vec3 p0=verts[indexes[i]];
        vec3 p1=verts[indexes[cycle3(i)]];
        edge_ht.add(::hash({p0,p1}),i);

        for(u32 j:edge_ht[::hash({p1,p0})]){
            if(p1==verts[indexes[j]]&&p0==verts[indexes[cycle3(j)]]){
                edge_link.increase_edge_cost(i,j,1);
                edge_link.increase_edge_cost(j,i,1);
            }
        }
    }
}

// 根据边的邻接构建三角形的邻接图，边权为1，当需要加入local时需要adjacency边权足够大
void build_adjacency_graph(
    const Graph& edge_link,
    Graph& graph
){
    graph.init(edge_link.g.size()/3);
    u32 u=0;
    for(const auto& mp:edge_link.g){
        for(auto[v,w]:mp){
            graph.increase_edge_cost(u/3,v/3,1);
        }
        u++;
    }
}

void cluster_triangles(
    const vector<vec3>& verts,
    const vector<u32>& indexes,
    vector<Cluster>& clusters,
    const vector<vec2>* uvs
){
    Graph edge_link,graph;
    build_adjacency_edge_link(verts,indexes,edge_link);
    build_adjacency_graph(edge_link,graph);

    Partitioner partitioner;
    partitioner.partition(graph,Cluster::cluster_size-4,Cluster::cluster_size);

    // 根据划分结果构建clusters
    for(auto[l,r]:partitioner.ranges){
        clusters.push_back({});
        Cluster& cluster=clusters.back();

        unordered_map<u32,u32> mp;
        for(u32 i=l;i<r;i++){
            u32 t_idx=partitioner.node_id[i];
            for(u32 k=0;k<3;k++){
                u32 e_idx=t_idx*3+k;
                u32 v_idx=indexes[e_idx];
                if(mp.find(v_idx)==mp.end()){ //重映射顶点下标
                    mp[v_idx]=cluster.verts.size();
                    cluster.verts.push_back(verts[v_idx]);
                    if(uvs) cluster.verts_uv.push_back((*uvs)[v_idx]);
                }
                bool is_external=false;
                for(auto[adj_edge,_]:edge_link.g[e_idx]){
                    u32 adj_tri=partitioner.sort_to[adj_edge/3];
                    if(adj_tri<l||adj_tri>=r){ //出点在不同划分说明是边界
                        is_external=true;
                        break;
                    }
                }
                if(is_external){
                    cluster.external_edges.push_back(cluster.indexes.size());
                }
                cluster.indexes.push_back(mp[v_idx]);
            }
        }

        cluster.mip_level=0;
        cluster.lod_error=0;
        cluster.sphere_bounds=Sphere::from_points(cluster.verts.data(),cluster.verts.size());
        cluster.lod_bounds=cluster.sphere_bounds;
        cluster.box_bounds=cluster.verts[0];
        for(vec3 p:cluster.verts) cluster.box_bounds=cluster.box_bounds+p;
    }
}

void build_clusters_edge_link(
    span<const Cluster> clusters,
    const vector<pair<u32,u32>>& ext_edges,
    Graph& edge_link
){
    HashTable edge_ht(ext_edges.size());
    edge_link.init(ext_edges.size());

    u32 i=0;
    for(auto[c_id,e_id]:ext_edges){
        auto& pos=clusters[c_id].verts;
        auto& idx=clusters[c_id].indexes;
        vec3 p0=pos[idx[e_id]];
        vec3 p1=pos[idx[cycle3(e_id)]];
        edge_ht.add(::hash({p0,p1}),i);
        for(u32 j:edge_ht[::hash({p1,p0})]){
            auto [c_id1,e_id1]=ext_edges[j];
            auto& pos1=clusters[c_id1].verts;
            auto& idx1=clusters[c_id1].indexes;
            
            if(pos1[idx1[e_id1]]==p1&&pos1[idx1[cycle3(e_id1)]]==p0){
                edge_link.increase_edge_cost(i,j,1);
                edge_link.increase_edge_cost(j,i,1);
            }
        }
        i++;
    }
}

void build_clusters_graph(
    const Graph& edge_link,
    const vector<u32>& mp,
    u32 num_cluster,
    Graph& graph
){
    graph.init(num_cluster);
    u32 u=0;
    for(const auto& emp:edge_link.g){
        for(auto [v,w]:emp){
            graph.increase_edge_cost(mp[u],mp[v],1);
        }
        u++;
    }
}

void group_clusters(
    vector<Cluster>& clusters,
    u32 offset,
    u32 num_cluster,
    vector<ClusterGroup>& cluster_groups,
    u32 mip_level
){
    span<const Cluster> clusters_view(clusters.begin()+offset,num_cluster);

    //取出每个cluster的边界，并建立边id到簇id的映射
    vector<u32> mp; //edge_id to cluster_id
    vector<u32> mp1; //cluster_id to first_edge_id
    vector<pair<u32,u32>> ext_edges;
    u32 i=0;
    for(auto& cluster:clusters_view){
        assert(cluster.mip_level==mip_level);
        mp1.push_back(mp.size());
        for(u32 e:cluster.external_edges){
            ext_edges.push_back({i,e});
            mp.push_back(i);
        }
        i++;
    }
    Graph edge_link,graph;
    build_clusters_edge_link(clusters_view,ext_edges,edge_link);
    build_clusters_graph(edge_link,mp,num_cluster,graph);

    Partitioner partitioner;
    partitioner.partition(graph,ClusterGroup::group_size-4,ClusterGroup::group_size);

    //todo: 包围盒
    for(auto [l,r]:partitioner.ranges){
        cluster_groups.push_back({});
        auto& group=cluster_groups.back();
        group.mip_level=mip_level;

        for(u32 i=l;i<r;i++){
            u32 c_id=partitioner.node_id[i];
            clusters[c_id+offset].group_id=cluster_groups.size()-1;
            group.clusters.push_back(c_id+offset);
            for(u32 e_idx=mp1[c_id];e_idx<mp.size()&&mp[e_idx]==c_id;e_idx++){
                bool is_external=false; 
                for(auto [adj_e,_]:edge_link.g[e_idx]){
                    u32 adj_cl=partitioner.sort_to[mp[adj_e]];
                    if(adj_cl<l||adj_cl>=r){
                        is_external=true;
                        break;
                    }
                }
                if(is_external){
                    u32 e=ext_edges[e_idx].second;
                    group.external_edges.push_back({c_id+offset,e});
                }
            }
        }
    }
}


//将多个三角形簇（Cluster）合并生成父级簇（Parent Cluster），以构建层次化的细节等级（LOD，Level of Detail）
void build_parent_clusters(
    ClusterGroup& cluster_group,  // 输入的簇组，包含多个簇及其外部边信息
    std::vector<Cluster>& clusters  // 所有簇的集合，最终结果簇将添加到这里
){
    //初始化集合
    vector<vec3> pos;                  // 存储所有簇的顶点位置
    vector<u32> idx;                   // 存储所有簇的三角形索引
    vector<Sphere> lod_bounds;         // 存储簇的LOD边界（球体）
    f32 max_parent_lod_error = 0;      // 存储父级簇的最大LOD误差值
    u32 i_ofs = 0;                     // 顶点偏移量，用于更新索引

    //遍历簇：收集簇的顶点、索引、LOD边界，并更新父级簇的LOD误差值，确保父级的误差大于等于子级
    for(u32 c:cluster_group.clusters){   // 遍历簇组中的每个簇
        auto& cluster=clusters[c];       // 获取当前簇
        for(vec3 p:cluster.verts) pos.push_back(p);   // 将当前簇的所有顶点加入pos
        for(u32 i:cluster.indexes) idx.push_back(i+i_ofs);   // 更新索引，加入idx
        i_ofs+=cluster.verts.size();             // 更新顶点偏移量
        lod_bounds.push_back(cluster.lod_bounds);        // 存储每个簇的LOD边界
        // 更新最大LOD误差
        max_parent_lod_error=max(max_parent_lod_error,cluster.lod_error); //强制父节点的error大于等于子节点  
    }


    
    Sphere parent_lod_bound=Sphere::from_spheres(lod_bounds.data(),lod_bounds.size());// 计算父级簇的包围球

    MeshSimplifier simplifier(pos.data(),pos.size(),idx.data(),idx.size());
    HashTable edge_ht(cluster_group.external_edges.size());// 哈希表，用于存储外部边界信息
    u32 i=0;

    //处理外部边：对于每个外部边，将其顶点坐标锁定，避免简化过程中这些顶点发生移动。哈希表用于快速查找外部边的信息
    for(auto [c,e]:cluster_group.external_edges){
        auto& pos = clusters[c].verts;         // 获取外部边对应簇的顶点
        auto& idx = clusters[c].indexes;       // 获取外部边对应的索引
        vec3 p0 = pos[idx[e]], p1 = pos[idx[cycle3(e)]];  // 获取边的两个顶点
        edge_ht.add(::hash({ p0, p1 }), i);      // 将边哈希存入哈希表
        simplifier.lock_position(p0);          // 锁定简化过程中这两个顶点的坐标
        simplifier.lock_position(p1);
        i++;
    }


    //简化簇并更新数据
    simplifier.simplify((Cluster::cluster_size-2)*(cluster_group.clusters.size()/2));
    pos.resize(simplifier.remaining_vertex_count()); // 调整顶点数量
    idx.resize(simplifier.remaining_triangle_count()*3); // 调整三角形索引数量

    max_parent_lod_error=max(max_parent_lod_error,sqrt(simplifier.max_error()));

    //构建邻接图并划分簇：利用图数据结构建立顶点的邻接关系，并通过分区算法划分新的簇
    Graph edge_link, graph;                    // 定义图结构，用于存储边的连接关系
    build_adjacency_edge_link(pos, idx, edge_link);   // 构建边的连接关系
    build_adjacency_graph(edge_link, graph);    // 基于边的关系构建图

    Partitioner partitioner;                    // 定义分区器，用于将顶点和三角形划分成簇
    partitioner.partition(graph, Cluster::cluster_size - 4, Cluster::cluster_size); // 划分簇


    //构建簇并处理外部边：对于每个簇，将顶点和三角形按照邻接关系划分，并判断顶点是否为外部边的一部分
    for (auto [l, r] : partitioner.ranges) {     // 遍历每个组
        clusters.push_back({});                 // 创建新簇并加入到簇列表
        Cluster& cluster = clusters.back();     // 获取新创建的簇

        unordered_map<u32, u32> mp;             // 哈希表，用于顶点索引的重映射
        for (u32 i = l; i < r; i++) {
            u32 t_idx = partitioner.node_id[i];  // 获取三角形索引
            for (u32 k = 0; k < 3; k++) {
                u32 e_idx = t_idx * 3 + k;      // 获取当前三角形的边索引
                u32 v_idx = idx[e_idx];         // 获取顶点索引
                if (mp.find(v_idx) == mp.end()) {  // 如果顶点没有被映射，进行映射
                    mp[v_idx] = cluster.verts.size();
                    cluster.verts.push_back(pos[v_idx]); // 将顶点加入新簇
                }
                bool is_external = false;
                for (auto [adj_edge, _] : edge_link.g[e_idx]) {  // 遍历邻接边，检查是否为外部边
                    u32 adj_tri = partitioner.sort_to[adj_edge / 3];
                    if (adj_tri < l || adj_tri >= r) {  // 不在同一分区，说明是外部边
                        is_external = true;
                        break;
                    }
                }
                vec3 p0 = pos[v_idx], p1 = pos[idx[cycle3(e_idx)]];  // 获取边的两个顶点
                if (!is_external) {  // 检查是否在外部边哈希表中
                    for (u32 j : edge_ht[::hash({ p0, p1 })]) {
                        auto [c, e] = cluster_group.external_edges[j];
                        auto& pos = clusters[c].verts;
                        auto& idx = clusters[c].indexes;
                        if (p0 == pos[idx[e]] && p1 == pos[idx[cycle3(e)]]) {
                            is_external = true;
                            break;
                        }
                    }
                }

                if (is_external) {   // 如果是外部边，记录索引
                    cluster.external_edges.push_back(cluster.indexes.size());
                }
                cluster.indexes.push_back(mp[v_idx]);  // 将顶点索引加入簇
            }
        }


        cluster.mip_level = cluster_group.mip_level + 1; // 设置父级簇的层次等级
        cluster.sphere_bounds = Sphere::from_points(cluster.verts.data(), cluster.verts.size()); // 计算父级簇的包围球
        cluster.lod_bounds = parent_lod_bound;    // 设置LOD边界，确保父级簇包围子级
        cluster.lod_error = max_parent_lod_error; // 设置最大LOD误差
        cluster.box_bounds = cluster.verts[0];    // 计算包围盒
        for (vec3 p : cluster.verts) cluster.box_bounds = cluster.box_bounds + p; // 包围盒的更新

        if (cluster.verts.size() >= 256) {
            int a = 0; //
        }
    }
    cluster_group.lod_bounds=parent_lod_bound;       // 更新簇组的LOD边界
    cluster_group.max_parent_lod_error=max_parent_lod_error;  // 更新最大LOD误差
}
