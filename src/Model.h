#pragma once

#include <DirectXMath.h>
#include <vector>
#include <string>

using namespace DirectX;

struct Vertex
{
    XMFLOAT3 position;
    XMFLOAT3 normal;
};

struct ModelData
{
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
};

// Loads an FBX (or any Assimp-supported format), flattens all meshes into
// one vertex/index list, then normalises so the model fits within a 2-unit
// cube centred at the world origin.
ModelData LoadFBX(const std::wstring& path);
