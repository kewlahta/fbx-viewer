#include "DX12Renderer.h"

#include <stdexcept>
#include <string>
#include <cstring>

// Throws a std::runtime_error if the HRESULT indicates failure.
static void CheckHR(HRESULT hr, const char* msg)
{
    if (FAILED(hr))
        throw std::runtime_error(std::string(msg) + " (HRESULT 0x" +
            std::to_string(static_cast<unsigned>(hr)) + ")");
}
#define CHK(expr)  CheckHR((expr), #expr)

// ---------------------------------------------------------------------------
// Destructor
// ---------------------------------------------------------------------------

DX12Renderer::~DX12Renderer()
{
    FlushGpu();
    if (m_fenceEvent)
        CloseHandle(m_fenceEvent);
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------

void DX12Renderer::Init(HWND hwnd, int width, int height)
{
    m_hwnd   = hwnd;
    m_width  = width;
    m_height = height;

    // --- Debug layer (debug builds only) ---
#ifdef _DEBUG
    {
        ComPtr<ID3D12Debug> dbg;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg))))
            dbg->EnableDebugLayer();
    }
#endif

    // --- DXGI factory ---
    CHK(CreateDXGIFactory2(0, IID_PPV_ARGS(&m_factory)));

    // --- Hardware adapter + device ---
    {
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0; m_factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i)
        {
            DXGI_ADAPTER_DESC1 desc{};
            adapter->GetDesc1(&desc);
            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(),
                D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&m_device))))
                break;
        }
        if (!m_device)
            throw std::runtime_error("No DX12-capable hardware adapter found.");
    }

    // --- Command queue ---
    {
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        CHK(m_device->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_commandQueue)));
    }

    // --- Swap chain ---
    {
        DXGI_SWAP_CHAIN_DESC1 scd{};
        scd.BufferCount  = FRAME_COUNT;
        scd.Width        = (UINT)width;
        scd.Height       = (UINT)height;
        scd.Format       = DXGI_FORMAT_R8G8B8A8_UNORM;
        scd.BufferUsage  = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.SwapEffect   = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scd.SampleDesc.Count = 1;

        ComPtr<IDXGISwapChain1> sc1;
        CHK(m_factory->CreateSwapChainForHwnd(
            m_commandQueue.Get(), hwnd, &scd, nullptr, nullptr, &sc1));
        CHK(sc1.As(&m_swapChain));
        m_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    }

    // --- RTV descriptor heap ---
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.NumDescriptors = FRAME_COUNT;
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        CHK(m_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_rtvHeap)));
        m_rtvDescSize = m_device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    }

    // --- DSV descriptor heap ---
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.NumDescriptors = 1;
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        CHK(m_device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&m_dsvHeap)));
    }

    CreateRTVs();
    CreateDepthStencil();

    // --- Command allocators and command list ---
    for (int i = 0; i < FRAME_COUNT; ++i)
        CHK(m_device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_commandAllocators[i])));

    CHK(m_device->CreateCommandList(
        0, D3D12_COMMAND_LIST_TYPE_DIRECT,
        m_commandAllocators[0].Get(), nullptr,
        IID_PPV_ARGS(&m_commandList)));
    m_commandList->Close();   // start in closed state

    // --- Root signature: one root CBV at register b0 ---
    {
        D3D12_ROOT_PARAMETER rp{};
        rp.ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
        rp.Descriptor.ShaderRegister = 0;
        rp.Descriptor.RegisterSpace  = 0;
        rp.ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_ROOT_SIGNATURE_DESC rsd{};
        rsd.NumParameters = 1;
        rsd.pParameters   = &rp;
        rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        ComPtr<ID3DBlob> blob, err;
        HRESULT hr = D3D12SerializeRootSignature(&rsd,
            D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err);
        if (FAILED(hr))
        {
            if (err) OutputDebugStringA(static_cast<char*>(err->GetBufferPointer()));
            CHK(hr);
        }
        CHK(m_device->CreateRootSignature(
            0, blob->GetBufferPointer(), blob->GetBufferSize(),
            IID_PPV_ARGS(&m_rootSignature)));
    }

    // --- Compile shaders ---
    ComPtr<ID3DBlob> vsBlob, psBlob;
    {
        UINT flags = 0;
#ifdef _DEBUG
        flags = D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#endif
        ComPtr<ID3DBlob> errBlob;

        auto ThrowShaderError = [](const char* name, HRESULT hr, ID3DBlob* errBlob) {
            std::string msg = std::string("Failed to compile ") + name +
                " (HRESULT 0x" + std::to_string(static_cast<unsigned>(hr)) + ")";
            if (errBlob)
                msg += std::string(":\n") +
                    static_cast<const char*>(errBlob->GetBufferPointer());
            throw std::runtime_error(msg);
        };

        HRESULT hr = D3DCompileFromFile(L"shaders/VertexShader.hlsl",
            nullptr, nullptr, "main", "vs_5_1", flags, 0, &vsBlob, &errBlob);
        if (FAILED(hr))
            ThrowShaderError("VertexShader.hlsl", hr, errBlob.Get());

        hr = D3DCompileFromFile(L"shaders/PixelShader.hlsl",
            nullptr, nullptr, "main", "ps_5_1", flags, 0, &psBlob, &errBlob);
        if (FAILED(hr))
            ThrowShaderError("PixelShader.hlsl", hr, errBlob.Get());
    }

    // --- Input layout ---
    D3D12_INPUT_ELEMENT_DESC inputLayout[] =
    {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    // --- PSO ---
    {
        D3D12_RASTERIZER_DESC rast{};
        rast.FillMode              = D3D12_FILL_MODE_SOLID;
        rast.CullMode              = D3D12_CULL_MODE_BACK;
        rast.FrontCounterClockwise = TRUE;
        rast.DepthBias             = D3D12_DEFAULT_DEPTH_BIAS;
        rast.DepthBiasClamp        = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        rast.SlopeScaledDepthBias  = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        rast.DepthClipEnable       = TRUE;

        D3D12_BLEND_DESC blend{};
        blend.RenderTarget[0].BlendEnable           = FALSE;
        blend.RenderTarget[0].SrcBlend              = D3D12_BLEND_ONE;
        blend.RenderTarget[0].DestBlend             = D3D12_BLEND_ZERO;
        blend.RenderTarget[0].BlendOp               = D3D12_BLEND_OP_ADD;
        blend.RenderTarget[0].SrcBlendAlpha         = D3D12_BLEND_ONE;
        blend.RenderTarget[0].DestBlendAlpha        = D3D12_BLEND_ZERO;
        blend.RenderTarget[0].BlendOpAlpha          = D3D12_BLEND_OP_ADD;
        blend.RenderTarget[0].LogicOp               = D3D12_LOGIC_OP_NOOP;
        blend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        D3D12_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable    = TRUE;
        ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        ds.DepthFunc      = D3D12_COMPARISON_FUNC_LESS;
        ds.StencilEnable  = FALSE;
        ds.StencilReadMask  = D3D12_DEFAULT_STENCIL_READ_MASK;
        ds.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.InputLayout       = { inputLayout, _countof(inputLayout) };
        psoDesc.pRootSignature    = m_rootSignature.Get();
        psoDesc.VS                = { vsBlob->GetBufferPointer(), vsBlob->GetBufferSize() };
        psoDesc.PS                = { psBlob->GetBufferPointer(), psBlob->GetBufferSize() };
        psoDesc.RasterizerState   = rast;
        psoDesc.BlendState        = blend;
        psoDesc.DepthStencilState = ds;
        psoDesc.SampleMask        = UINT_MAX;
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.NumRenderTargets  = 1;
        psoDesc.RTVFormats[0]     = DXGI_FORMAT_R8G8B8A8_UNORM;
        psoDesc.DSVFormat         = DXGI_FORMAT_D32_FLOAT;
        psoDesc.SampleDesc.Count  = 1;

        CHK(m_device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_pso)));
    }

    // --- Constant buffer: persistently mapped, FRAME_COUNT slots ---
    {
        m_cbFrameSize = (sizeof(SceneConstants) + 255u) & ~255u;
        UINT64 totalSize = (UINT64)m_cbFrameSize * FRAME_COUNT;

        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_UPLOAD;

        D3D12_RESOURCE_DESC rd{};
        rd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width            = totalSize;
        rd.Height           = 1;
        rd.DepthOrArraySize = 1;
        rd.MipLevels        = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        CHK(m_device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
            IID_PPV_ARGS(&m_constantBuffer)));

        D3D12_RANGE readRange{};
        CHK(m_constantBuffer->Map(0, &readRange,
            reinterpret_cast<void**>(&m_cbMapped)));
    }

    // --- Fence ---
    CHK(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
    m_fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (!m_fenceEvent)
        throw std::runtime_error("CreateEvent failed.");

    // Fence values start at 0 (already "completed" from the device's perspective)
    for (int i = 0; i < FRAME_COUNT; ++i)
        m_fenceValues[i] = 0;

    // --- Viewport / scissor ---
    m_viewport     = { 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f };
    m_scissorRect  = { 0, 0, (LONG)width, (LONG)height };
}

// ---------------------------------------------------------------------------
// CreateRTVs
// ---------------------------------------------------------------------------

void DX12Renderer::CreateRTVs()
{
    D3D12_CPU_DESCRIPTOR_HANDLE handle =
        m_rtvHeap->GetCPUDescriptorHandleForHeapStart();

    for (int i = 0; i < FRAME_COUNT; ++i)
    {
        CHK(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])));
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, handle);
        handle.ptr += m_rtvDescSize;
    }
}

// ---------------------------------------------------------------------------
// CreateDepthStencil
// ---------------------------------------------------------------------------

void DX12Renderer::CreateDepthStencil()
{
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC rd{};
    rd.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width            = (UINT64)m_width;
    rd.Height           = (UINT)m_height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels        = 1;
    rd.Format           = DXGI_FORMAT_D32_FLOAT;
    rd.SampleDesc.Count = 1;
    rd.Flags            = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE cv{};
    cv.Format               = DXGI_FORMAT_D32_FLOAT;
    cv.DepthStencil.Depth   = 1.0f;

    CHK(m_device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
        D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv,
        IID_PPV_ARGS(&m_depthStencil)));

    D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format        = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;

    m_device->CreateDepthStencilView(
        m_depthStencil.Get(), &dsvDesc,
        m_dsvHeap->GetCPUDescriptorHandleForHeapStart());
}

// ---------------------------------------------------------------------------
// UploadModel
// ---------------------------------------------------------------------------

void DX12Renderer::UploadModel(const ModelData& model)
{
    if (model.vertices.empty()) return;

    // Flush GPU and release any previously loaded geometry before uploading new
    m_hasModel = false;
    FlushGpu();
    m_vertexBuffer.Reset();
    m_indexBuffer.Reset();

    const UINT vbBytes = static_cast<UINT>(model.vertices.size() * sizeof(Vertex));
    const UINT ibBytes = static_cast<UINT>(model.indices.size()  * sizeof(uint32_t));
    m_indexCount = static_cast<UINT>(model.indices.size());

    D3D12_HEAP_PROPERTIES uploadHP{};
    uploadHP.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_HEAP_PROPERTIES defaultHP{};
    defaultHP.Type = D3D12_HEAP_TYPE_DEFAULT;

    auto MakeBufferDesc = [](UINT64 size) {
        D3D12_RESOURCE_DESC d{};
        d.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width            = size;
        d.Height           = 1;
        d.DepthOrArraySize = 1;
        d.MipLevels        = 1;
        d.SampleDesc.Count = 1;
        d.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        return d;
    };

    // --- Create upload + default buffers for vertices and indices ---
    ComPtr<ID3D12Resource> vbUpload, ibUpload;

    auto vbDesc = MakeBufferDesc(vbBytes);
    auto ibDesc = MakeBufferDesc(ibBytes);

    CHK(m_device->CreateCommittedResource(&uploadHP, D3D12_HEAP_FLAG_NONE, &vbDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&vbUpload)));
    CHK(m_device->CreateCommittedResource(&defaultHP, D3D12_HEAP_FLAG_NONE, &vbDesc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_vertexBuffer)));

    CHK(m_device->CreateCommittedResource(&uploadHP, D3D12_HEAP_FLAG_NONE, &ibDesc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&ibUpload)));
    CHK(m_device->CreateCommittedResource(&defaultHP, D3D12_HEAP_FLAG_NONE, &ibDesc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&m_indexBuffer)));

    // --- Map and fill upload buffers ---
    auto MapAndFill = [](ID3D12Resource* buf, const void* data, UINT bytes) {
        void* ptr = nullptr;
        D3D12_RANGE range{};
        buf->Map(0, &range, &ptr);
        std::memcpy(ptr, data, bytes);
        buf->Unmap(0, nullptr);
    };
    MapAndFill(vbUpload.Get(), model.vertices.data(), vbBytes);
    MapAndFill(ibUpload.Get(), model.indices.data(),  ibBytes);

    // --- Record copy + barrier commands ---
    CHK(m_commandAllocators[0]->Reset());
    CHK(m_commandList->Reset(m_commandAllocators[0].Get(), nullptr));

    m_commandList->CopyBufferRegion(m_vertexBuffer.Get(), 0, vbUpload.Get(), 0, vbBytes);
    m_commandList->CopyBufferRegion(m_indexBuffer.Get(),  0, ibUpload.Get(), 0, ibBytes);

    D3D12_RESOURCE_BARRIER barriers[2] = {};

    barriers[0].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition.pResource   = m_vertexBuffer.Get();
    barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barriers[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

    barriers[1].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[1].Transition.pResource   = m_indexBuffer.Get();
    barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barriers[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_INDEX_BUFFER;
    barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;

    m_commandList->ResourceBarrier(2, barriers);
    CHK(m_commandList->Close());

    ID3D12CommandList* lists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);
    FlushGpu();   // wait before upload buffers go out of scope

    // --- Fill views ---
    m_vbView = { m_vertexBuffer->GetGPUVirtualAddress(), vbBytes, sizeof(Vertex) };
    m_ibView = { m_indexBuffer->GetGPUVirtualAddress(), ibBytes, DXGI_FORMAT_R32_UINT };

    m_hasModel = true;
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------

void DX12Renderer::Render(Camera& camera, float lightZOffset, float lightRotation, float lightIntensity)
{
    if (!m_hasModel || m_width == 0 || m_height == 0) return;

    UINT fi = m_swapChain->GetCurrentBackBufferIndex();

    // Wait until this frame's prior work is done
    if (m_fence->GetCompletedValue() < m_fenceValues[fi])
    {
        CHK(m_fence->SetEventOnCompletion(m_fenceValues[fi], m_fenceEvent));
        WaitForSingleObjectEx(m_fenceEvent, INFINITE, FALSE);
    }

    CHK(m_commandAllocators[fi]->Reset());
    CHK(m_commandList->Reset(m_commandAllocators[fi].Get(), m_pso.Get()));

    // Back buffer: PRESENT → RENDER_TARGET
    {
        D3D12_RESOURCE_BARRIER b{};
        b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource   = m_renderTargets[fi].Get();
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        m_commandList->ResourceBarrier(1, &b);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += (SIZE_T)fi * m_rtvDescSize;
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();

    const float clearColor[] = { 0.10f, 0.10f, 0.12f, 1.0f };
    m_commandList->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
    m_commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    m_commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

    m_commandList->RSSetViewports(1, &m_viewport);
    m_commandList->RSSetScissorRects(1, &m_scissorRect);

    // Update constant buffer for this frame slot
    float aspect = (float)m_width / (float)m_height;

    SceneConstants cb{};
    XMStoreFloat4x4(&cb.world, XMMatrixTranspose(XMMatrixIdentity()));
    XMStoreFloat4x4(&cb.view,  XMMatrixTranspose(camera.GetViewMatrix()));
    XMStoreFloat4x4(&cb.proj,  XMMatrixTranspose(
        XMMatrixPerspectiveFovRH(XMConvertToRadians(60.0f), aspect, 0.01f, 1000.0f)));

    // Compute light direction from spherical params: light orbits the model at radius 3
    float lx = sinf(lightRotation) * 3.0f;
    float ly = lightZOffset;
    float lz = cosf(lightRotation) * 3.0f;
    XMVECTOR ld = XMVector3Normalize(XMVectorSet(-lx, -ly, -lz, 0.0f));
    XMStoreFloat3(&cb.lightDir, ld);
    cb.lightIntensity = lightIntensity;

    std::memcpy(m_cbMapped + (SIZE_T)fi * m_cbFrameSize, &cb, sizeof(cb));

    // Draw
    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    m_commandList->SetGraphicsRootConstantBufferView(
        0, m_constantBuffer->GetGPUVirtualAddress() + (UINT64)fi * m_cbFrameSize);

    m_commandList->IASetVertexBuffers(0, 1, &m_vbView);
    m_commandList->IASetIndexBuffer(&m_ibView);
    m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_commandList->DrawIndexedInstanced(m_indexCount, 1, 0, 0, 0);

    // Back buffer: RENDER_TARGET → PRESENT
    {
        D3D12_RESOURCE_BARRIER b{};
        b.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource   = m_renderTargets[fi].Get();
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        m_commandList->ResourceBarrier(1, &b);
    }

    CHK(m_commandList->Close());
    ID3D12CommandList* lists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);

    m_swapChain->Present(1, 0);

    // Signal and record the fence value for this frame slot
    m_fenceValues[fi] = ++m_fenceCounter;
    CHK(m_commandQueue->Signal(m_fence.Get(), m_fenceValues[fi]));
}

// ---------------------------------------------------------------------------
// OnResize
// ---------------------------------------------------------------------------

void DX12Renderer::OnResize(int width, int height)
{
    if (width == 0 || height == 0 || !m_swapChain) return;

    FlushGpu();

    // Release references to back buffers before resize
    for (int i = 0; i < FRAME_COUNT; ++i)
        m_renderTargets[i].Reset();
    m_depthStencil.Reset();

    CHK(m_swapChain->ResizeBuffers(
        FRAME_COUNT, (UINT)width, (UINT)height,
        DXGI_FORMAT_R8G8B8A8_UNORM, 0));

    m_width  = width;
    m_height = height;

    CreateRTVs();
    CreateDepthStencil();

    m_viewport    = { 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f };
    m_scissorRect = { 0, 0, (LONG)width, (LONG)height };
}

// ---------------------------------------------------------------------------
// FlushGpu — wait for all queued work to complete
// ---------------------------------------------------------------------------

void DX12Renderer::FlushGpu()
{
    if (!m_fence || !m_commandQueue) return;

    const UINT64 val = ++m_fenceCounter;
    CHK(m_commandQueue->Signal(m_fence.Get(), val));
    if (m_fence->GetCompletedValue() < val)
    {
        CHK(m_fence->SetEventOnCompletion(val, m_fenceEvent));
        WaitForSingleObjectEx(m_fenceEvent, INFINITE, FALSE);
    }
}
