#pragma once
#include "mesh.h"
#include "../util/vec_math.h"
#include <unordered_map>
#include <queue>
#include "../mesh_simplification/hash_table.h"
#include <unordered_set>
#include <filesystem>
#include <iostream>
#include <fstream>

class MeshRepair {
public:
    explicit MeshRepair(Mesh& mesh) : m_mesh(mesh) {}

    void process_and_export(const std::string& output_path) {
        remove_duplicate_vertices();
        cvt_optimize(50);  // 50��CVT����
        export_repaired(output_path);
    }

private:
    Mesh& m_mesh;

    // ����ϲ����ݽṹ
    struct VertexKey {
        vec3 pos;
        bool operator==(const VertexKey& o) const {
            return length(pos - o.pos) < 1e-6f;
        }
    };

    // �����ϣ����
    struct VertexHash {
        size_t operator()(const VertexKey& k) const {
            return std::hash<float>()(k.pos.x) ^
                std::hash<float>()(k.pos.y) ^
                std::hash<float>()(k.pos.z);
        }
    };

    // CVT�Ż����ĺ���
    void cvt_optimize(int iterations) {
        // ���ɳ�ʼ�����㣨����ԭʼ���㣩
        std::vector<vec3> samples = m_mesh.positions;

        for (int iter = 0; iter < iterations; ++iter) {
            // ����Voronoiͼ���򻯵ı�����ƣ�
            std::vector<std::vector<vec3>> voronoi_cells(samples.size());

            // ��ÿ�������η��䵽����Ĳ�����
            for (size_t i = 0; i < m_mesh.indices.size(); i += 3) {
                vec3 tri_centroid = (m_mesh.positions[m_mesh.indices[i]] +
                    m_mesh.positions[m_mesh.indices[i + 1]] +
                    m_mesh.positions[m_mesh.indices[i + 2]]) ;

                // Ѱ�����������
                int nearest = 0;
                float min_dist = FLT_MAX;
                for (size_t j = 0; j < samples.size(); ++j) {
                    float d = length2(tri_centroid - samples[j]);
                    if (d < min_dist) {
                        min_dist = d;
                        nearest = j;
                    }
                }

                // ��¼�����ε���Ӧ��Ԫ
                voronoi_cells[nearest].push_back(tri_centroid);
            }

            // �ƶ������㵽��Ԫ����
            for (size_t i = 0; i < samples.size(); ++i) {
                if (!voronoi_cells[i].empty()) {
                    vec3 new_pos{ 0,0,0 };
                    for (auto& p : voronoi_cells[i]) {
                        new_pos += p;
                    }
                    samples[i] = new_pos;
                }
            }
        }

        // ���Ż���Ĳ������ؽ�����
        remesh_with_samples(samples);
    }

    // �����Ż���Ĳ�������������
    void remesh_with_samples(const std::vector<vec3>& samples) {
        // ��Delaunay���ǻ����˴���Ϊ��������ӣ�
        m_mesh.indices.clear();
        std::vector<vec3> new_verts = samples;

        // ���ɿռ�դ����ٲ�ѯ
        HashTable spatial_grid(new_verts.size());
        for (size_t i = 0; i < new_verts.size(); ++i) {
            spatial_grid.add(hash(new_verts[i]), i);
        }

        // Ϊÿ�����������������
        for (size_t i = 0; i < new_verts.size(); ++i) {
            std::priority_queue<std::pair<float, u32>> neighbors;

            // ��ѯ�ڽ���
            for (auto j : spatial_grid[hash(new_verts[i])]) {
                float d = length2(new_verts[i] - new_verts[j]);
                neighbors.emplace(-d, j); // ��С��
            }

            // ѡȡǰ6���ھ�����������
            std::vector<u32> closest;
            while (!neighbors.empty() && closest.size() < 6) {
                if (neighbors.top().second != i) {
                    closest.push_back(neighbors.top().second);
                }
                neighbors.pop();
            }

            // ���������Σ��򻯷�����
            for (size_t k = 1; k < closest.size(); ++k) {
                m_mesh.indices.insert(m_mesh.indices.end(), { closest[k - 1], closest[k] });
            }
        }

        // �ٴ�ȥ���ظ�������
        remove_duplicate_faces();
    }

    // ȥ���ظ�����
    void remove_duplicate_vertices() {
        std::unordered_map<VertexKey, u32, VertexHash> unique_verts;
        std::vector<u32> new_indices;

        for (auto idx : m_mesh.indices) {
            VertexKey key{ m_mesh.positions[idx] };
            auto it = unique_verts.find(key);
            if (it == unique_verts.end()) {
                u32 new_idx = unique_verts.size();
                unique_verts[key] = new_idx;
                new_indices.push_back(new_idx);
            }
            else {
                new_indices.push_back(it->second);
            }
        }

        // ������������
        m_mesh.positions.clear();
        for (auto& [key, idx] : unique_verts) {
            m_mesh.positions.push_back(key.pos);
        }
        m_mesh.indices = std::move(new_indices);
    }

    // ȥ���ظ���
    void remove_duplicate_faces() {
        std::unordered_set<u64> unique_faces;
        std::vector<u32> new_indices;

        for (size_t i = 0; i < m_mesh.indices.size(); i += 3) {
            u32 a = m_mesh.indices[i];
            u32 b = m_mesh.indices[i + 1];
            u32 c = m_mesh.indices[i + 2];

            // ���򶥵�����
            if (a > b) std::swap(a, b);
            if (b > c) std::swap(b, c);
            if (a > b) std::swap(a, b);

            // ����Ψһ��
            u64 key = (u64(a) << 40) | (u64(b) << 20) | c;
            if (unique_faces.insert(key).second) {
                new_indices.insert(new_indices.end(), { a, b, c });
            }
        }

        m_mesh.indices = std::move(new_indices);
    }

    // �����޸����ģ��
    void export_repaired(const std::string& path) {
        std::ofstream file(path);
        file << "# Repaired by CVT optimizer\n";

        // д�붥��
        for (auto& v : m_mesh.positions) {
            file << "v " << v.x << " " << v.y << " " << v.z << "\n";
        }

        // д����
        for (size_t i = 0; i < m_mesh.indices.size(); i += 3) {
            file << "f " << m_mesh.indices[i] + 1 << " "
                << m_mesh.indices[i + 1] + 1 << " "
                << m_mesh.indices[i + 2] + 1 << "\n";
        }
    }

    // �����ϣ��������cluster_util.h����һ�£�
    inline u32 hash(vec3 v) const {
        union { f32 f; u32 u; } x, y, z;
        x.f = (v.x == 0.f ? 0 : v.x);
        y.f = (v.y == 0.f ? 0 : v.y);
        z.f = (v.z == 0.f ? 0 : v.z);
        return murmur_mix(murmur_add(murmur_add(x.u, y.u), z.u));
    }
};
