#include "mesh.h"
#include <iostream>
#include <memory>

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>

#include <assert.h>
#include <map>
#include <fstream>

using namespace std;

// Merge all meshes in the scene into a single mesh
aiMesh* MergeAllMeshes(const aiScene* scene) {
    if (!scene || scene->mNumMeshes == 0)
        return nullptr;

    std::vector<aiVector3D> vertices;
    std::vector<aiVector3D> normals;
    std::vector<aiVector3D> tangents;
    std::vector<aiVector3D> bitangents;
    std::vector<std::vector<aiVector3D>> texCoords;
    std::vector<unsigned int> indices;

    for (int i = 0; i < AI_MAX_NUMBER_OF_TEXTURECOORDS; ++i) {
        texCoords.push_back(std::vector<aiVector3D>());
    }

    for (unsigned int m = 0; m < scene->mNumMeshes; ++m) {
        const aiMesh* mesh = scene->mMeshes[m];
        const unsigned int vertexOffset = vertices.size();

        for (unsigned int v = 0; v < mesh->mNumVertices; ++v) {
            aiVector3D pos = mesh->mVertices[v];
            vertices.push_back(pos);

            if (mesh->HasNormals()) {
                aiVector3D normal = mesh->mNormals[v];
                normal.Normalize();
                normals.push_back(normal);
            }

            if (mesh->HasTangentsAndBitangents()) {
                aiVector3D tangent = mesh->mTangents[v];
                aiVector3D bitangent = mesh->mBitangents[v];
                tangents.push_back(tangent);
                bitangents.push_back(bitangent);
            }

            for (unsigned int t = 0; t < AI_MAX_NUMBER_OF_TEXTURECOORDS; ++t) {
                if (mesh->HasTextureCoords(t)) {
                    texCoords[t].push_back(mesh->mTextureCoords[t][v]);
                }
            }
        }

        for (unsigned int f = 0; f < mesh->mNumFaces; ++f) {
            const aiFace& face = mesh->mFaces[f];
            for (unsigned int i = 0; i < face.mNumIndices; ++i) {
                indices.push_back(face.mIndices[i] + vertexOffset);
            }
        }
    }

    aiMesh* mergedMesh = new aiMesh();

    mergedMesh->mNumVertices = vertices.size();
    mergedMesh->mVertices = new aiVector3D[mergedMesh->mNumVertices];
    std::copy(vertices.begin(), vertices.end(), mergedMesh->mVertices);

    if (!normals.empty()) {
        mergedMesh->mNormals = new aiVector3D[mergedMesh->mNumVertices];
        std::copy(normals.begin(), normals.end(), mergedMesh->mNormals);
    }

    if (!tangents.empty() && !bitangents.empty()) {
        mergedMesh->mTangents = new aiVector3D[mergedMesh->mNumVertices];
        mergedMesh->mBitangents = new aiVector3D[mergedMesh->mNumVertices];
        std::copy(tangents.begin(), tangents.end(), mergedMesh->mTangents);
        std::copy(bitangents.begin(), bitangents.end(), mergedMesh->mBitangents);
    }

    for (int t = 0; t < AI_MAX_NUMBER_OF_TEXTURECOORDS; ++t) {
        if (!texCoords[t].empty()) {
            mergedMesh->mTextureCoords[t] = new aiVector3D[mergedMesh->mNumVertices];
            std::copy(texCoords[t].begin(), texCoords[t].end(), mergedMesh->mTextureCoords[t]);
            mergedMesh->mNumUVComponents[t] = 2;
        }
    }

    mergedMesh->mNumFaces = indices.size() / 3;
    mergedMesh->mFaces = new aiFace[mergedMesh->mNumFaces];

    for (unsigned int f = 0, i = 0; f < mergedMesh->mNumFaces; ++f) {
        aiFace& face = mergedMesh->mFaces[f];
        face.mNumIndices = 3;
        face.mIndices = new unsigned int[3];
        face.mIndices[0] = indices[i++];
        face.mIndices[1] = indices[i++];
        face.mIndices[2] = indices[i++];
    }

    mergedMesh->mMaterialIndex = scene->mMeshes[0]->mMaterialIndex;

    return mergedMesh;
}

// Calculate scene bounding box recursively
void CalculateSceneBoundingBox(aiNode* node, const aiScene* scene, aiVector3D& min, aiVector3D& max) {
    aiMatrix4x4 transform = node->mTransformation;
    aiNode* parent = node->mParent;
    while (parent) {
        transform = parent->mTransformation * transform;
        parent = parent->mParent;
    }

    for (unsigned i = 0; i < node->mNumMeshes; ++i) {
        aiMesh* mesh = scene->mMeshes[node->mMeshes[i]];
        for (unsigned v = 0; v < mesh->mNumVertices; ++v) {
            aiVector3D vertex = transform * mesh->mVertices[v];
            min.x = std::min(min.x, vertex.x);
            min.y = std::min(min.y, vertex.y);
            min.z = std::min(min.z, vertex.z);
            max.x = std::max(max.x, vertex.x);
            max.y = std::max(max.y, vertex.y);
            max.z = std::max(max.z, vertex.z);
        }
    }

    for (unsigned i = 0; i < node->mNumChildren; ++i) {
        CalculateSceneBoundingBox(node->mChildren[i], scene, min, max);
    }
}

// Center the scene to origin
void CenterSceneToOrigin(aiScene* scene) {
    if (!scene || !scene->mRootNode) return;

    aiVector3D sceneMin(FLT_MAX, FLT_MAX, FLT_MAX);
    aiVector3D sceneMax(-FLT_MAX, -FLT_MAX, -FLT_MAX);

    CalculateSceneBoundingBox(scene->mRootNode, scene, sceneMin, sceneMax);

    aiVector3D center = (sceneMin + sceneMax) * 0.5f;
    cout << "Center = " << center.x << ", " << center.y << ", " << center.z << endl;

    for (unsigned i = 0; i < scene->mNumMeshes; ++i) {
        aiMesh* mesh = scene->mMeshes[i];
        for (unsigned v = 0; v < mesh->mNumVertices; ++v) {
            mesh->mVertices[v] -= center;
        }
    }

    aiMatrix4x4t<float> mat;
    aiMatrix4x4().Translation(-center, mat);
    scene->mRootNode->mTransformation = mat * scene->mRootNode->mTransformation;
}

bool Mesh::load_from_file(const string& path, std::string* error_message) {
    Assimp::Importer importer;
    positions.clear();
    indices.clear();
    uvs.clear();
    importer.SetPropertyInteger(AI_CONFIG_PP_SLM_TRIANGLE_LIMIT, 200000000);
    float scaleFactor = 1.f;
    importer.SetPropertyFloat(AI_CONFIG_GLOBAL_SCALE_FACTOR_KEY, scaleFactor);

    // Keep the file dialog's UTF-8 path intact for Assimp on Windows.
    auto scene = importer.ReadFile(path, aiProcess_Triangulate
        | aiProcess_GlobalScale
    );

    if (!scene) {
        const char* error = importer.GetErrorString();
        std::cerr << "Load failed: " << error << std::endl;
        if (std::string(error).find("Index out of bounds") != std::string::npos) {
            std::cerr << ">> Index out of bounds detected" << std::endl;
        }
        if (error_message) *error_message = error;
        return false;
    }
    else {
        cout << "Load success! Mesh count: " << scene->mNumMeshes << endl;
    }

    if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE || !scene->mRootNode) {
        cout << "error: failed to load mesh" << endl;
        if (error_message) *error_message = "Imported scene is incomplete or has no root node";
        return false;
    }

    if (scene) {
        CenterSceneToOrigin(const_cast<aiScene*>(scene));
    }

    aiMesh* mesh = MergeAllMeshes(scene);
    if (!mesh) {
        std::cerr << "Mesh merge failed" << std::endl;
        if (error_message) *error_message = "No mesh data was found in the imported scene";
        return false;
    }

    std::cout << "Merged mesh info:" << std::endl;
    std::cout << " - Vertices: " << mesh->mNumVertices << std::endl;
    std::cout << " - Triangles: " << mesh->mNumFaces << std::endl;

    u32 vertex_cnt = mesh->mNumVertices;
    u32 index_cnt = mesh->mNumFaces * 3;

    auto pos = mesh->mVertices;
    auto faces = mesh->mFaces;

    if (!pos || !faces) {
        cout << "invalid mesh" << endl;
        if (error_message) *error_message = "Imported mesh has no vertex or face data";
        return false;
    }

    positions.resize(vertex_cnt);
    for (u32 i = 0; i < vertex_cnt; i++) {
        positions[i] = {
            .x = pos[i].x,
            .y = pos[i].y,
            .z = pos[i].z
        };
    }

    indices.resize(index_cnt);
    for (u32 i = 0; i < index_cnt; i += 3) {
        indices[i] = faces[i / 3].mIndices[0];
        indices[i + 1] = faces[i / 3].mIndices[1];
        indices[i + 2] = faces[i / 3].mIndices[2];
    }

    uvs.resize(vertex_cnt);
    if (mesh->HasTextureCoords(0)) {
        auto tex = mesh->mTextureCoords[0];
        for (u32 i = 0; i < vertex_cnt; i++) {
            f32 u = tex[i].x;
            f32 v = 1.0f - tex[i].y;  // Y-flip for Vulkan (MYvlukan approach)
            // Wrap to [0,1] range
            u = fmodf(fmodf(u, 1.0f) + 1.0f, 1.0f);
            v = fmodf(fmodf(v, 1.0f) + 1.0f, 1.0f);
            uvs[i] = {u, v};
        }
    } else {
        for (u32 i = 0; i < vertex_cnt; i++) {
            uvs[i] = {0, 0};
        }
    }
    return true;
}
