// RHI Direct3D 12 backend. It runs on an existing ID3D12Device (CreateD3D12Device takes it, and optionally the host's
// direct command queue so the GPU keeps the host's work and ours in order; no loader, no second device).
//
// Frames in flight. The device runs kFrames (3) frames ahead of the GPU. Each frame slot has its own command allocator,
// its own upload ring (pages of persistently mapped upload-heap memory: uniforms, dynamic buffers, texture and buffer
// uploads) and its own shader-visible descriptor heaps (8 shader views + 8 samplers per draw that changes its textures),
// and one fence value: the value signalled after the slot's last work. EndFrame() sends the frame's command list, signals,
// and moves to the next slot; only when that slot's fence value is not reached yet does the CPU wait (Stats::frameWaits),
// then its allocator, ring and heaps are reset. There is never a wait per frame for the frame just sent. ReadTexture is the
// one other wait: it needs the finished picture (Stats::cpuWaits counts both).
//
// Mapping:
//   Buffer -> a default-heap ID3D12Resource; UpdateBuffer copies from the upload ring (CopyBufferRegion). A dynamic buffer
//   (BufferDesc::dynamic) lives in the upload ring itself: UpdateBufferDiscard writes a fresh range of this frame's ring
//   and the draws read it there (no copy); a CPU copy keeps its contents, written again into the ring the first time it is
//   used in a later frame.
//   Texture -> a default-heap ID3D12Resource with CPU-side descriptors (shader view, render target view, depth view);
//   uploads through the ring (CopyTextureRegion with a placed footprint).
//   Sampler -> a CPU-side sampler descriptor. Shader -> vertex + pixel bytecode (D3DCompile, vs_5_0 / ps_5_0, the same
//   HLSL and rules as Direct3D 11).
//   Pipeline -> a pipeline state object (PSO), made once per distinct (pipeline description, colour format, depth format)
//   and kept in a cache keyed by those bytes: two RHI pipelines with the same description share one PSO.
//   Root signature (one for every pipeline, the RHI's binding model): parameter 0 = the uniform block as a root constant
//   buffer view at b0 (an address in the upload ring, 256-byte aligned), parameter 1 = a table of 8 shader views t0..t7,
//   parameter 2 = a table of 8 samplers s0..s7; empty slots hold a null view and a default sampler.
//   Command list -> one ID3D12GraphicsCommandList, open while a frame records; Submit records into it, and it is sent at
//   EndFrame, ReadTexture or Present.
//
// Resource states. Every texture's state is tracked across command lists; the RHI's recorded transitions (CommandList::
// Transition) and each use (attachment, sampling, copy, read-back) become a ResourceBarrier only when the state really
// changes. Buffers decay to COMMON after every ExecuteCommandLists (Microsoft's implicit state transition rules), so their
// state is tracked per command list: COMMON -> COPY_DEST for an upload, -> vertex/index read for a draw.
//
// Lifetime. Destroy() keeps a resource for framesInFlight EndFrame calls (Device::Defer); then its Direct3D objects go to
// a list tagged with the fence value of the last work that may use them, and are released once the GPU reaches it.
//
// Conventions as Direct3D 11 (D3D11Device.cpp): rows stored as given, rhiClip flips y, front faces clockwise in Direct3D.
//
// Written by us from Microsoft's public Direct3D 12 documentation (command queues, allocators and lists, fences, descriptor
// heaps and tables, root signatures, pipeline state objects, resource barriers and the implicit state transition rules,
// upload and read-back heaps, CopyTextureRegion footprints) and the RHI design (docs/rendering/rhi.md). UNVERIFIED:
// compile-checked with MinGW only; the tests (rhi_d3d12) run it on WARP in the windows-tests workflow.
#include "okay/Render/RHI/RHI.hpp"

#if !defined(_WIN32)

namespace okay {
namespace rhi {
std::unique_ptr<Device> CreateD3D12Device(void*, void*) { return nullptr; }
Caps QueryD3D12Caps(void*) { return Caps(); }
std::size_t D3D12PipelineStates(Device&) { return 0; }
} // namespace rhi
} // namespace okay

#else

#include "okay/Core/Log.hpp"
#include "BackendTables.hpp"
#include "D3DShared.hpp"

#include <d3d12.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace okay {
namespace rhi {
namespace {

template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

constexpr int kFrames = 3;                         // frames in flight
constexpr UINT kViewsPerHeap = 4096;               // shader-visible shader views per heap page (one draw takes 8)
constexpr UINT kSamplersPerHeap = 1024;            // shader-visible samplers per heap page (a heap may hold 2048)
constexpr UINT64 kUploadPage = 1u << 20;           // upload ring page
constexpr UINT64 kDedicatedUpload = 4u * kUploadPage;   // larger uploads get their own buffer, released after the frame
constexpr UINT kCpuHeapSize = 256;                 // CPU-side descriptors per heap of the pools
const D3D12_RESOURCE_STATES kBufferRead =
    (D3D12_RESOURCE_STATES)((int)D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | (int)D3D12_RESOURCE_STATE_INDEX_BUFFER);

D3D12_RESOURCE_STATES StateD3D12(ResourceState s) {
    switch (s) {
        case ResourceState::RenderTarget: return D3D12_RESOURCE_STATE_RENDER_TARGET;
        case ResourceState::DepthWrite: return D3D12_RESOURCE_STATE_DEPTH_WRITE;
        case ResourceState::ShaderRead: return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        case ResourceState::CopySource: return D3D12_RESOURCE_STATE_COPY_SOURCE;
        case ResourceState::Present: return D3D12_RESOURCE_STATE_PRESENT;
        case ResourceState::Unknown: break;
    }
    return D3D12_RESOURCE_STATE_COMMON;
}

D3D12_RESOURCE_DESC BufferDescD3D12(UINT64 size) {
    D3D12_RESOURCE_DESC bd; std::memset(&bd, 0, sizeof(bd));
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = size; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1;
    bd.Format = DXGI_FORMAT_UNKNOWN; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return bd;
}

/// CPU-side (not shader-visible) descriptors of one type, in heaps of kCpuHeapSize, with a free list.
class CpuDescriptors {
public:
    void Init(ID3D12Device* dev, D3D12_DESCRIPTOR_HEAP_TYPE type) {
        m_dev = dev; m_type = type; m_inc = dev->GetDescriptorHandleIncrementSize(type);
    }
    D3D12_CPU_DESCRIPTOR_HANDLE Alloc() {
        D3D12_CPU_DESCRIPTOR_HANDLE h; h.ptr = 0;
        if (!m_free.empty()) { h.ptr = m_free.back(); m_free.pop_back(); return h; }
        if (m_heaps.empty() || m_used == kCpuHeapSize) {
            D3D12_DESCRIPTOR_HEAP_DESC hd; std::memset(&hd, 0, sizeof(hd));
            hd.Type = m_type; hd.NumDescriptors = kCpuHeapSize; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            ID3D12DescriptorHeap* heap = nullptr;
            if (FAILED(m_dev->CreateDescriptorHeap(&hd, IID_ID3D12DescriptorHeap, (void**)&heap)) || !heap) return h;
            m_heaps.push_back(heap); m_used = 0;
        }
        h = m_heaps.back()->GetCPUDescriptorHandleForHeapStart();
        h.ptr += (SIZE_T)m_used++ * m_inc;
        return h;
    }
    /// Descriptors are read when a command is recorded (copied into a shader-visible heap, or by OMSetRenderTargets), so a
    /// freed one may be reused at once.
    void Free(D3D12_CPU_DESCRIPTOR_HANDLE h) { if (h.ptr) m_free.push_back(h.ptr); }
    void Release() { for (auto*& hp : m_heaps) SafeRelease(hp); m_heaps.clear(); m_free.clear(); }
private:
    ID3D12Device* m_dev = nullptr;
    D3D12_DESCRIPTOR_HEAP_TYPE m_type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    UINT m_inc = 0, m_used = 0;
    std::vector<ID3D12DescriptorHeap*> m_heaps;
    std::vector<SIZE_T> m_free;
};

struct DBuf {
    ID3D12Resource* res = nullptr;       // default heap (not dynamic)
    std::size_t size = 0;
    bool dynamic = false;                // lives in the frame's upload ring
    std::vector<unsigned char> shadow;   // dynamic: the whole contents
    D3D12_GPU_VIRTUAL_ADDRESS ringAddr = 0;   // dynamic: this frame's copy
    std::uint64_t ringFrame = ~0ull;          // dynamic: the device frame ringAddr belongs to
};
struct DTex {
    ID3D12Resource* res = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE srv{}, rtv{}, dsv{};   // .ptr 0: none
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    int w = 0, h = 0; Format fmt = Format::RGBA8;
    bool rt = false, sampled = true;
    std::uint32_t swapChain = 0;
};
struct DShader { std::vector<unsigned char> vs, ps; std::uint32_t cbBytes = 0; };
struct DPipe { PipelineDesc desc; };

struct UploadPage { ID3D12Resource* res = nullptr; unsigned char* cpu = nullptr; D3D12_GPU_VIRTUAL_ADDRESS gpu = 0; UINT64 size = 0; };
struct UploadAlloc { ID3D12Resource* res = nullptr; unsigned char* cpu = nullptr; D3D12_GPU_VIRTUAL_ADDRESS gpu = 0; UINT64 offset = 0; };
struct GpuHeap { ID3D12DescriptorHeap* heap = nullptr; D3D12_CPU_DESCRIPTOR_HANDLE cpu{}; D3D12_GPU_DESCRIPTOR_HANDLE gpu{}; };

/// One frame slot of the ring.
struct FrameSlot {
    ID3D12CommandAllocator* alloc = nullptr;
    UINT64 fence = 0;                       // signalled after this slot's last work
    std::vector<UploadPage> pages; std::size_t page = 0; UINT64 used = 0;
    std::vector<GpuHeap> views, samplers; std::size_t view = 0, sampler = 0; UINT viewUsed = 0, samplerUsed = 0;
};

class D3D12Device final : public Device {
public:
    D3D12Device(ID3D12Device* dev, ID3D12CommandQueue* queue) : m_dev(dev), m_queue(queue) {
        m_dev->AddRef();
        if (m_queue) m_queue->AddRef();
        m_caps = QueryD3D12Caps(m_dev);
    }
    bool Init();
    ~D3D12Device() override;

    const Caps& GetCaps() const override { return m_caps; }
    BufferHandle CreateBuffer(const BufferDesc& d) override;
    TextureHandle CreateTexture(const TextureDesc& d) override;
    SamplerHandle CreateSampler(const SamplerDesc& d) override;
    ShaderHandle CreateShader(const ShaderDesc& d) override;
    PipelineHandle CreatePipeline(const PipelineDesc& d) override;
    SwapChainHandle CreateSwapChain(int width, int height) override;
    bool UpdateBuffer(BufferHandle b, std::size_t offset, const void* data, std::size_t bytes) override;
    bool UpdateBufferDiscard(BufferHandle b, const void* data, std::size_t bytes) override;
    bool UpdateTexture(TextureHandle t, const void* pixels) override;
    bool ReadTexture(TextureHandle t, std::vector<std::uint8_t>& out) override;
    bool TextureSize(TextureHandle t, int& w, int& h) const override { return table::TextureSize(m_textures, t.id, w, h); }
    TextureHandle BackBuffer(SwapChainHandle s) override { return table::BackBuffer(m_swap, s.id); }
    bool ResizeSwapChain(SwapChainHandle s, int width, int height) override;
    bool Present(SwapChainHandle s) override { if (!m_swap.count(s.id)) return false; Flush(); return true; }
    bool Submit(const CommandList& list) override;
    std::size_t LiveResources() const override { return table::Count(m_buffers, m_textures, m_samplers, m_shaders, m_pipes, m_swap); }
    std::size_t PsoCount() const { return m_psos.size(); }

protected:
    void Release(Kind k, std::uint32_t id) override;
    void FrameEnding() override;

private:
    // ---- frame ring, command list, fences ----
    FrameSlot& Cur() { return m_slots[m_slot]; }
    bool Open();                          // the frame's command list, recording
    void Flush();                         // send what was recorded and signal the fence
    void WaitFor(UINT64 value, bool frameSlot);
    UINT64 PendingFence() const { return m_open ? m_fenceValue + 1 : m_fenceValue; }
    void Bury(IUnknown* obj) { if (obj) m_grave.push_back({obj, PendingFence()}); }
    void CollectGrave();
    bool Upload(UINT64 bytes, UINT64 align, UploadAlloc& out);
    bool GpuDescriptors(bool sampler, UINT count, D3D12_CPU_DESCRIPTOR_HANDLE& cpu, D3D12_GPU_DESCRIPTOR_HANDLE& gpu);
    void BindHeaps();
    // ---- states and copies ----
    void Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to);
    void TexState(DTex& t, D3D12_RESOURCE_STATES want) { if (t.res && t.state != want) { Barrier(t.res, t.state, want); t.state = want; } }
    void BufState(std::uint32_t id, ID3D12Resource* res, D3D12_RESOURCE_STATES want);
    bool CopyToBuffer(std::uint32_t id, DBuf& b, std::size_t offset, const void* data, std::size_t bytes);
    bool CopyToTexture(DTex& t, const void* pixels);
    D3D12_GPU_VIRTUAL_ADDRESS DynamicAddress(DBuf& b);
    bool WriteDynamic(DBuf& b);
    bool MakeViews(DTex& t);
    void FreeTexture(DTex& t) { Bury(t.res); t.res = nullptr; m_srvPool.Free(t.srv); m_rtvPool.Free(t.rtv); m_dsvPool.Free(t.dsv); t.srv.ptr = t.rtv.ptr = t.dsv.ptr = 0; }
    // ---- pipelines ----
    std::string PsoKey(const PipelineDesc& d, DXGI_FORMAT rtv, DXGI_FORMAT dsv) const;
    ID3D12PipelineState* Pso(const PipelineDesc& d, const DShader& sh, DXGI_FORMAT rtv, DXGI_FORMAT dsv);

    ID3D12Device* m_dev = nullptr;
    ID3D12CommandQueue* m_queue = nullptr;
    ID3D12GraphicsCommandList* m_list = nullptr;
    ID3D12Fence* m_fence = nullptr;
    HANDLE m_event = nullptr;
    UINT64 m_fenceValue = 0;
    ID3D12RootSignature* m_root = nullptr;
    ID3D12Resource* m_readback = nullptr; UINT64 m_readbackSize = 0;
    FrameSlot m_slots[kFrames];
    int m_slot = 0;
    std::uint64_t m_deviceFrame = 0;       // counts FrameEnding calls (the ring frame dynamic buffers are stamped with)
    bool m_open = false;
    ID3D12DescriptorHeap* m_boundHeaps[2] = {nullptr, nullptr};
    std::unordered_map<std::uint32_t, D3D12_RESOURCE_STATES> m_bufStates;   // this command list's buffer states
    struct Grave { IUnknown* obj; UINT64 fence; };
    std::vector<Grave> m_grave;
    CpuDescriptors m_srvPool, m_rtvPool, m_dsvPool, m_samplerPool;
    D3D12_CPU_DESCRIPTOR_HANDLE m_nullSrv{}, m_defaultSampler{};
    std::unordered_map<std::string, ID3D12PipelineState*> m_psos;   // the PSO cache

    Caps m_caps;
    std::unordered_map<std::uint32_t, DBuf> m_buffers;
    std::unordered_map<std::uint32_t, DTex> m_textures;
    std::unordered_map<std::uint32_t, D3D12_CPU_DESCRIPTOR_HANDLE> m_samplers;
    std::unordered_map<std::uint32_t, DShader> m_shaders;
    std::unordered_map<std::uint32_t, DPipe> m_pipes;
    std::unordered_map<std::uint32_t, std::uint32_t> m_swap;   // swap chain -> its back buffer texture
};

bool D3D12Device::Init() {
    if (!m_queue) {
        D3D12_COMMAND_QUEUE_DESC qd; std::memset(&qd, 0, sizeof(qd)); qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(m_dev->CreateCommandQueue(&qd, IID_ID3D12CommandQueue, (void**)&m_queue)) || !m_queue) return false;
    }
    for (FrameSlot& s : m_slots)
        if (FAILED(m_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_ID3D12CommandAllocator, (void**)&s.alloc)) || !s.alloc) return false;
    if (FAILED(m_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_slots[0].alloc, nullptr, IID_ID3D12GraphicsCommandList, (void**)&m_list)) || !m_list) return false;
    m_list->Close();
    if (FAILED(m_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, (void**)&m_fence)) || !m_fence) return false;
    m_event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    if (!m_event) return false;

    // The root signature: b0 root constant buffer view, t0..t7 table, s0..s7 table (every stage may read them).
    D3D12_DESCRIPTOR_RANGE ranges[2]; std::memset(ranges, 0, sizeof(ranges));
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[0].NumDescriptors = kMaxTextureSlots;
    ranges[0].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER; ranges[1].NumDescriptors = kMaxTextureSlots;
    ranges[1].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    D3D12_ROOT_PARAMETER params[3]; std::memset(params, 0, sizeof(params));
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    for (int i = 0; i < 2; ++i) {
        params[1 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1 + i].DescriptorTable.NumDescriptorRanges = 1; params[1 + i].DescriptorTable.pDescriptorRanges = &ranges[i];
        params[1 + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    }
    D3D12_ROOT_SIGNATURE_DESC rs; std::memset(&rs, 0, sizeof(rs));
    rs.NumParameters = 3; rs.pParameters = params; rs.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ID3DBlob* blob = nullptr; ID3DBlob* err = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)) || !blob) {
        if (err) { Log::Error("[rhi d3d12] root signature: ", std::string((const char*)err->GetBufferPointer(), err->GetBufferSize())); err->Release(); }
        return false;
    }
    if (err) err->Release();
    const HRESULT hr = m_dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_ID3D12RootSignature, (void**)&m_root);
    blob->Release();
    if (FAILED(hr) || !m_root) return false;

    m_srvPool.Init(m_dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    m_rtvPool.Init(m_dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    m_dsvPool.Init(m_dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    m_samplerPool.Init(m_dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    // What an empty texture slot holds: a null shader view (reads zero) and a point / clamp sampler.
    m_nullSrv = m_srvPool.Alloc();
    m_defaultSampler = m_samplerPool.Alloc();
    if (!m_nullSrv.ptr || !m_defaultSampler.ptr) return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC nv; std::memset(&nv, 0, sizeof(nv));
    nv.Format = DXGI_FORMAT_R8G8B8A8_UNORM; nv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    nv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; nv.Texture2D.MipLevels = 1;
    m_dev->CreateShaderResourceView(nullptr, &nv, m_nullSrv);
    D3D12_SAMPLER_DESC sd; std::memset(&sd, 0, sizeof(sd));
    sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER; sd.MaxAnisotropy = 1; sd.MaxLOD = D3D12_FLOAT32_MAX;
    m_dev->CreateSampler(&sd, m_defaultSampler);
    return true;
}

D3D12Device::~D3D12Device() {
    if (m_fence && m_queue) {
        Flush();
        WaitFor(m_fenceValue, false);
    }
    ReleaseAllDeferred();
    for (auto& kv : m_textures) FreeTexture(kv.second);
    for (auto& kv : m_buffers) Bury(kv.second.res);
    for (auto& kv : m_psos) Bury(kv.second);
    m_textures.clear(); m_buffers.clear(); m_psos.clear();
    for (Grave& g : m_grave) g.obj->Release();   // the GPU is idle (waited above)
    m_grave.clear();
    for (FrameSlot& s : m_slots) {
        for (UploadPage& p : s.pages) { if (p.res) p.res->Unmap(0, nullptr); SafeRelease(p.res); }
        for (GpuHeap& h : s.views) SafeRelease(h.heap);
        for (GpuHeap& h : s.samplers) SafeRelease(h.heap);
        SafeRelease(s.alloc);
    }
    m_srvPool.Release(); m_rtvPool.Release(); m_dsvPool.Release(); m_samplerPool.Release();
    SafeRelease(m_readback);
    SafeRelease(m_root);
    SafeRelease(m_list);
    SafeRelease(m_fence);
    if (m_event) CloseHandle(m_event);
    SafeRelease(m_queue);
    SafeRelease(m_dev);
}

// ---- Frame ring --------------------------------------------------------------------------------------------------

bool D3D12Device::Open() {
    if (m_open) return true;
    if (FAILED(m_list->Reset(Cur().alloc, nullptr))) { SetError("Direct3D 12: command list Reset failed"); return false; }
    m_open = true;
    m_boundHeaps[0] = m_boundHeaps[1] = nullptr;
    m_bufStates.clear();
    return true;
}

void D3D12Device::Flush() {
    if (!m_open) return;
    m_list->Close();
    ID3D12CommandList* lists[] = {m_list};
    m_queue->ExecuteCommandLists(1, lists);
    m_queue->Signal(m_fence, ++m_fenceValue);
    Cur().fence = m_fenceValue;
    m_open = false;
    m_bufStates.clear();   // buffers decay to COMMON once the list has run
}

void D3D12Device::WaitFor(UINT64 value, bool frameSlot) {
    if (m_fence->GetCompletedValue() >= value) return;
    ++m_stats.cpuWaits;
    if (frameSlot) ++m_stats.frameWaits;
    if (SUCCEEDED(m_fence->SetEventOnCompletion(value, m_event))) WaitForSingleObject(m_event, INFINITE);
}

void D3D12Device::CollectGrave() {
    const UINT64 done = m_fence->GetCompletedValue();
    std::size_t keep = 0;
    for (std::size_t i = 0; i < m_grave.size(); ++i) {
        if (m_grave[i].fence <= done) m_grave[i].obj->Release();
        else m_grave[keep++] = m_grave[i];
    }
    m_grave.resize(keep);
}

// End of the device's frame: send it, take the next slot (waiting only when that slot's GPU work is not done), reset it.
void D3D12Device::FrameEnding() {
    Flush();
    Cur().fence = m_fenceValue;
    m_slot = (m_slot + 1) % kFrames;
    ++m_deviceFrame;
    FrameSlot& s = Cur();
    WaitFor(s.fence, true);
    s.alloc->Reset();
    s.page = 0; s.used = 0;
    s.view = s.sampler = 0; s.viewUsed = s.samplerUsed = 0;
    CollectGrave();
}

bool D3D12Device::Upload(UINT64 bytes, UINT64 align, UploadAlloc& out) {
    if (bytes > kDedicatedUpload) {   // its own buffer, released once this frame's work is done
        D3D12_HEAP_PROPERTIES hp; std::memset(&hp, 0, sizeof(hp)); hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        const D3D12_RESOURCE_DESC bd = BufferDescD3D12(bytes);
        ID3D12Resource* r = nullptr;
        if (FAILED(m_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_ID3D12Resource, (void**)&r)) || !r) return false;
        void* p = nullptr; D3D12_RANGE none = {0, 0};
        if (FAILED(r->Map(0, &none, &p)) || !p) { r->Release(); return false; }
        out.res = r; out.cpu = (unsigned char*)p; out.gpu = r->GetGPUVirtualAddress(); out.offset = 0;
        if (!Open()) { r->Release(); return false; }
        Bury(r);   // mapped memory goes with the resource
        return true;
    }
    FrameSlot& s = Cur();
    for (;;) {
        if (s.page < s.pages.size()) {
            UploadPage& pg = s.pages[s.page];
            const UINT64 at = (s.used + align - 1) / align * align;
            if (at + bytes <= pg.size) {
                out.res = pg.res; out.cpu = pg.cpu + at; out.gpu = pg.gpu + at; out.offset = at;
                s.used = at + bytes;
                return true;
            }
            ++s.page; s.used = 0;
            continue;
        }
        UploadPage pg;
        pg.size = bytes + align > kUploadPage ? bytes + align : kUploadPage;
        D3D12_HEAP_PROPERTIES hp; std::memset(&hp, 0, sizeof(hp)); hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        const D3D12_RESOURCE_DESC bd = BufferDescD3D12(pg.size);
        if (FAILED(m_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_ID3D12Resource, (void**)&pg.res)) || !pg.res) return false;
        void* p = nullptr; D3D12_RANGE none = {0, 0};
        if (FAILED(pg.res->Map(0, &none, &p)) || !p) { pg.res->Release(); return false; }   // stays mapped (upload heaps may)
        pg.cpu = (unsigned char*)p; pg.gpu = pg.res->GetGPUVirtualAddress();
        s.pages.push_back(pg);
    }
}

bool D3D12Device::GpuDescriptors(bool sampler, UINT count, D3D12_CPU_DESCRIPTOR_HANDLE& cpu, D3D12_GPU_DESCRIPTOR_HANDLE& gpu) {
    FrameSlot& s = Cur();
    std::vector<GpuHeap>& heaps = sampler ? s.samplers : s.views;
    std::size_t& at = sampler ? s.sampler : s.view;
    UINT& used = sampler ? s.samplerUsed : s.viewUsed;
    const UINT cap = sampler ? kSamplersPerHeap : kViewsPerHeap;
    const D3D12_DESCRIPTOR_HEAP_TYPE type = sampler ? D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER : D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    if (at < heaps.size() && used + count > cap) { ++at; used = 0; }
    if (at >= heaps.size()) {
        GpuHeap g;
        D3D12_DESCRIPTOR_HEAP_DESC hd; std::memset(&hd, 0, sizeof(hd));
        hd.Type = type; hd.NumDescriptors = cap; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(m_dev->CreateDescriptorHeap(&hd, IID_ID3D12DescriptorHeap, (void**)&g.heap)) || !g.heap) return false;
        g.cpu = g.heap->GetCPUDescriptorHandleForHeapStart(); g.gpu = g.heap->GetGPUDescriptorHandleForHeapStart();
        heaps.push_back(g); at = heaps.size() - 1; used = 0;
    }
    const UINT inc = m_dev->GetDescriptorHandleIncrementSize(type);
    cpu = heaps[at].cpu; cpu.ptr += (SIZE_T)used * inc;
    gpu = heaps[at].gpu; gpu.ptr += (UINT64)used * inc;
    used += count;
    return true;
}

// The frame's current shader-visible heaps on the command list (again only when one changed).
void D3D12Device::BindHeaps() {
    FrameSlot& s = Cur();
    ID3D12DescriptorHeap* hv = s.view < s.views.size() ? s.views[s.view].heap : nullptr;
    ID3D12DescriptorHeap* hs = s.sampler < s.samplers.size() ? s.samplers[s.sampler].heap : nullptr;
    if (!hv || !hs || (hv == m_boundHeaps[0] && hs == m_boundHeaps[1])) return;
    ID3D12DescriptorHeap* both[2] = {hv, hs};
    m_list->SetDescriptorHeaps(2, both);
    m_boundHeaps[0] = hv; m_boundHeaps[1] = hs;
}

// ---- States and copies -------------------------------------------------------------------------------------------

void D3D12Device::Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b; std::memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = from; b.Transition.StateAfter = to;
    m_list->ResourceBarrier(1, &b);
}

void D3D12Device::BufState(std::uint32_t id, ID3D12Resource* res, D3D12_RESOURCE_STATES want) {
    auto it = m_bufStates.find(id);
    const D3D12_RESOURCE_STATES cur = it == m_bufStates.end() ? D3D12_RESOURCE_STATE_COMMON : it->second;
    if (cur == want) return;
    Barrier(res, cur, want);
    m_bufStates[id] = want;
}

bool D3D12Device::CopyToBuffer(std::uint32_t id, DBuf& b, std::size_t offset, const void* data, std::size_t bytes) {
    UploadAlloc up;
    if (!Open() || !Upload(bytes, 4, up)) { SetError("Direct3D 12: upload memory could not be made"); return false; }
    std::memcpy(up.cpu, data, bytes);
    BufState(id, b.res, D3D12_RESOURCE_STATE_COPY_DEST);
    m_list->CopyBufferRegion(b.res, offset, up.res, up.offset, bytes);
    return true;
}

bool D3D12Device::CopyToTexture(DTex& t, const void* pixels) {
    std::vector<unsigned char> px; d3d::ToGpu(t.fmt, pixels, t.w, t.h, px);
    const D3D12_RESOURCE_DESC rd = t.res->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp; UINT rows = 0; UINT64 rowBytes = 0, total = 0;
    m_dev->GetCopyableFootprints(&rd, 0, 1, 0, &fp, &rows, &rowBytes, &total);
    UploadAlloc up;
    if (!Open() || !Upload(total, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT, up)) { SetError("Direct3D 12: upload memory could not be made"); return false; }
    const std::size_t tight = (std::size_t)t.w * d3d::GpuBytesPerPixel(t.fmt);
    for (int y = 0; y < t.h; ++y) std::memcpy(up.cpu + (std::size_t)y * fp.Footprint.RowPitch, px.data() + (std::size_t)y * tight, tight);
    fp.Offset = up.offset;
    TexState(t, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION dst; std::memset(&dst, 0, sizeof(dst));
    dst.pResource = t.res; dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; dst.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION src; std::memset(&src, 0, sizeof(src));
    src.pResource = up.res; src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; src.PlacedFootprint = fp;
    m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    CountUpload(px.size());
    return true;
}

// A dynamic buffer's contents into this frame's ring (once per frame it is used in; UpdateBufferDiscard writes it fresh).
bool D3D12Device::WriteDynamic(DBuf& b) {
    UploadAlloc up;
    if (!Upload(b.size, 16, up)) { SetError("Direct3D 12: upload memory could not be made"); return false; }
    std::memcpy(up.cpu, b.shadow.data(), b.size);
    b.ringAddr = up.gpu; b.ringFrame = m_deviceFrame;
    return true;
}

D3D12_GPU_VIRTUAL_ADDRESS D3D12Device::DynamicAddress(DBuf& b) {
    if (b.ringFrame != m_deviceFrame && !WriteDynamic(b)) return 0;
    return b.ringAddr;
}

// ---- Resources ---------------------------------------------------------------------------------------------------

BufferHandle D3D12Device::CreateBuffer(const BufferDesc& d) {
    if (d.size == 0 || d.size > 0x7fffffffu) { SetError("CreateBuffer: bad size"); return {}; }
    DBuf b; b.size = d.size; b.dynamic = d.dynamic;
    const BufferHandle h{NextId()};
    if (d.dynamic) {
        b.shadow.assign(d.size, 0);
        if (d.initialData) std::memcpy(b.shadow.data(), d.initialData, d.size);
        m_buffers[h.id] = std::move(b);
        return h;
    }
    D3D12_HEAP_PROPERTIES hp; std::memset(&hp, 0, sizeof(hp)); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    const D3D12_RESOURCE_DESC bd = BufferDescD3D12(d.size);
    if (FAILED(m_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_ID3D12Resource, (void**)&b.res)) || !b.res) {
        SetError("CreateBuffer: CreateCommittedResource failed"); return {};
    }
    DBuf& in = m_buffers[h.id] = std::move(b);
    if (d.initialData && !CopyToBuffer(h.id, in, 0, d.initialData, d.size)) { Bury(in.res); m_buffers.erase(h.id); return {}; }
    return h;
}

bool D3D12Device::MakeViews(DTex& t) {
    if (IsDepth(t.fmt)) {
        t.dsv = m_dsvPool.Alloc();
        if (!t.dsv.ptr) { SetError("CreateTexture: no depth view"); return false; }
        D3D12_DEPTH_STENCIL_VIEW_DESC dv; std::memset(&dv, 0, sizeof(dv));
        dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        m_dev->CreateDepthStencilView(t.res, &dv, t.dsv);
    } else if (t.rt) {
        t.rtv = m_rtvPool.Alloc();
        if (!t.rtv.ptr) { SetError("CreateTexture: no render target view"); return false; }
        m_dev->CreateRenderTargetView(t.res, nullptr, t.rtv);
    }
    if (t.sampled) {
        t.srv = m_srvPool.Alloc();
        if (!t.srv.ptr) { SetError("CreateTexture: no shader view"); return false; }
        D3D12_SHADER_RESOURCE_VIEW_DESC sv; std::memset(&sv, 0, sizeof(sv));
        sv.Format = IsDepth(t.fmt) ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : d3d::TexFormat(t.fmt, false);
        sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        sv.Texture2D.MipLevels = 1;
        m_dev->CreateShaderResourceView(t.res, &sv, t.srv);
    }
    return true;
}

TextureHandle D3D12Device::CreateTexture(const TextureDesc& d) {
    if (const char* bad = table::CheckTextureDesc(d, m_caps.maxTextureSize)) { SetError(bad); return {}; }
    const bool depth = IsDepth(d.format);
    D3D12_RESOURCE_DESC rd; std::memset(&rd, 0, sizeof(rd));
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = (UINT64)d.width; rd.Height = (UINT)d.height;
    rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.Format = d3d::TexFormat(d.format, depth && d.sampled);
    rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    if (depth) rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    else if (d.renderTarget) rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    DTex t; t.w = d.width; t.h = d.height; t.fmt = d.format; t.rt = d.renderTarget || depth; t.sampled = d.sampled;
    t.state = depth ? D3D12_RESOURCE_STATE_DEPTH_WRITE
                    : (d.renderTarget ? D3D12_RESOURCE_STATE_RENDER_TARGET
                                      : (d.initialData ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
    D3D12_CLEAR_VALUE cv; std::memset(&cv, 0, sizeof(cv));
    cv.Format = d3d::ViewFormat(d.format);
    if (depth) cv.DepthStencil.Depth = 1.0f;
    D3D12_HEAP_PROPERTIES hp; std::memset(&hp, 0, sizeof(hp)); hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    if (FAILED(m_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, t.state, t.rt ? &cv : nullptr, IID_ID3D12Resource, (void**)&t.res)) || !t.res) {
        SetError("CreateTexture: CreateCommittedResource failed"); return {};
    }
    if (!MakeViews(t)) { FreeTexture(t); return {}; }
    if (d.initialData && !CopyToTexture(t, d.initialData)) { FreeTexture(t); return {}; }
    TextureHandle h{NextId()}; m_textures[h.id] = t; return h;
}

SamplerHandle D3D12Device::CreateSampler(const SamplerDesc& d) {
    D3D12_SAMPLER_DESC sd; d3d::FillSamplerDesc(d, sd);
    const D3D12_CPU_DESCRIPTOR_HANDLE h = m_samplerPool.Alloc();
    if (!h.ptr) { SetError("CreateSampler: no descriptor"); return {}; }
    m_dev->CreateSampler(&sd, h);
    SamplerHandle s{NextId()}; m_samplers[s.id] = h; return s;
}

ShaderHandle D3D12Device::CreateShader(const ShaderDesc& d) {
    const std::string problem = d3d::ShaderProblem(d, "Direct3D 12");
    if (!problem.empty()) { SetError(problem); return {}; }
#if defined(OKAY_XBOX_UWP)
    return {};
#else
    DShader s;
    std::string e;
    if (!d3d::CompileStage(d.hlslVertex, "VSMain", "vs_5_0", d.debugName, s.vs, e) ||
        !d3d::CompileStage(d.hlslFragment, "PSMain", "ps_5_0", d.debugName, s.ps, e)) {
        Log::Error("[rhi d3d12] HLSL '", d.debugName, "': ", e);
        SetError(std::string("CreateShader '") + d.debugName + "': HLSL did not compile (see the log)");
        return {};
    }
    s.cbBytes = (d.uniformBytes + 15u) & ~15u;
    ShaderHandle h{NextId()}; m_shaders[h.id] = std::move(s); return h;
#endif
}

// The cache key: the pipeline's description as bytes (shader, layout, blend, depth, cull, topology) and the target formats.
std::string D3D12Device::PsoKey(const PipelineDesc& d, DXGI_FORMAT rtv, DXGI_FORMAT dsv) const {
    std::string k;
    auto put = [&k](std::uint32_t v) { k.append(reinterpret_cast<const char*>(&v), sizeof(v)); };
    put(d.shader.id); put((std::uint32_t)rtv); put((std::uint32_t)dsv);
    put((std::uint32_t)d.topology); put((std::uint32_t)d.cull);
    put(d.blend.enable); put((std::uint32_t)d.blend.srcColor); put((std::uint32_t)d.blend.dstColor);
    put((std::uint32_t)d.blend.srcAlpha); put((std::uint32_t)d.blend.dstAlpha); put(d.blend.writeMask);
    put(d.depth.test); put(d.depth.write); put((std::uint32_t)d.depth.compare);
    put((std::uint32_t)d.layout.StreamCount());
    for (int i = 0; i < d.layout.StreamCount(); ++i) { const VertexStream s = d.layout.Stream(i); put(s.stride); put((std::uint32_t)s.rate); }
    for (const VertexAttribute& a : d.layout.attributes) { put((std::uint32_t)a.location); put((std::uint32_t)a.format); put(a.offset); put(a.stream); }
    return k;
}

ID3D12PipelineState* D3D12Device::Pso(const PipelineDesc& d, const DShader& sh, DXGI_FORMAT rtv, DXGI_FORMAT dsv) {
    const std::string key = PsoKey(d, rtv, dsv);
    auto it = m_psos.find(key);
    if (it != m_psos.end()) return it->second;
    std::vector<D3D12_INPUT_ELEMENT_DESC> el;
    for (const VertexAttribute& a : d.layout.attributes) {
        D3D12_INPUT_ELEMENT_DESC e; std::memset(&e, 0, sizeof(e));
        const bool perInst = d.layout.Stream(a.stream).rate == InputRate::PerInstance;
        e.SemanticName = "TEXCOORD"; e.SemanticIndex = (UINT)a.location; e.Format = d3d::VertexFormatD3D(a.format);
        e.InputSlot = a.stream; e.AlignedByteOffset = a.offset;
        e.InputSlotClass = perInst ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        e.InstanceDataStepRate = perInst ? 1 : 0;
        el.push_back(e);
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd; std::memset(&pd, 0, sizeof(pd));
    pd.pRootSignature = m_root;
    pd.VS.pShaderBytecode = sh.vs.data(); pd.VS.BytecodeLength = sh.vs.size();
    pd.PS.pShaderBytecode = sh.ps.data(); pd.PS.BytecodeLength = sh.ps.size();
    D3D12_RENDER_TARGET_BLEND_DESC& rt = pd.BlendState.RenderTarget[0];
    rt.BlendEnable = d.blend.enable ? TRUE : FALSE; rt.LogicOpEnable = FALSE; rt.LogicOp = D3D12_LOGIC_OP_NOOP;
    rt.SrcBlend = (D3D12_BLEND)d3d::BlendD3D(d.blend.srcColor, false); rt.DestBlend = (D3D12_BLEND)d3d::BlendD3D(d.blend.dstColor, false);
    rt.BlendOp = D3D12_BLEND_OP_ADD;
    rt.SrcBlendAlpha = (D3D12_BLEND)d3d::BlendD3D(d.blend.srcAlpha, true); rt.DestBlendAlpha = (D3D12_BLEND)d3d::BlendD3D(d.blend.dstAlpha, true);
    rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = (UINT8)(d.blend.writeMask & 0xF);   // same bit order: r 1, g 2, b 4, a 8
    pd.SampleMask = 0xffffffffu;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode = d.cull == CullMode::None ? D3D12_CULL_MODE_NONE : (d.cull == CullMode::Back ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_FRONT);
    pd.RasterizerState.FrontCounterClockwise = FALSE;   // the RHI's CCW (y up) is Direct3D's CW (see D3D11Device.cpp)
    pd.RasterizerState.DepthClipEnable = TRUE;
    pd.DepthStencilState.DepthEnable = d.depth.test ? TRUE : FALSE;
    pd.DepthStencilState.DepthWriteMask = d.depth.test && d.depth.write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    pd.DepthStencilState.DepthFunc = (D3D12_COMPARISON_FUNC)d3d::CompareD3D(d.depth.compare);
    pd.InputLayout.pInputElementDescs = el.empty() ? nullptr : el.data(); pd.InputLayout.NumElements = (UINT)el.size();
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = rtv != DXGI_FORMAT_UNKNOWN ? 1u : 0u;
    pd.RTVFormats[0] = rtv;
    pd.DSVFormat = dsv;
    pd.SampleDesc.Count = 1;
    ID3D12PipelineState* pso = nullptr;
    if (FAILED(m_dev->CreateGraphicsPipelineState(&pd, IID_ID3D12PipelineState, (void**)&pso)) || !pso) return nullptr;
    m_psos[key] = pso;
    return pso;
}

PipelineHandle D3D12Device::CreatePipeline(const PipelineDesc& d) {
    auto sh = m_shaders.find(d.shader.id);
    if (!CheckPipeline(d, sh != m_shaders.end())) return {};
    // Made now for the usual targets (RGBA8, and a depth buffer when the pipeline uses depth), so a description the device
    // refuses (an input layout the vertex shader does not take) fails here, as on Direct3D 11. Other targets: at first use.
    const DXGI_FORMAT dsv = d.depth.test || d.depth.write ? DXGI_FORMAT_D24_UNORM_S8_UINT : DXGI_FORMAT_UNKNOWN;
    if (!Pso(d, sh->second, DXGI_FORMAT_R8G8B8A8_UNORM, dsv)) {
        SetError(std::string("CreatePipeline '") + d.debugName + "': the device refused the pipeline state (the vertex shader's TEXCOORDn inputs must match the layout)");
        return {};
    }
    PipelineHandle h{NextId()}; m_pipes[h.id] = DPipe{d}; return h;
}

SwapChainHandle D3D12Device::CreateSwapChain(int width, int height) {
    TextureDesc td; td.width = width; td.height = height; td.renderTarget = true; td.sampled = true; td.debugName = "back buffer";
    const TextureHandle t = CreateTexture(td);
    if (!t) return {};
    SwapChainHandle s{NextId()};
    m_textures[t.id].swapChain = s.id;
    m_swap[s.id] = t.id;
    return s;
}

bool D3D12Device::ResizeSwapChain(SwapChainHandle s, int width, int height) {
    return table::ResizeBackBuffer(m_swap, m_textures, s.id, width, height,
                                   [this](const TextureDesc& td) { return CreateTexture(td); }, [this](DTex& t) { FreeTexture(t); });
}

bool D3D12Device::UpdateBuffer(BufferHandle h, std::size_t offset, const void* data, std::size_t bytes) {
    DBuf* b = table::UpdateTarget(m_buffers, h.id, offset, bytes, data);
    if (!b) { SetError("UpdateBuffer: bad buffer or range"); return false; }
    if (!bytes) return true;
    if (b->dynamic) {   // the CPU copy, then the whole buffer into a fresh range of this frame's ring
        std::memcpy(b->shadow.data() + offset, data, bytes);
        if (!WriteDynamic(*b)) return false;
        CountUpload(b->size);
        return true;
    }
    if (!CopyToBuffer(h.id, *b, offset, data, bytes)) return false;
    CountUpload(bytes);
    return true;
}

bool D3D12Device::UpdateBufferDiscard(BufferHandle h, const void* data, std::size_t bytes) {
    DBuf* bp = table::DiscardTarget(m_buffers, h.id, bytes, data);
    if (!bp) { SetError("UpdateBufferDiscard: bad buffer or size"); return false; }
    DBuf& b = *bp;
    if (!b.dynamic) return UpdateBuffer(h, 0, data, bytes);
    // A fresh range of this frame's ring: draws already recorded keep reading the range they were given.
    UploadAlloc up;
    if (!Upload(b.size, 16, up)) { SetError("UpdateBufferDiscard: upload memory could not be made"); return false; }
    if (bytes) { std::memcpy(up.cpu, data, bytes); std::memcpy(b.shadow.data(), data, bytes); }
    b.ringAddr = up.gpu; b.ringFrame = m_deviceFrame;
    CountUpload(bytes);
    return true;
}

bool D3D12Device::UpdateTexture(TextureHandle h, const void* pixels) {
    auto it = m_textures.find(h.id);
    if (it == m_textures.end() || !pixels || IsDepth(it->second.fmt) || !it->second.res) { SetError("UpdateTexture: bad texture"); return false; }
    return CopyToTexture(it->second, pixels);
}

bool D3D12Device::ReadTexture(TextureHandle h, std::vector<std::uint8_t>& out) {
    auto it = m_textures.find(h.id);
    if (it == m_textures.end() || IsDepth(it->second.fmt) || !it->second.res) { SetError("ReadTexture: bad texture (depth cannot be read back on Direct3D 12 yet)"); return false; }
    DTex& t = it->second;
    const D3D12_RESOURCE_DESC rd = t.res->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp; UINT rows = 0; UINT64 rowBytes = 0, total = 0;
    m_dev->GetCopyableFootprints(&rd, 0, 1, 0, &fp, &rows, &rowBytes, &total);
    if (!Open()) return false;
    if (m_readbackSize < total) {
        Flush(); WaitFor(m_fenceValue, false);   // the old buffer may still be the target of an earlier read-back's copy
        if (!Open()) return false;
        SafeRelease(m_readback); m_readbackSize = 0;
        D3D12_HEAP_PROPERTIES hp; std::memset(&hp, 0, sizeof(hp)); hp.Type = D3D12_HEAP_TYPE_READBACK;
        const D3D12_RESOURCE_DESC bd = BufferDescD3D12(total);
        if (FAILED(m_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_ID3D12Resource, (void**)&m_readback)) || !m_readback) {
            SetError("ReadTexture: read-back buffer failed"); return false;
        }
        m_readbackSize = total;
    }
    TexState(t, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION dst; std::memset(&dst, 0, sizeof(dst));
    dst.pResource = m_readback; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = fp;
    D3D12_TEXTURE_COPY_LOCATION src; std::memset(&src, 0, sizeof(src));
    src.pResource = t.res; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; src.SubresourceIndex = 0;
    m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    Flush();
    WaitFor(m_fenceValue, false);   // the caller wants the pixels now: the one wait a read-back needs
    void* mapped = nullptr; D3D12_RANGE rr = {0, (SIZE_T)total};
    if (FAILED(m_readback->Map(0, &rr, &mapped)) || !mapped) { SetError("ReadTexture: Map failed"); return false; }
    const int cpuBpp = BytesPerPixel(t.fmt);
    out.assign((std::size_t)t.w * t.h * cpuBpp, 0);
    for (int y = 0; y < t.h; ++y)
        d3d::FromGpuRow(t.fmt, (const unsigned char*)mapped + fp.Offset + (std::size_t)y * fp.Footprint.RowPitch, t.w,
                        out.data() + (std::size_t)y * t.w * cpuBpp);
    D3D12_RANGE none = {0, 0};
    m_readback->Unmap(0, &none);
    CountReadback(out.size());
    return true;
}

void D3D12Device::Release(Kind k, std::uint32_t id) {
    switch (k) {
        case Kind::Buffer: table::Erase(m_buffers, id, [this](DBuf& b) { Bury(b.res); b.res = nullptr; }); break;
        case Kind::Texture: {
            auto it = m_textures.find(id);
            if (it == m_textures.end() || it->second.swapChain) break;   // a back buffer goes with its swap chain
            FreeTexture(it->second); m_textures.erase(it); break;
        }
        case Kind::Sampler: table::Erase(m_samplers, id, [this](D3D12_CPU_DESCRIPTOR_HANDLE& s) { m_samplerPool.Free(s); }); break;
        case Kind::Shader: {
            // Its pipeline state objects go too (the first 4 bytes of a cache key are the shader id).
            for (auto it = m_psos.begin(); it != m_psos.end();) {
                std::uint32_t sid = 0; std::memcpy(&sid, it->first.data(), sizeof(sid));
                if (sid == id) { Bury(it->second); it = m_psos.erase(it); } else ++it;
            }
            m_shaders.erase(id);
            break;
        }
        case Kind::Pipeline: m_pipes.erase(id); break;   // its PSO stays cached for pipelines with the same description
        case Kind::SwapChain: {
            auto it = m_swap.find(id);
            if (it != m_swap.end()) {
                auto t = m_textures.find(it->second);
                if (t != m_textures.end()) { FreeTexture(t->second); m_textures.erase(t); }
                m_swap.erase(it);
            }
            break;
        }
    }
}

// ---- Submit ------------------------------------------------------------------------------------------------------

bool D3D12Device::Submit(const CommandList& list) {
    if (!list.Error().empty()) { SetError("Submit: the list has an error: " + list.Error()); return false; }
    if (!Open()) return false;
    ++m_stats.submits;
    ID3D12GraphicsCommandList* c = m_list;
    c->SetGraphicsRootSignature(m_root);
    c->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const DPipe* pipe = nullptr; const DShader* shader = nullptr;
    DBuf* vb[kMaxVertexStreams] = {}; std::uint32_t vbId[kMaxVertexStreams] = {}, vbOffset[kMaxVertexStreams] = {};
    DBuf* ib = nullptr; std::uint32_t ibId = 0; IndexType ibType = IndexType::U16; std::uint32_t ibOffset = 0;
    const std::uint8_t* uniforms = nullptr; std::uint32_t uniformBytes = 0;
    std::uint32_t slotTex[kMaxTextureSlots] = {}, slotSampler[kMaxTextureSlots] = {};
    DXGI_FORMAT rtvFmt = DXGI_FORMAT_UNKNOWN, dsvFmt = DXGI_FORMAT_UNKNOWN;
    bool vbDirty = true, ibDirty = true, uniformsDirty = true, texDirty = true;
    bool ok = true;
    auto fail = [&](const std::string& e) { SetError("Submit: " + e); ok = false; };

    for (const CommandList::Command& cmd : list.Commands()) {
        if (!ok) break;
        switch (cmd.op) {
            case CommandList::Op::Transition: {
                ++m_stats.transitions;
                auto it = m_textures.find(cmd.a);
                if (it != m_textures.end()) TexState(it->second, StateD3D12((ResourceState)cmd.b));
                break;
            }
            case CommandList::Op::BeginPass: {
                const RenderPassDesc& p = list.Pass(cmd.a);
                DTex* ct = nullptr; DTex* dt = nullptr;
                if (!table::FindAttachments(m_textures, p, ct, dt, [](const DTex& t) { return t.rtv.ptr != 0; },
                                            [](const DTex& t) { return t.dsv.ptr != 0; })) { fail("bad render pass attachment"); break; }
                if (ct) TexState(*ct, D3D12_RESOURCE_STATE_RENDER_TARGET);
                if (dt) TexState(*dt, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                const D3D12_CPU_DESCRIPTOR_HANDLE rtv = ct ? ct->rtv : D3D12_CPU_DESCRIPTOR_HANDLE{};
                const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dt ? dt->dsv : D3D12_CPU_DESCRIPTOR_HANDLE{};
                c->OMSetRenderTargets(ct ? 1u : 0u, ct ? &rtv : nullptr, FALSE, dt ? &dsv : nullptr);
                rtvFmt = ct ? d3d::ViewFormat(ct->fmt) : DXGI_FORMAT_UNKNOWN;
                dsvFmt = dt ? DXGI_FORMAT_D24_UNORM_S8_UINT : DXGI_FORMAT_UNKNOWN;
                const DTex& any = ct ? *ct : *dt;
                const D3D12_VIEWPORT v = d3d::Viewport<D3D12_VIEWPORT>(0, 0, (float)any.w, (float)any.h);
                c->RSSetViewports(1, &v);
                const D3D12_RECT sc = {0, 0, (LONG)any.w, (LONG)any.h};   // Direct3D 12 draws nothing outside the scissor
                c->RSSetScissorRects(1, &sc);
                if (ct && p.colorLoad == LoadOp::Clear) c->ClearRenderTargetView(rtv, p.clearColor, 0, nullptr);
                if (dt && p.depthLoad == LoadOp::Clear) c->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, p.clearDepth, 0, 0, nullptr);
                pipe = nullptr; shader = nullptr; ib = nullptr; uniforms = nullptr; uniformBytes = 0;
                for (int k = 0; k < kMaxVertexStreams; ++k) { vb[k] = nullptr; vbOffset[k] = 0; }
                for (int k = 0; k < kMaxTextureSlots; ++k) slotTex[k] = slotSampler[k] = 0;
                vbDirty = ibDirty = uniformsDirty = texDirty = true;
                ++m_stats.passes;
                break;
            }
            case CommandList::Op::EndPass: break;
            case CommandList::Op::Viewport: {
                const D3D12_VIEWPORT v = d3d::ViewportOf<D3D12_VIEWPORT>(cmd);   // the RHI's bottom-left y is Direct3D's top-left y
                c->RSSetViewports(1, &v);
                break;
            }
            case CommandList::Op::Pipeline: {
                if (const char* e = table::FindPipeline(m_pipes, m_shaders, cmd.a, pipe, shader)) { fail(e); break; }
                ID3D12PipelineState* pso = Pso(pipe->desc, *shader, rtvFmt, dsvFmt);
                if (!pso) { fail("the device refused the pipeline state for this pass's targets"); break; }
                c->SetPipelineState(pso);
                vbDirty = uniformsDirty = true;
                CountPipelineBind(cmd.a);
                break;
            }
            case CommandList::Op::VertexBuffer: {
                auto it = m_buffers.find(cmd.a);
                if (it == m_buffers.end()) { fail("unknown vertex buffer"); break; }
                vb[cmd.c] = &it->second; vbId[cmd.c] = cmd.a; vbOffset[cmd.c] = cmd.b; vbDirty = true; break;
            }
            case CommandList::Op::IndexBuffer: {
                auto it = m_buffers.find(cmd.a);
                if (it == m_buffers.end()) { fail("unknown index buffer"); break; }
                ib = &it->second; ibId = cmd.a; ibType = (IndexType)cmd.b; ibOffset = cmd.c; ibDirty = true;
                break;
            }
            case CommandList::Op::Texture: {
                if (cmd.b) {
                    auto it = m_textures.find(cmd.b);
                    if (it == m_textures.end() || !m_samplers.count(cmd.c)) { fail("unknown texture or sampler"); break; }
                    if (!it->second.srv.ptr) { fail("texture was not made to be sampled"); break; }
                }
                slotTex[cmd.a] = cmd.b; slotSampler[cmd.a] = cmd.b ? cmd.c : 0; texDirty = true;
                break;
            }
            case CommandList::Op::Uniforms:
                table::UniformsOf(list, cmd, uniforms, uniformBytes); uniformsDirty = true; break;
            case CommandList::Op::Draw:
            case CommandList::Op::DrawIndexed: {
                // Direct3D 12 has one call for instanced and plain draws, so whether a stream is per instance does not matter here.
                const table::DrawArgs da = table::DrawArgsOf(cmd);
                const VertexLayout* layout = pipe ? &pipe->desc.layout : nullptr;
                if (const char* bad = table::CheckDraw(layout, vb, vbOffset, ib, ibOffset, ibType, da)) { fail(bad); break; }
                const bool indexed = da.indexed;
                const VertexLayout& L = *layout;
                // A dynamic buffer's ring copy belongs to one frame; a draw in a later frame writes it again first.
                for (int st = 0; st < kMaxVertexStreams; ++st)
                    if (vb[st] && vb[st]->dynamic && vb[st]->ringFrame != m_deviceFrame) vbDirty = true;
                if (indexed && ib->dynamic && ib->ringFrame != m_deviceFrame) ibDirty = true;
                if (vbDirty && !L.attributes.empty()) {
                    D3D12_VERTEX_BUFFER_VIEW views[kMaxVertexStreams]; std::memset(views, 0, sizeof(views));
                    for (int st = 0; st < L.StreamCount() && st < kMaxVertexStreams; ++st) {
                        if (!vb[st]) continue;
                        D3D12_GPU_VIRTUAL_ADDRESS base = 0;
                        if (vb[st]->dynamic) base = DynamicAddress(*vb[st]);
                        else { BufState(vbId[st], vb[st]->res, kBufferRead); base = vb[st]->res->GetGPUVirtualAddress(); }
                        if (!base) { fail("vertex buffer has no memory"); break; }
                        views[st].BufferLocation = base + vbOffset[st];
                        views[st].SizeInBytes = (UINT)(vb[st]->size - vbOffset[st]);
                        views[st].StrideInBytes = L.Stream(st).stride;
                    }
                    if (!ok) break;
                    c->IASetVertexBuffers(0, (UINT)L.StreamCount(), views);
                }
                vbDirty = false;
                if (indexed && ibDirty) {
                    D3D12_GPU_VIRTUAL_ADDRESS base = 0;
                    if (ib->dynamic) base = DynamicAddress(*ib);
                    else { BufState(ibId, ib->res, kBufferRead); base = ib->res->GetGPUVirtualAddress(); }
                    if (!base) { fail("index buffer has no memory"); break; }
                    D3D12_INDEX_BUFFER_VIEW iv;
                    iv.BufferLocation = base + ibOffset; iv.SizeInBytes = (UINT)(ib->size - ibOffset);
                    iv.Format = ibType == IndexType::U16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
                    c->IASetIndexBuffer(&iv);
                    ibDirty = false;
                }
                if (uniformsDirty && shader->cbBytes) {   // the uniform block into this frame's ring (root constant buffer view)
                    UploadAlloc up;
                    if (!Upload(shader->cbBytes, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT, up)) { fail("upload memory for uniforms"); break; }
                    std::memset(up.cpu, 0, shader->cbBytes);
                    if (uniforms) std::memcpy(up.cpu, uniforms, uniformBytes < shader->cbBytes ? uniformBytes : shader->cbBytes);
                    c->SetGraphicsRootConstantBufferView(0, up.gpu);
                }
                uniformsDirty = false;
                if (texDirty) {   // 8 shader views + 8 samplers into this frame's shader-visible heaps
                    D3D12_CPU_DESCRIPTOR_HANDLE vc, sc; D3D12_GPU_DESCRIPTOR_HANDLE vg, sg;
                    if (!GpuDescriptors(false, kMaxTextureSlots, vc, vg) || !GpuDescriptors(true, kMaxTextureSlots, sc, sg)) { fail("no shader-visible descriptors"); break; }
                    const UINT vinc = m_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    const UINT sinc = m_dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
                    for (int k = 0; k < kMaxTextureSlots; ++k) {
                        D3D12_CPU_DESCRIPTOR_HANDLE srcV = m_nullSrv, srcS = m_defaultSampler;
                        if (slotTex[k]) {
                            auto it = m_textures.find(slotTex[k]);
                            auto sm = m_samplers.find(slotSampler[k]);
                            if (it == m_textures.end() || sm == m_samplers.end()) { fail("a bound texture or sampler was destroyed"); break; }
                            TexState(it->second, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                            srcV = it->second.srv; srcS = sm->second;
                        }
                        D3D12_CPU_DESCRIPTOR_HANDLE dv = vc; dv.ptr += (SIZE_T)k * vinc;
                        D3D12_CPU_DESCRIPTOR_HANDLE ds = sc; ds.ptr += (SIZE_T)k * sinc;
                        m_dev->CopyDescriptorsSimple(1, dv, srcV, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                        m_dev->CopyDescriptorsSimple(1, ds, srcS, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
                    }
                    if (!ok) break;
                    BindHeaps();
                    c->SetGraphicsRootDescriptorTable(1, vg);
                    c->SetGraphicsRootDescriptorTable(2, sg);
                    texDirty = false;
                }
                if (indexed) c->DrawIndexedInstanced(da.count, da.instances, da.first, (INT)da.baseVertex, 0);
                else c->DrawInstanced(da.count, da.instances, da.first, 0);
                CountDraw(da.count, da.instances);
                break;
            }
        }
    }
    return ok;
}

} // namespace

Caps QueryD3D12Caps(void* d3d12Device) {
    Caps c;
    if (!d3d12Device) return c;
    ID3D12Device* dev = static_cast<ID3D12Device*>(d3d12Device);
    const D3D_FEATURE_LEVEL want[] = {D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D12_FEATURE_DATA_FEATURE_LEVELS fl; std::memset(&fl, 0, sizeof(fl));
    fl.NumFeatureLevels = 4; fl.pFeatureLevelsRequested = want; fl.MaxSupportedFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    dev->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &fl, sizeof(fl));
    c.backend = Backend::D3D12;
    c.deviceName = "Direct3D 12";
    char lv[32];
    std::snprintf(lv, sizeof(lv), "feature level %d_%d", ((int)fl.MaxSupportedFeatureLevel >> 12) & 0xF, ((int)fl.MaxSupportedFeatureLevel >> 8) & 0xF);
    c.version = lv;
    c.maxTextureSize = 16384;      // D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION (feature level 11_0 and up)
    c.floatRenderTargets = true;
    c.depthTextures = true;
    c.indexU32 = true;
    c.drawBaseVertex = true;
    c.instancing = true;
    c.needsBarriers = true;        // the recorded transitions become resource barriers
    c.framesInFlight = kFrames;
    return c;
}

std::unique_ptr<Device> CreateD3D12Device(void* d3d12Device, void* commandQueue) {
    if (!d3d12Device) return nullptr;
    std::unique_ptr<D3D12Device> d(new D3D12Device(static_cast<ID3D12Device*>(d3d12Device), static_cast<ID3D12CommandQueue*>(commandQueue)));
    if (!d->Init()) { Log::Error("[rhi d3d12] the device could not be set up"); return nullptr; }
    return std::unique_ptr<Device>(d.release());
}

std::size_t D3D12PipelineStates(Device& dev) {
    if (dev.GetBackend() != Backend::D3D12) return 0;
    return static_cast<D3D12Device&>(dev).PsoCount();
}

} // namespace rhi
} // namespace okay

#endif // _WIN32
