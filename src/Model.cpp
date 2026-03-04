#define NOMINMAX
#include "Model.h"

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>

#include <algorithm>
#include <cfloat>
#include <stdexcept>
#include <codecvt>
#include <locale>

ModelData LoadFBX(const std::wstring& path)
{
    // Assimp expects a UTF-8 / narrow path
    std::wstring_convert<std::codecvt_utf8<wchar_t>> conv;
    std::string pathA = conv.to_bytes(path);

    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(
        pathA,
        aiProcess_Triangulate |
        aiProcess_GenNormals  |
        aiProcess_JoinIdenticalVertices);

    if (!scene || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) || !scene->mRootNode)
        throw std::runtime_error(std::string("Assimp: ") + importer.GetErrorString());

    ModelData model;

    // Flatten every mesh in the scene into one vertex / index list
    for (unsigned int m = 0; m < scene->mNumMeshes; ++m)
    {
        const aiMesh* mesh = scene->mMeshes[m];
        const uint32_t baseVertex = static_cast<uint32_t>(model.vertices.size());

        for (unsigned int v = 0; v < mesh->mNumVertices; ++v)
        {
            Vertex vert{};
            vert.position = {
                mesh->mVertices[v].x,
                mesh->mVertices[v].y,
                mesh->mVertices[v].z
            };
            if (mesh->HasNormals())
            {
                vert.normal = {
                    mesh->mNormals[v].x,
                    mesh->mNormals[v].y,
                    mesh->mNormals[v].z
                };
            }
            model.vertices.push_back(vert);
        }

        for (unsigned int f = 0; f < mesh->mNumFaces; ++f)
        {
            const aiFace& face = mesh->mFaces[f];
            for (unsigned int i = 0; i < face.mNumIndices; ++i)
                model.indices.push_back(baseVertex + face.mIndices[i]);
        }
    }

    if (model.vertices.empty())
        return model;

    // Compute AABB
    XMFLOAT3 bmin{ FLT_MAX,  FLT_MAX,  FLT_MAX };
    XMFLOAT3 bmax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };

    for (const auto& v : model.vertices)
    {
        bmin.x = std::min(bmin.x, v.position.x);
        bmin.y = std::min(bmin.y, v.position.y);
        bmin.z = std::min(bmin.z, v.position.z);
        bmax.x = std::max(bmax.x, v.position.x);
        bmax.y = std::max(bmax.y, v.position.y);
        bmax.z = std::max(bmax.z, v.position.z);
    }

    // Centre and scale so the longest axis fits within [-1, 1]
    XMFLOAT3 centre{
        (bmin.x + bmax.x) * 0.5f,
        (bmin.y + bmax.y) * 0.5f,
        (bmin.z + bmax.z) * 0.5f
    };

    float maxExtent = std::max({ bmax.x - bmin.x, bmax.y - bmin.y, bmax.z - bmin.z });
    float scale = (maxExtent > 0.0f) ? (2.0f / maxExtent) : 1.0f;

    for (auto& v : model.vertices)
    {
        v.position.x = (v.position.x - centre.x) * scale;
        v.position.y = (v.position.y - centre.y) * scale;
        v.position.z = (v.position.z - centre.z) * scale;
    }

    return model;
}
