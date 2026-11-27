#pragma once
#include "../util/vec_math.h"
#include "../util/types.h"
#include <vector>
#include <algorithm>
#include <limits>
#include <cmath>
#include <array>

// ── AABB bounds ────────────────────────────────────────────────────────────
struct CpuBounds {
    vec3 b_min, b_max;

    CpuBounds() : b_min{1e9f, 1e9f, 1e9f}, b_max{-1e9f, -1e9f, -1e9f} {}

    void expand(const vec3& p) {
        b_min.x = p.x < b_min.x ? p.x : b_min.x;
        b_min.y = p.y < b_min.y ? p.y : b_min.y;
        b_min.z = p.z < b_min.z ? p.z : b_min.z;
        b_max.x = p.x > b_max.x ? p.x : b_max.x;
        b_max.y = p.y > b_max.y ? p.y : b_max.y;
        b_max.z = p.z > b_max.z ? p.z : b_max.z;
    }

    void expand(const CpuBounds& b) { expand(b.b_min); expand(b.b_max); }

    vec3 center() const {
        return {(b_min.x + b_max.x) * 0.5f,
                (b_min.y + b_max.y) * 0.5f,
                (b_min.z + b_max.z) * 0.5f};
    }

    vec3 diagonal() const { return b_max - b_min; }

    f32 area() const {
        vec3 d = diagonal();
        return (d.x * (d.y + d.z) + d.y * d.z) * 2.f;
    }

    // Slab test with precomputed inverse direction (matching CPUBVH9)
    bool has_intersection(const vec3& ray_origin, const vec3& inv_dir,
                          f32 t_min, f32 t_max) const {
        vec3 t1{(b_min.x - ray_origin.x) * inv_dir.x,
                (b_min.y - ray_origin.y) * inv_dir.y,
                (b_min.z - ray_origin.z) * inv_dir.z};
        vec3 t2{(b_max.x - ray_origin.x) * inv_dir.x,
                (b_max.y - ray_origin.y) * inv_dir.y,
                (b_max.z - ray_origin.z) * inv_dir.z};

        f32 near = fmax(fmax(fmin(t1.x, t2.x), fmin(t1.y, t2.y)), fmin(t1.z, t2.z));
        f32 far  = fmin(fmin(fmax(t1.x, t2.x), fmax(t1.y, t2.y)), fmax(t1.z, t2.z));

        if (near <= t_min && far >= t_max) return false;
        return fmax(near, t_min) <= fmin(far, t_max);
    }
};

// ── Ray ─────────────────────────────────────────────────────────────────────
struct CpuRay {
    vec3 origin;
    vec3 direction;
    vec3 inv_direction;   // 1/dir — precomputed for fast slab test
    i32 dir_neg[3];       // direction sign bits: 1 if negative

    CpuRay(const vec3& o, const vec3& d) : origin(o), direction(d) {
        inv_direction = {1.f / d.x, 1.f / d.y, 1.f / d.z};
        dir_neg[0] = d.x < 0 ? 1 : 0;
        dir_neg[1] = d.y < 0 ? 1 : 0;
        dir_neg[2] = d.z < 0 ? 1 : 0;
    }
};

// ── Triangle with Moeller-Trumbore intersection ──────────────────────────────
struct CpuTriangle {
    vec3 p0, p1, p2;

    // Ray-triangle intersection — returns t or negative if miss
    f32 intersect(const CpuRay& ray, f32 t_min, f32 t_max) const {
        vec3 e1 = p1 - p0;
        vec3 e2 = p2 - p0;
        vec3 s1 = cross(ray.direction, e2);
        f32 inv_det = 1.f / dot(s1, e1);

        vec3 s = ray.origin - p0;
        f32 u = dot(s1, s) * inv_det;
        if (u < 0 || u > 1) return -1.f;

        vec3 s2 = cross(s, e1);
        f32 v = dot(s2, ray.direction) * inv_det;
        if (v < 0 || u + v > 1) return -1.f;

        f32 t = dot(s2, e2) * inv_det;
        if (t > t_min && t < t_max) return t;
        return -1.f;
    }
};

// ── BVH intersection test statistics ────────────────────────────────────────
struct CpuBVHStats {
    u32 bounds_test_count = 0;    // number of AABB slab tests performed
    u32 triangle_test_count = 0;  // number of triangle intersection tests
    u32 bounds_depth = 0;         // BVH depth at hit/miss
    u32 leaf_tri_count = 0;       // number of triangles in the leaf node
    f32 hit_t = -1.f;             // ray t at closest hit, -1 = miss
    i32 hit_tri_idx = -1;         // which triangle was hit
};

// ── Flattened BVH node ─────────────────────────────────────────────────────
struct CpuBVHNode {
    CpuBounds bounds;
    u32 child1_or_elem;    // internal: right child index; leaf: first element index
    u32 elem_count;        // 0 = internal, >0 = leaf
    u32 depth;
    u32 split_axis;        // 0=X, 1=Y, 2=Z
};

// ── Tree node during construction ──────────────────────────────────────────
struct CpuBVHTreeNode {
    CpuBounds bounds;
    std::vector<u32> elem_indices;
    std::vector<CpuTriangle> triangles; // only populated at leaf nodes for tri BVH
    CpuBVHTreeNode* children[2] = {nullptr, nullptr};
    u32 depth = 0;
    u32 split_axis = 0;
};

// ── Pool allocator ─────────────────────────────────────────────────────────
struct CpuBVHAllocator {
    static constexpr u32 BLOCK_SIZE = 4096;
    std::vector<CpuBVHTreeNode*> blocks;
    u32 ptr = BLOCK_SIZE;

    CpuBVHTreeNode* alloc() {
        if (ptr == BLOCK_SIZE) {
            blocks.push_back(new CpuBVHTreeNode[BLOCK_SIZE]);
            ptr = 0;
        }
        return &blocks.back()[ptr++];
    }

    ~CpuBVHAllocator() { for (auto* b : blocks) delete[] b; }
};

// ── Main BVH class ─────────────────────────────────────────────────────────
class CpuBVH {
public:
    // ── Build BVH from list of AABBs (cluster mode) ─────────────────────────
    void build(const std::vector<CpuBounds>& aabbs, std::vector<u32>& out_depths) {
        clear();
        CpuBVHTreeNode* root = alloc_.alloc();
        for (u32 i = 0; i < (u32)aabbs.size(); i++) {
            root->elem_indices.push_back(i);
            root->bounds.expand(aabbs[i]);
        }
        root->depth = 1;

        recursive_split_aabbs(root, aabbs);
        recursive_flatten(root);

        out_depths.resize(aabbs.size());
        for (u32 i = 0; i < (u32)aabbs.size(); i++)
            out_depths[i] = query_depth(aabbs[i].center());
    }

    // ── Build triangle BVH from mesh positions+indices ─────────────────────
    // Returns per-TRIANGLE BVH depth in out_tri_depths
    void build_from_mesh(const std::vector<vec3>& positions,
                         const std::vector<u32>& indices,
                         std::vector<u32>& out_tri_depths) {
        clear();
        u32 tri_count = (u32)indices.size() / 3;
        if (tri_count == 0) return;

        // Build triangle list
        std::vector<CpuTriangle> tris(tri_count);
        std::vector<CpuBounds> tri_bounds(tri_count);
        for (u32 i = 0; i < tri_count; i++) {
            u32 i0 = indices[i * 3], i1 = indices[i * 3 + 1], i2 = indices[i * 3 + 2];
            tris[i] = {positions[i0], positions[i1], positions[i2]};
            tri_bounds[i].expand(tris[i].p0);
            tri_bounds[i].expand(tris[i].p1);
            tri_bounds[i].expand(tris[i].p2);
        }

        CpuBVHTreeNode* root = alloc_.alloc();
        for (u32 i = 0; i < tri_count; i++) {
            root->elem_indices.push_back(i);
            root->bounds.expand(tri_bounds[i]);
        }
        root->depth = 1;

        recursive_split_tris(root, tri_bounds, tris);
        recursive_flatten(root);

        // Collect per-triangle depth
        out_tri_depths.resize(tri_count);
        for (u32 i = 0; i < tri_count; i++)
            out_tri_depths[i] = query_depth(tri_bounds[i].center());
    }

    // ── Query stats for a point against the triangle BVH ───────────────────
    // Walks tree and returns {depth, leaf_triangle_count}
    CpuBVHStats query_stats(const vec3& point) const {
        CpuBVHStats s;
        if (nodes_.empty()) return s;
        u32 idx = 0;
        while (idx < nodes_.size()) {
            const auto& n = nodes_[idx];
            s.bounds_test_count++;  // one AABB test per visited node
            if (n.elem_count > 0) {
                s.bounds_depth = n.depth;
                s.leaf_tri_count = n.elem_count;
                break;
            }
            u32 left = idx + 1, right = n.child1_or_elem;
            if (right < nodes_.size() && pt_in(nodes_[right].bounds, point))
                idx = right;
            else if (left < nodes_.size() && pt_in(nodes_[left].bounds, point))
                idx = left;
            else
                idx = left;
        }
        return s;
    }

    // ── Full ray intersection through BVH (triangle mode) ──────────────────
    // Returns closest-hit statistics. Requires triangle BVH (built via build_from_mesh)
    CpuBVHStats ray_intersect(const CpuRay& ray, f32 t_min, f32 t_max) const {
        CpuBVHStats stats;
        if (nodes_.empty()) return stats;

        std::array<u32, 64> stack;
        u32 sp = 0;
        stack[sp++] = 0;

        f32 closest_t = t_max;

        while (sp > 0) {
            u32 ni = stack[--sp];
            const auto& node = nodes_[ni];
            stats.bounds_test_count++;

            if (!node.bounds.has_intersection(ray.origin, ray.inv_direction, t_min, closest_t))
                continue;

            if (node.elem_count > 0) {
                // Leaf node — test all triangles
                u32 start = node.child1_or_elem;
                for (u32 i = 0; i < node.elem_count; i++) {
                    stats.triangle_test_count++;
                    f32 t = leaf_tris_[start + i].intersect(ray, t_min, closest_t);
                    if (t > 0 && t < closest_t) {
                        closest_t = t;
                        stats.hit_t = t;
                        stats.hit_tri_idx = (i32)(start + i);
                        stats.bounds_depth = node.depth;
                        stats.leaf_tri_count = node.elem_count;
                    }
                }
            } else {
                // Internal — push children (right first so left is processed first = front-to-back)
                u32 left = ni + 1, right = node.child1_or_elem;
                if (ray.dir_neg[node.split_axis]) {
                    stack[sp++] = left;
                    if (right < nodes_.size()) stack[sp++] = right;
                } else {
                    stack[sp++] = right;
                    stack[sp++] = left;
                }
            }
        }
        return stats;
    }

    // ── Accessors ───────────────────────────────────────────────────────────
    u32 max_depth() const { return max_depth_; }
    u32 total_nodes() const { return total_nodes_; }
    u32 leaf_nodes() const { return leaf_nodes_; }
    u32 triangle_count() const { return (u32)leaf_tris_.size(); }
    bool is_triangle_bvh() const { return !leaf_tris_.empty(); }

private:
    void clear() {
        nodes_.clear();
        leaf_tris_.clear();
        max_depth_ = total_nodes_ = leaf_nodes_ = 0;
    }

    // ── SAH split for AABB elements ────────────────────────────────────────
    void recursive_split_aabbs(CpuBVHTreeNode* node, const std::vector<CpuBounds>& aabbs) {
        total_nodes_++;
        u32 n = (u32)node->elem_indices.size();
        if (n <= 1 || node->depth > 32) {
            leaf_nodes_++;
            if (node->depth > max_depth_) max_depth_ = node->depth;
            return;
        }
        split_node(node, aabbs, [&](u32 idx) -> const CpuBounds& { return aabbs[idx]; });
        if (node->children[0]) {
            recursive_split_aabbs(node->children[0], aabbs);
            recursive_split_aabbs(node->children[1], aabbs);
        }
    }

    // ── SAH split for triangle elements ─────────────────────────────────────
    void recursive_split_tris(CpuBVHTreeNode* node,
                              const std::vector<CpuBounds>& tri_bounds,
                              const std::vector<CpuTriangle>& tris) {
        total_nodes_++;
        u32 n = (u32)node->elem_indices.size();
        if (n <= 1 || node->depth > 32) {
            leaf_nodes_++;
            if (node->depth > max_depth_) max_depth_ = node->depth;
            node->triangles.reserve(n);
            for (u32 idx : node->elem_indices)
                node->triangles.push_back(tris[idx]);
            return;
        }
        split_node(node, tri_bounds, [&](u32 idx) -> const CpuBounds& { return tri_bounds[idx]; });
        if (node->children[0]) {
            recursive_split_tris(node->children[0], tri_bounds, tris);
            recursive_split_tris(node->children[1], tri_bounds, tris);
        }
    }

    // ── Generic SAH split with bounds accessor ─────────────────────────────
    template<typename BoundsFn>
    void split_node(CpuBVHTreeNode* node, const std::vector<CpuBounds>&,
                    BoundsFn get_bounds) {
        u32 n = (u32)node->elem_indices.size();
        vec3 diag = node->bounds.diagonal();
        f32 min_cost = std::numeric_limits<f32>::max();
        u32 min_split = 0, min_axis = 0;

        constexpr u32 BK = 12;
        std::vector<u32> buckets[3][BK];

        for (u32 axis = 0; axis < 3; axis++) {
            CpuBounds bb[BK]; u32 bc[BK] = {};
            for (u32 idx : node->elem_indices) {
                f32 c = get_bounds(idx).center().operator[](axis);
                f32 t = diag.operator[](axis) > 0
                    ? (c - node->bounds.b_min.operator[](axis)) / diag.operator[](axis) : 0.5f;
                u32 b = (u32)(t * BK);
                if (b >= BK) b = BK - 1;
                bb[b].expand(get_bounds(idx));
                bc[b]++;
                buckets[axis][b].push_back(idx);
            }

            CpuBounds lb; u32 lc = 0;
            for (u32 i = 0; i < BK - 1; i++) {
                if (bc[i]) { lb.expand(bb[i]); lc += bc[i]; }
                if (lc == 0) continue;
                CpuBounds rb; u32 rc = 0;
                for (u32 j = i + 1; j < BK; j++) {
                    if (bc[j]) { rb.expand(bb[j]); rc += bc[j]; }
                }
                if (rc == 0) continue;
                f32 cost = (f32)lc * lb.area() + (f32)rc * rb.area();
                if (cost < min_cost) { min_cost = cost; min_axis = axis; min_split = i + 1; }
            }
        }

        if (min_split == 0) {
            leaf_nodes_++;
            if (node->depth > max_depth_) max_depth_ = node->depth;
            return;
        }

        auto* c0 = alloc_.alloc();
        auto* c1 = alloc_.alloc();
        node->children[0] = c0; node->children[1] = c1;
        node->split_axis = min_axis;

        for (u32 b = 0; b < BK; b++) {
            auto& dst = (b < min_split) ? c0->elem_indices : c1->elem_indices;
            auto& dst_bounds = (b < min_split) ? c0->bounds : c1->bounds;
            for (u32 idx : buckets[min_axis][b]) {
                dst.push_back(idx);
                dst_bounds.expand(get_bounds(idx));
            }
        }
        node->elem_indices.clear();
        c0->depth = node->depth + 1;
        c1->depth = node->depth + 1;
    }

    // ── Flatten to node array + collect leaf triangles ─────────────────────
    u32 recursive_flatten(CpuBVHTreeNode* node) {
        CpuBVHNode flat;
        flat.bounds = node->bounds;
        flat.depth = node->depth;
        flat.split_axis = node->split_axis;
        flat.elem_count = (u32)node->elem_indices.size();

        u32 idx = (u32)nodes_.size();
        nodes_.push_back(flat);

        if (flat.elem_count == 0 && node->children[0]) {
            recursive_flatten(node->children[0]);
            nodes_[idx].child1_or_elem = recursive_flatten(node->children[1]);
        } else {
            // Store leaf data: triangles or just first elem index
            if (!node->triangles.empty()) {
                nodes_[idx].child1_or_elem = (u32)leaf_tris_.size();
                nodes_[idx].elem_count = (u32)node->triangles.size();
                for (auto& t : node->triangles)
                    leaf_tris_.push_back(t);
            } else {
                nodes_[idx].child1_or_elem = node->elem_indices.empty() ? 0 : node->elem_indices[0];
            }
        }
        return idx;
    }

    // ── Point query ─────────────────────────────────────────────────────────
    u32 query_depth(const vec3& point) const {
        if (nodes_.empty()) return 0;
        u32 idx = 0;
        while (idx < nodes_.size()) {
            const auto& n = nodes_[idx];
            if (n.elem_count > 0) return n.depth;
            u32 l = idx + 1, r = n.child1_or_elem;
            if (r < nodes_.size() && pt_in(nodes_[r].bounds, point)) idx = r;
            else if (l < nodes_.size() && pt_in(nodes_[l].bounds, point)) idx = l;
            else idx = l;
        }
        return 0;
    }

    static bool pt_in(const CpuBounds& b, const vec3& p) {
        return p.x >= b.b_min.x && p.x <= b.b_max.x &&
               p.y >= b.b_min.y && p.y <= b.b_max.y &&
               p.z >= b.b_min.z && p.z <= b.b_max.z;
    }

    CpuBVHAllocator alloc_;
    std::vector<CpuBVHNode> nodes_;
    std::vector<CpuTriangle> leaf_tris_;  // leaf triangle data for ray intersection
    u32 max_depth_ = 0, total_nodes_ = 0, leaf_nodes_ = 0;
};
