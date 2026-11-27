#include "bit_array.h"
#include "hash_table.h"
#include "heap.h"
#include "../util/vec_math.h"
#include <vector>
#include <assert.h>
#include <algorithm>
#include "../mesh/mesh_util.h"
#include "mesh_simplify.h"

using namespace std;

// 表示一个二次曲面，用于网格简化
struct Quadric {
    f64 a2, b2, c2, d2;  // 二次项的系数
    f64 ab, ac, ad;      // 混合项的系数
    f64 bc, bd, cd;      // 混合项的系数

    // 默认构造函数，初始化系数为零
    Quadric() {
        memset(this, 0, sizeof(f64) * 10);  // 将所有成员置为零
    }

    // 用三个三维点初始化二次曲面
    Quadric(dvec3 p0, dvec3 p1, dvec3 p2) {
        dvec3 n = normalize(cross(p1 - p0, p2 - p0));  // 计算法向量
        auto [a, b, c] = n;  // 提取法向量的分量
        f64 d = -dot(n, p0); // 计算到原点的距离
        // 计算二次曲面的系数
        a2 = a * a, b2 = b * b, c2 = c * c, d2 = d * d;
        ab = a * b, ac = a * c, ad = a * d;
        bc = b * c, bd = b * d, cd = c * d;
    }

    // 将另一个二次曲面添加到当前二次曲面
    void add(Quadric b) {
        f64* t1 = (f64*)this;  // 指向当前二次曲面系数的指针
        f64* t2 = (f64*)&b;    // 指向传入二次曲面系数的指针
        for (u32 i = 0; i < 10; i++) t1[i] += t2[i];  // 将两个二次曲面的系数相加
    }

    // 计算并返回给定点的最小化位置
    bool get(vec3& p) {
        dmat4 m, inv;  // 定义矩阵和逆矩阵
        // 设置二次曲面的系数到矩阵
        m.set_col(0, { a2, ab, ac, 0 });
        m.set_col(1, { ab, b2, bc, 0 });
        m.set_col(2, { ac, bc, c2, 0 });
        m.set_col(3, { ad, bd, cd, 1 });
        if (!invert(m, inv)) return false;  // 计算矩阵的逆，如果失败返回false
        dvec4 v = inv.col[3];  // 取逆矩阵的第三列
        p = { (f32)v.x, (f32)v.y, (f32)v.z };  // 将结果存入点p
        return true;  // 返回成功
    }

    // 计算给定点的二次曲面值
    f32 evaluate(vec3 p) {
        f32 res = a2 * p.x * p.x + 2 * ab * p.x * p.y + 2 * ac * p.x * p.z + 2 * ad * p.x
            + b2 * p.y * p.y + 2 * bc * p.y * p.z + 2 * bd * p.y
            + c2 * p.z * p.z + 2 * cd * p.z + d2;
        return res <= 0.f ? 0.f : res;  // 如果结果小于等于0，返回0；否则返回结果
    }
};

// 网格简化的实现类
class MeshSimplifierImpl final : public MeshSimplifier {
public:
    u32 num_vert;  // 顶点数量
    u32 num_index; // 索引数量
    u32 num_tri;   // 三角形数量

    vec3* verts;   // 顶点数组
    u32* indexes;  // 索引数组

    HashTable vert_ht;  // 顶点哈希表
    HashTable corner_ht;  // 边角哈希表
    vector<u32> vert_refs;  // 顶点引用计数
    vector<u8> flags;  // 标志位
    BitArray tri_removed;  // 已删除三角形的位数组

    enum flag {
        AdjMask = 1,  // 邻接标志
        LockMask = 2  // 锁定标志
    };

    vector<pair<vec3, vec3>> edges;  // 边的集合
    HashTable edge0_ht;  // 边哈希表
    HashTable edge1_ht;  // 边哈希表
    Heap heap;  // 堆结构

    vector<u32> move_vert;    // 移动的顶点
    vector<u32> move_corner;  // 移动的角落
    vector<u32> move_edge;    // 移动的边
    vector<u32> reevaluate_edge; // 重新评估的边

    vector<Quadric> tri_quadrics;  // 三角形的二次曲面集合

    f32 max_error;  // 最大误差
    u32 remaining_vertex_count;  // 剩余顶点数量
    u32 remaining_triangle_count;    // 剩余三角形数量

    // 构造函数
    MeshSimplifierImpl(vec3* verts, u32 num_vert, u32* indexes, u32 num_index);
    ~MeshSimplifierImpl() {}

    // 哈希函数
    u32 hash(const vec3& v) {
        union { f32 f; u32 u; } x, y, z;
        x.f = (v.x == 0.f ? 0 : v.x);
        y.f = (v.y == 0.f ? 0 : v.y);
        z.f = (v.z == 0.f ? 0 : v.z);
        return murmur_mix(murmur_add(murmur_add(x.u, y.u), z.u)); // 返回哈希值
    }

    void set_vert_idx(u32 corner, u32 idx);  // 设置顶点索引
    void remove_if_vert_duplicate(u32 corner);  // 移除重复的顶点
    bool is_tri_duplicate(u32 tri_idx);  // 检查三角形是否重复
    bool are_collinear(const vec3& a, const vec3& b, const vec3& c, double epsilon = 1e-7); // 三点共线
    void fixup_tri(u32 tri_idx);  // 修复三角形
    bool add_edge_ht(vec3& p0, vec3& p1, u32 idx);  // 添加边到哈希表

    //void calc_tri_quadric(u32 tri_idx);  // 计算三角形的二次曲面
    void gather_adj_tris(vec3 p, vector<u32>& tris, bool& lock);  // 收集邻接三角形
    f32 evaluate(vec3 p0, vec3 p1, bool merge);  // 评估两个点之间的误差
    void lock_position(vec3 p);  // 锁定位置
    // bool is_position_locked(vec3 p);  // 检查位置是否被锁定
    void simplify(u32 target_triangle_count);  // 简化网格到目标三角形数量
    void compact();  // 压缩网格

    void begin_merge(vec3 p);  // 开始合并
    void end_merge();  // 结束合并
};


MeshSimplifierImpl::MeshSimplifierImpl(vec3* _verts,u32 _num_vert,u32* _indexes,u32 _num_index)
    :num_vert(_num_vert),num_index(_num_index),num_tri(num_index/3)
    ,verts(_verts),indexes(_indexes)
    ,vert_ht(num_vert),vert_refs(num_vert),corner_ht(num_index)
    ,tri_removed(num_tri),flags(num_index)
{
    remaining_vertex_count = num_vert;   // 初始化剩余顶点数量
    remaining_triangle_count = num_tri;      // 初始化剩余三角形数量

    // 将每个顶点添加到哈希表中
    for (u32 i = 0; i < num_vert; i++) {
        vert_ht.add(hash(verts[i]), i);  // 使用哈希值和索引添加到顶点哈希表
    }

    // 计算期望的边数量，取决于三角形和顶点的数量
    u32 exp_num_edge = min(min(num_index, 3 * num_vert - 6), num_tri + num_vert);
    edges.reserve(exp_num_edge);          // 预留边的存储空间
    edge0_ht.resize(exp_num_edge);        // 调整边哈希表的大小
    edge1_ht.resize(exp_num_edge);        // 调整第二个边哈希表的大小

    // 遍历所有索引，构建边和角落哈希表
    for (u32 corner = 0; corner < num_index; corner++) {
        u32 v_idx = indexes[corner];  // 获取当前角落的顶点索引
        vert_refs[v_idx]++;           // 增加该顶点的引用计数
        const vec3& p = verts[v_idx]; // 获取顶点的位置
        corner_ht.add(hash(p), corner); // 使用哈希值和索引添加到角落哈希表

        // 获取当前角落的顶点和下一个顶点，形成一条边
        vec3 p0 = p;
        vec3 p1 = verts[indexes[cycle3(corner)]]; // 获取循环索引的下一个顶点
        // 如果边成功添加到哈希表，则将边添加到边集合中
        if (add_edge_ht(p0, p1, edges.size())) {
            edges.push_back({ p0, p1 }); // 添加边到集合
        }
    }
}


// 锁定特定位置的函数
void MeshSimplifierImpl::lock_position(vec3 p){
    // 遍历与位置 p 相关的所有角落
    for (u32 i : corner_ht[hash(p)]) {
        // 检查角落对应的顶点是否与给定位置相同
        if (verts[indexes[i]] == p) {
            flags[i] |= LockMask; // 如果相同，则设置锁定标志
        }
    }
}

// bool MeshSimplifierImpl::is_position_locked(vec3 p){
//     for(u32 i:corner_ht[hash(p)]){
//         if(verts[indexes[i]]==p){
//             if(flags[i]&LockMask) return true;
//             else return false;
//         }
//     }
//     return false;
// }

// 添加边到哈希表，如果边已存在则返回false
bool MeshSimplifierImpl::add_edge_ht(vec3& p0, vec3& p1, u32 idx) {
    u32 h0 = hash(p0), h1 = hash(p1);  // 计算两个点的哈希值
    if (h0 > h1) swap(h0, h1), swap(p0, p1);  // 确保 h0 小于或等于 h1

    // 检查边是否已存在于哈希表
    for (u32 i : edge0_ht[h0]) {
        auto& e = edges[i];  // 获取边的引用
        if (e.first == p0 && e.second == p1) return false;  // 如果边已存在，返回false
    }

    // 将边添加到哈希表
    edge0_ht.add(h0, idx);  // 添加到第一个边哈希表
    edge1_ht.add(h1, idx);  // 添加到第二个边哈希表
    return true;  // 返回true表示成功添加
}

// 设置顶点索引
void MeshSimplifierImpl::set_vert_idx(u32 corner, u32 idx) {
    u32& v_idx = indexes[corner];  // 获取当前角落的顶点索引
    assert(v_idx != ~0u);  // 确保当前索引有效
    assert(vert_refs[v_idx] > 0);  // 确保当前顶点被引用

    if (v_idx == idx) return;  // 如果新索引与当前索引相同，直接返回

    // 减少当前顶点的引用计数
    if (--vert_refs[v_idx] == 0) {
        vert_ht.remove(hash(verts[v_idx]), v_idx);  // 如果引用计数为0，移除哈希表中的顶点
        remaining_vertex_count--;  // 减少剩余顶点数量
    }

    v_idx = idx;  // 更新索引
    if (v_idx != ~0u) vert_refs[v_idx]++;  // 增加新索引的引用计数
}

// 移除重复的顶点，将角落赋值为第一个遇到的相同点
void MeshSimplifierImpl::remove_if_vert_duplicate(u32 corner) {
    u32 v_idx = indexes[corner];  // 获取当前角落的顶点索引
    vec3& v = verts[v_idx];  // 获取当前顶点的位置
    // 遍历与当前顶点相同哈希值的所有顶点
    for (u32 i : vert_ht[hash(v)]) {
        if (i == v_idx) break;  // 如果找到自身，直接跳出
        if (v == verts[i]) {  // 如果找到相同的顶点
            set_vert_idx(corner, i);  // 更新角落索引为相同顶点的索引
            break;  // 跳出循环
        }
    }
}

bool MeshSimplifierImpl::are_collinear(const vec3& a, const vec3& b, const vec3& c, double epsilon) {
    // 计算两个向量：从a指向b，从a指向c
    vec3 ab = b - a;
    vec3 ac = c - a;

    // 计算叉积向量
    vec3 cross;
    cross.x = ab.y * ac.z - ab.z * ac.y;
    cross.y = ab.z * ac.x - ab.x * ac.z;
    cross.z = ab.x * ac.y - ab.y * ac.x;

    // 计算叉积模长的平方
    double crossNormSq = cross.x * cross.x + cross.y * cross.y + cross.z * cross.z;

    // 判断叉积是否接近零向量
    return crossNormSq < epsilon * epsilon;
}


// 检查给定的三角形是否重复
bool MeshSimplifierImpl::is_tri_duplicate(u32 tri_idx) {
    // 获取当前三角形的三个顶点索引
    u32 i0 = indexes[tri_idx * 3 + 0];  // 第一个顶点索引
    u32 i1 = indexes[tri_idx * 3 + 1];  // 第二个顶点索引
    u32 i2 = indexes[tri_idx * 3 + 2];  // 第三个顶点索引

    // 遍历与第一个顶点相同哈希值的所有角落
    for (u32 i : corner_ht[hash(verts[i0])]) {
        // 如果找到的索引不是当前三角形的第一个角落
        if (i != tri_idx * 3) {
            // 检查是否有相同的三角形
            // i0, i1, i2 与当前角落的索引进行比较
            if (i0 == indexes[i] &&
                i1 == indexes[cycle3(i)] &&
                i2 == indexes[cycle3(i, 2)]) {
                return true;  // 如果找到重复的三角形，返回true
            }
        }
    }
    return false;  // 如果没有找到重复的三角形，返回false
}


void MeshSimplifierImpl::fixup_tri(u32 tri_idx){
    // 确保在调用该函数时，指定的三角形没有被标记为删除
    assert(!tri_removed[tri_idx]);
    // 获取三角形的三个顶点的位置
    const vec3& p0=verts[indexes[tri_idx*3+0]];
    const vec3& p1=verts[indexes[tri_idx*3+1]];
    const vec3& p2=verts[indexes[tri_idx*3+2]];

    // 标记三角形是否被删除的标志
    bool is_removed=false;

    // 检查三角形是否有效，如果任意两个顶点重合，则标记为删除
    if(!is_removed){
        is_removed=(p0==p1)||(p1==p2)||(p2==p0);// 顶点相等检查
    }

    // 如果三角形未标记为删除，检查并去除重复的顶点
    if(!is_removed){
        for(u32 k=0;k<3;k++) remove_if_vert_duplicate(tri_idx*3+k); // 检查并移除重复顶点
        is_removed=is_tri_duplicate(tri_idx);  // 检查三角形是否是重复的
    }

    // 如果三点共线，删除
    if (!is_removed) {
        is_removed = are_collinear(p0, p1, p2);
    }

    // 如果三角形被标记为删除，更新相关数据
    if(is_removed){
        tri_removed.set_true(tri_idx);// 将三角形标记为已删除
        remaining_triangle_count--; // 更新剩余三角形数量

        // 更新边缘哈希表，去除与该三角形相关的边
        for(u32 k=0;k<3;k++){
            u32 corner=tri_idx*3+k;// 获取三角形的角索引
            u32 v_idx=indexes[corner]; // 获取对应的顶点索引
            corner_ht.remove(hash(verts[v_idx]),corner);// 从哈希表中移除边缘
            set_vert_idx(corner,~0u);// 将角的顶点索引设置为无效
        }
    }
    // 如果三角形有效，计算其四次元指标（Quadric）
    else tri_quadrics[tri_idx]=Quadric(p0,p1,p2);
}

// 收集与给定点相邻的三角形
void MeshSimplifierImpl::gather_adj_tris(vec3 p, vector<u32>& tris, bool& lock) {
    // 遍历与点 p 具有相同哈希值的所有角落
    for (u32 i : corner_ht[hash(p)]) {
        // 检查当前角落的顶点是否与给定点 p 相同
        if (verts[indexes[i]] == p) {
            u32 tri_idx = i / 3;  // 计算当前角落对应的三角形索引
            // 检查当前三角形是否已标记为邻接
            if ((flags[tri_idx * 3] & AdjMask) == 0) {
                flags[tri_idx * 3] |= AdjMask;  // 标记三角形为邻接
                tris.push_back(tri_idx);  // 将三角形索引添加到结果列表中
            }
            // 检查当前三角形是否被锁定
            if (flags[i] & LockMask) {
                lock = true;  // 设置锁定标志
            }
        }
    }
}

// 评估两个点之间的误差，并根据需要合并
float MeshSimplifierImpl::evaluate(vec3 p0, vec3 p1, bool merge) {
    if (p0 == p1) return 0.f;  // 如果两个点相同，返回0

    f32 error = 0;  // 初始化误差值

    vector<u32> adj_tris;  // 存储相邻的三角形索引
    bool lock0 = false, lock1 = false;  // 初始化锁定状态
    gather_adj_tris(p0, adj_tris, lock0);  // 收集与 p0 相邻的三角形
    gather_adj_tris(p1, adj_tris, lock1);  // 收集与 p1 相邻的三角形

    // 如果没有相邻三角形，返回0
    if (adj_tris.size() == 0) return 0.f;
    // 如果相邻三角形数量超过24，增加误差值
    if (adj_tris.size() > 24) {
        error += 0.5 * (adj_tris.size() - 24);
    }

    Quadric q;  // 创建一个四次曲面对象
    // 将所有相邻三角形的四次曲面相加
    for (u32 i : adj_tris) {
        q.add(tri_quadrics[i]);
    }
    vec3 p = (p0 + p1) * 0.5f;  // 计算 p0 和 p1 的中点

    // 定义一个位置有效性检查的lambda函数
    auto is_valid_pos = [&](vec3 p) -> bool {
        // 如果 p 超出 p0 和 p1 的距离的两倍，返回false
        if (length(p - p0) + length(p - p1) > 2 * length(p0 - p1))
            return false;
        return true;
        };

    // 根据锁定状态调整点的位置
    if (lock0 && lock1) error += 1e8;  // 如果两个点都被锁定，增加巨大的误差
    if (lock0 && !lock1) p = p0;  // 如果只有 p0 被锁定，设置 p 为 p0
    else if (!lock0 && lock1) p = p1;  // 如果只有 p1 被锁定，设置 p 为 p1
    else if (!q.get(p)) p = (p0 + p1) * 0.5f;  // 如果无效，重新计算中点
    if (!is_valid_pos(p)) {
        p = (p0 + p1) * 0.5f;  // 如果不合法，设置为中点
    }
    error += q.evaluate(p);  // 评估四次曲面在点 p 处的值并加入误差

    // 如果需要合并
    if (merge) {
        begin_merge(p0), begin_merge(p1);  // 开始合并过程
        // 遍历相邻的三角形，更新顶点位置
        for (u32 i : adj_tris) {
            for (u32 k = 0; k < 3; k++) {
                u32 corner = i * 3 + k;  // 获取三角形的每个角落
                vec3& pos = verts[indexes[corner]];  // 获取角落的顶点位置
                // 如果该顶点是 p0 或 p1，则更新为 p
                if (pos == p0 || pos == p1) {
                    pos = p;  // 更新位置
                    if (lock0 || lock1) flags[corner] |= LockMask;  // 如果锁定，则设置标志
                }
            }
        }
        // 更新边的相关信息
        for (u32 i : move_edge) {
            auto& e = edges[i];
            if (e.first == p0 || e.first == p1) e.first = p;  // 更新边的第一个点
            if (e.second == p0 || e.second == p1) e.second = p;  // 更新边的第二个点
        }
        end_merge();  // 结束合并过程

        vector<u32> adj_verts;  // 存储相邻的顶点
        for (u32 i : adj_tris) {
            for (u32 k = 0; k < 3; k++) {
                adj_verts.push_back(indexes[i * 3 + k]);  // 添加每个三角形的顶点
            }
        }
        sort(adj_verts.begin(), adj_verts.end());  // 对顶点进行排序
        adj_verts.erase(unique(adj_verts.begin(), adj_verts.end()), adj_verts.end());  // 去除重复顶点

        // 更新边的状态
        for (u32 v_idx : adj_verts) {
            u32 h = hash(verts[v_idx]);  // 计算哈希值
            for (u32 i : edge0_ht[h]) {
                if (edges[i].first == verts[v_idx]) {
                    if (heap.is_present(i)) {
                        heap.remove(i);  // 从堆中移除该边
                        reevaluate_edge.push_back(i);  // 标记为需要重新评估
                    }
                }
            }
            for (u32 i : edge1_ht[h]) {
                if (edges[i].second == verts[v_idx]) {
                    if (heap.is_present(i)) {
                        heap.remove(i);  // 从堆中移除该边
                        reevaluate_edge.push_back(i);  // 标记为需要重新评估
                    }
                }
            }
        }
        // 修复相邻的三角形
        for (u32 i : adj_tris) {
            fixup_tri(i);
        }
    }
    // 清除邻接标志
    for (u32 i : adj_tris) {
        flags[i * 3] &= (~AdjMask);
    }
    return error;  // 返回误差值
}

// 开始合并操作
void MeshSimplifierImpl::begin_merge(vec3 p) {
    u32 h = hash(p);  // 计算点 p 的哈希值
    // 遍历与 p 相关的所有顶点
    for (u32 i : vert_ht[h]) {
        if (verts[i] == p) {
            vert_ht.remove(h, i);  // 从顶点哈希表中移除
            move_vert.push_back(i);  // 将该顶点标记为移动
        }
    }
    // 遍历与 p 相关的所有角落
    for (u32 i : corner_ht[h]) {
        if (verts[indexes[i]] == p) {
            corner_ht.remove(h, i);  // 从角落哈希表中移除
            move_corner.push_back(i);  // 将该角落标记为移动
        }
    }
    // 遍历与 p 相关的所有边
    for (u32 i : edge0_ht[h]) {
        if (edges[i].first == p) {
            edge0_ht.remove(hash(edges[i].first), i);  // 从边哈希表中移除
            edge1_ht.remove(hash(edges[i].second), i);
            move_edge.push_back(i);  // 将该边标记为移动
        }
    }
    for (u32 i : edge1_ht[h]) {
        if (edges[i].second == p) {
            edge0_ht.remove(hash(edges[i].first), i);  // 从边哈希表中移除
            edge1_ht.remove(hash(edges[i].second), i);
            move_edge.push_back(i);  // 将该边标记为移动
        }
    }
}

// 结束合并操作
void MeshSimplifierImpl::end_merge() {
    // 将移动的顶点重新添加到哈希表中
    for (u32 i : move_vert) {
        vert_ht.add(hash(verts[i]), i);
    }
    // 将移动的角落重新添加到哈希表中
    for (u32 i : move_corner) {
        corner_ht.add(hash(verts[indexes[i]]), i);
    }
    // 处理移动的边
    for (u32 i : move_edge) {
        auto& e = edges[i];
        // 如果边的两个点相同或添加边失败，移除该边
        if (e.first == e.second || !add_edge_ht(e.first, e.second, i)) {
            heap.remove(i);
        }
    }
    // 清空移动列表
    move_vert.clear();
    move_corner.clear();
    move_edge.clear();
}


void MeshSimplifierImpl::simplify(u32 target_triangle_count) {
    // 将四次元矩阵数组的大小调整为当前三角形的数量
    tri_quadrics.resize(num_tri);

    // 对每个三角形进行处理和修复（例如去除重复的三角形或顶点）
    for (u32 i = 0; i < num_tri; i++) fixup_tri(i);

    // 如果剩余的三角形数已经小于或等于目标数量，直接压缩数据并返回
    if (remaining_triangle_count <= target_triangle_count) {
        compact();
        return;
    }

    // 调整堆的大小，使其等于边的数量（用于边折叠）
    heap.resize(edges.size());
    u32 i = 0;

    // 遍历所有边，计算每条边的误差值并将其添加到堆中
    for (auto& e : edges) {
        f32 error = evaluate(e.first, e.second, false); // 计算边的折叠误差
        heap.add(error, i); // 将误差和边的索引添加到堆中
        i++;
    }

    // 初始化最大误差
    max_error = 0;

    // 开始对堆中的边进行处理，按误差最小的边开始折叠
    while (!heap.empty()) {
        // 获取误差最小的边的索引
        u32 e_idx = heap.top();

        // 如果边的误差过大（超过1e6），则终止简化过程
        if (heap.get_key(e_idx) >= 1e6) break;

        // 从堆中删除该边
        heap.pop();

        // 获取对应的边，删除该边的哈希记录
        auto& e = edges[e_idx];
        edge0_ht.remove(hash(e.first), e_idx);
        edge1_ht.remove(hash(e.second), e_idx);

        // 重新计算边折叠后的误差，并更新最大误差
        f32 error = evaluate(e.first, e.second, true); // 真正折叠这条边
        if (error > max_error) max_error = error; // 更新最大误差

        // 如果剩余的三角形数已经小于或等于目标数量，终止简化
        if (remaining_triangle_count <= target_triangle_count) break;

        // 重新评估受影响的边，并更新堆中的误差值
        for (u32 i : reevaluate_edge) {
            auto& e = edges[i];
            f32 error = evaluate(e.first, e.second, false);
            heap.add(error, i); // 重新将边添加到堆中
        }
        reevaluate_edge.clear(); // 清空重新评估的边列表
    }

    // 压缩数据，移除无效的顶点和三角形
    compact();
}


// 压缩顶点和三角形索引，移除无效的引用
void MeshSimplifierImpl::compact() {
    u32 v_cnt = 0;  // 用于计数有效顶点的数量
    // 遍历所有顶点
    for (u32 i = 0; i < num_vert; i++) {
        // 如果顶点被引用
        if (vert_refs[i] > 0) {
            // 将当前有效顶点的位置复制到新的位置
            if (i != v_cnt) verts[v_cnt] = verts[i];
            // 重用作下标，更新 vert_refs
            vert_refs[i] = v_cnt++;
        }
    }
    assert(v_cnt == remaining_vertex_count);  // 确保计数与剩余顶点数量一致

    u32 t_cnt = 0;  // 用于计数有效三角形的数量
    // 遍历所有三角形
    for (u32 i = 0; i < num_tri; i++) {
        // 如果三角形未被移除
        if (!tri_removed[i]) {
            // 更新三角形的索引为有效顶点的索引
            for (u32 k = 0; k < 3; k++) {
                indexes[t_cnt * 3 + k] = vert_refs[indexes[i * 3 + k]];
            }
            t_cnt++;  // 有效三角形计数增加
        }
    }
    assert(t_cnt == remaining_triangle_count);  // 确保计数与剩余三角形数量一致
}

MeshSimplifier::MeshSimplifier(vec3* verts,u32 num_vert,u32* indexes,u32 num_index){
    impl=new MeshSimplifierImpl(verts,num_vert,indexes,num_index);
}

MeshSimplifier::~MeshSimplifier(){
    if(impl) delete (MeshSimplifierImpl*)impl;
}

// 锁定指定位置的顶点
void MeshSimplifier::lock_position(vec3 p){
    ((MeshSimplifierImpl*)impl)->lock_position(p);
}

// bool MeshSimplifier::is_position_locked(vec3 p){
//     return ((MeshSimplifierImpl*)impl)->is_position_locked(p);
// }

// 简化网格到目标三角形数量
void MeshSimplifier::simplify(u32 target_triangle_count){
    ((MeshSimplifierImpl*)impl)->simplify(target_triangle_count);
}

// 获取剩余有效顶点数量
u32 MeshSimplifier::remaining_vertex_count(){
    return ((MeshSimplifierImpl*)impl)->remaining_vertex_count;
}

// 获取剩余有效三角形数量
u32 MeshSimplifier::remaining_triangle_count(){
    return ((MeshSimplifierImpl*)impl)->remaining_triangle_count;
}

// 获取最大误差值
f32 MeshSimplifier::max_error(){
    return ((MeshSimplifierImpl*)impl)->max_error;
}