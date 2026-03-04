#pragma once

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <DirectXMath.h>
#include <wrl/client.h>

#include "Model.h"
#include "Camera.h"

using Microsoft::WRL::ComPtr;
using namespace DirectX;

static constexpr int FRAME_COUNT = 2;

// Constant buffer layout — must match the cbuffer in both shaders.
// Size is padded to 256 bytes (DX12 CBV alignment requirement).
struct alignas(256) SceneConstants
{
    XMFLOAT4X4 world;
    XMFLOAT4X4 view;
    XMFLOAT4X4 proj;
    XMFLOAT3   lightDir;
    float      lightIntensity = 1.0f;
};

class DX12Renderer
{
public:
    DX12Renderer() = default;
    ~DX12Renderer();

    void Init(HWND hwnd, int width, int height);
    void UploadModel(const ModelData& model);
    void Render(Camera& camera, float lightZOffset, float lightRotation, float lightIntensity);
    void OnResize(int width, int height);

private:
    // Core device objects
    ComPtr<IDXGIFactory4>            m_factory;
    ComPtr<ID3D12Device>             m_device;
    ComPtr<ID3D12CommandQueue>       m_commandQueue;
    ComPtr<IDXGISwapChain3>          m_swapChain;

    // Descriptor heaps
    ComPtr<ID3D12DescriptorHeap>     m_rtvHeap;
    ComPtr<ID3D12DescriptorHeap>     m_dsvHeap;
    UINT                             m_rtvDescSize = 0;

    // Per-frame back buffers + shared depth stencil
    ComPtr<ID3D12Resource>           m_renderTargets[FRAME_COUNT];
    ComPtr<ID3D12Resource>           m_depthStencil;

    // Command recording
    ComPtr<ID3D12CommandAllocator>   m_commandAllocators[FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> m_commandList;

    // Pipeline state
    ComPtr<ID3D12RootSignature>      m_rootSignature;
    ComPtr<ID3D12PipelineState>      m_pso;

    // Geometry buffers
    ComPtr<ID3D12Resource>           m_vertexBuffer;
    ComPtr<ID3D12Resource>           m_indexBuffer;
    D3D12_VERTEX_BUFFER_VIEW         m_vbView{};
    D3D12_INDEX_BUFFER_VIEW          m_ibView{};
    UINT                             m_indexCount = 0;
    bool                             m_hasModel   = false;

    // Constant buffer (persistently mapped upload heap, one slot per frame)
    ComPtr<ID3D12Resource>           m_constantBuffer;
    UINT8*                           m_cbMapped    = nullptr;
    UINT                             m_cbFrameSize = 0;   // 256-aligned sizeof(SceneConstants)

    // GPU synchronisation
    ComPtr<ID3D12Fence>              m_fence;
    UINT64                           m_fenceValues[FRAME_COUNT] = {};
    UINT64                           m_fenceCounter = 1;
    HANDLE                           m_fenceEvent   = nullptr;

    // Rasterisation state
    D3D12_VIEWPORT                   m_viewport{};
    D3D12_RECT                       m_scissorRect{};
    int                              m_width  = 0;
    int                              m_height = 0;
    HWND                             m_hwnd   = nullptr;

    // Helpers
    void CreateRTVs();
    void CreateDepthStencil();
    void FlushGpu();
};
