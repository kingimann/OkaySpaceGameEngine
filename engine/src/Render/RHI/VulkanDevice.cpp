// RHI Vulkan backend. It opens the Vulkan loader at run time (libvulkan.so.1, vulkan-1.dll; no link-time dependency),
// makes its own instance and device on the first physical device with a graphics queue (a discrete one first), and runs
// the RHI's command lists on that queue. The declarations it calls are ours (VulkanApi.hpp, typed from the Vulkan
// specification), and so is every shader it runs: SPIR-V from OkayShader or rhi::SpirvStage (ShaderDesc::spirvVertex /
// spirvFragment, checked by ValidateSpirvDesc before vkCreateShaderModule).
//
// Frames in flight. As the Direct3D 12 device: kFrames (3) frame slots, each with its own command pool, upload ring (pages
// of host-visible, coherent memory, persistently mapped: uniforms, dynamic buffers, staging for buffer and texture
// uploads) and descriptor pools. Work is recorded into one open command buffer; Flush() submits it with a fence from a
// pool and gives it the next submission serial. EndFrame() (FrameEnding) flushes, moves to the next slot and waits only
// if that slot's last submission (framesInFlight frames ago) has not finished (Stats::frameWaits); then the slot's
// command pool, ring and descriptor pools are reset. ReadTexture is the one other wait (Stats::cpuWaits counts both).
//
// Mapping:
//   Buffer -> a VkBuffer in device-local memory, uploads copied from the ring (vkCmdCopyBuffer). A dynamic buffer lives in
//   the ring (as on Direct3D 12): UpdateBufferDiscard writes a fresh range of this frame's ring and draws read it there; a
//   CPU copy keeps its contents, written again the first time a later frame uses it.
//   Texture -> a VkImage (optimal tiling) in device-local memory with a view (a depth texture: an attachment view and, when
//   sampled, a depth-only view). Upload: vkCmdCopyBufferToImage from the ring. Read-back: vkCmdCopyImageToBuffer into a
//   host-visible buffer, then a wait for that submission.
//   Sampler -> a VkSampler. Shader -> two VkShaderModules (the description's SPIR-V).
//   Pipeline -> a VkPipeline per distinct (pipeline description, colour format, depth format), cached by those bytes (two
//   RHI pipelines with the same description share one); made against a render pass of those formats, which makes it
//   compatible with every render pass of the same formats whatever its load operations. Viewport and scissor are dynamic.
//   A vertex input the shader reads but the layout does not give reads (0, 0, 0, 1) from a small buffer with stride 0,
//   as OpenGL's default attribute value (rhi.md: "missing ones (0,0,0,1)").
//   Binding model (one pipeline layout for every pipeline): descriptor set 0, binding 0 the uniform block (a range of the
//   ring, 256-byte aligned: the largest minUniformBufferOffsetAlignment Vulkan allows), bindings 1-8 the texture slots as
//   combined image samplers (empty slots: a 1x1 zero texture and a nearest / clamp sampler). A draw whose uniforms or
//   textures changed allocates a set from the frame's descriptor pool and writes it.
//   Render pass -> a VkRenderPass per (colour format, depth format, load operations), a VkFramebuffer per (colour, depth)
//   texture pair (dropped with either texture).
//
// Resource states. Every image's layout is tracked; the RHI's recorded transitions, attachments and sampled textures
// become image barriers only when the layout changes (attachments get one each pass, for the write after write between
// passes), all recorded before vkCmdBeginRenderPass (Vulkan allows no barrier inside a render pass without a subpass
// self-dependency). Buffers: one global barrier after uploads (transfer writes -> vertex, index, uniform and shader reads)
// before the next pass, and one before an upload that follows draws (reads -> transfer write).
//
// Conventions. Vulkan's clip space has y = -1 at framebuffer row 0, which is the RHI's row 0, so nothing is flipped (rows
// stored as given, the viewport's y is the RHI's y); depth 0..1 comes from rhiClip in the vertex stage (z' = (z + w) / 2).
// Vulkan's polygon area has the opposite sign of OpenGL's for the same coordinates, so the RHI's counter-clockwise front
// faces are VK_FRONT_FACE_CLOCKWISE.
//
// Memory: our own sub-allocator (VulkanMemory.hpp): 32 MB blocks per memory type, linear (buffers) and optimal (images)
// resources in separate blocks so bufferImageGranularity never matters; anything over 16 MB gets a block of its own.
//
// Lifetime. Destroy() keeps a resource for framesInFlight EndFrame calls (Device::Defer); then its Vulkan objects go to a
// list tagged with the serial of the last submission that may use them, and are destroyed once that submission's fence
// has signalled.
//
// Written by us from the Vulkan 1.0 specification (instance and device creation, queues and command buffers, fences,
// memory types and allocation, buffers and images, image layouts and pipeline barriers, render passes and framebuffers,
// graphics pipelines and their fixed-function state, descriptor sets, copy commands, the rasterization rules) and the RHI
// design (docs/rendering/rhi.md). UNVERIFIED: compiled here, but this machine has the Vulkan loader and no driver, so no
// line of it has run; tests/test_rhi_vulkan.cpp runs the shared device checks wherever a driver is present.
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Render/RHI/VulkanApi.hpp"
#include "okay/Render/RHI/VulkanMemory.hpp"
#include "okay/Render/Spirv.hpp"
#include "okay/Core/Log.hpp"
#include "BackendTables.hpp"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace okay {
namespace rhi {
namespace {

constexpr int kFrames = 3;
constexpr vk::DeviceSize kBlockSize = 32ull << 20;          // device memory block of the sub-allocator
constexpr vk::DeviceSize kOwnBlock = 16ull << 20;           // larger resources get a block of their own
constexpr vk::DeviceSize kUploadPage = 1ull << 20;          // upload ring page
constexpr vk::DeviceSize kDedicatedUpload = 4 * kUploadPage;   // larger uploads: their own staging buffer
constexpr vk::DeviceSize kUniformAlign = 256;               // the largest minUniformBufferOffsetAlignment allowed
constexpr std::uint32_t kSetsPerPool = 512;
constexpr std::uint32_t kDefaultBinding = kMaxVertexStreams;   // the (0, 0, 0, 1) attribute's binding

// ---- The loader ------------------------------------------------------------------------------------------------------

struct Library {
    void* handle = nullptr;
    vk::PFN_GetInstanceProcAddr gipa = nullptr;
    ~Library() { Close(); }
    bool Open(std::string& why) {
#if defined(_WIN32)
        HMODULE m = LoadLibraryA("vulkan-1.dll");
        if (!m) { why = "no Vulkan: vulkan-1.dll is not installed"; return false; }
        handle = (void*)m;
        gipa = reinterpret_cast<vk::PFN_GetInstanceProcAddr>(reinterpret_cast<void (*)()>(GetProcAddress(m, "vkGetInstanceProcAddr")));
#else
        handle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!handle) { why = "no Vulkan: libvulkan.so.1 is not installed"; return false; }
        gipa = reinterpret_cast<vk::PFN_GetInstanceProcAddr>(dlsym(handle, "vkGetInstanceProcAddr"));
#endif
        if (!gipa) { why = "no Vulkan: the loader has no vkGetInstanceProcAddr"; Close(); return false; }
        return true;
    }
    void Close() {
        if (!handle) return;
#if defined(_WIN32)
        FreeLibrary((HMODULE)handle);
#else
        dlclose(handle);
#endif
        handle = nullptr; gipa = nullptr;
    }
};

template <class F> void Load(F& out, vk::PFN_VoidFunction p) { out = reinterpret_cast<F>(p); }

// ---- Formats and states ---------------------------------------------------------------------------------------------

vk::Format ColorFormat(Format f) {
    switch (f) {
        case Format::RGBA8: return vk::kFormatR8G8B8A8Unorm;
        case Format::RGBA16F: return vk::kFormatR16G16B16A16Sfloat;
        case Format::RGBA32F: return vk::kFormatR32G32B32A32Sfloat;
        case Format::Depth: break;
    }
    return 0;
}
vk::Format VertexFormatVk(VertexFormat f) {
    switch (f) {
        case VertexFormat::Float1: return vk::kFormatR32Sfloat;
        case VertexFormat::Float2: return vk::kFormatR32G32Sfloat;
        case VertexFormat::Float3: return vk::kFormatR32G32B32Sfloat;
        case VertexFormat::Float4: return vk::kFormatR32G32B32A32Sfloat;
        case VertexFormat::UNorm8x4: return vk::kFormatR8G8B8A8Unorm;
    }
    return vk::kFormatR32G32B32Sfloat;
}
vk::ImageLayout LayoutOf(ResourceState s, bool depth) {
    switch (s) {
        case ResourceState::RenderTarget: return vk::kLayoutColorAttachment;
        case ResourceState::DepthWrite: return vk::kLayoutDepthStencilAttachment;
        case ResourceState::ShaderRead: return vk::kLayoutShaderReadOnly;
        case ResourceState::CopySource: return vk::kLayoutTransferSrc;
        case ResourceState::Present: return depth ? vk::kLayoutDepthStencilAttachment : vk::kLayoutColorAttachment;   // off-screen back buffers
        case ResourceState::Unknown: break;
    }
    return vk::kLayoutUndefined;
}
/// The pipeline stages and accesses that use an image in `layout` (both sides of a barrier).
void LayoutUse(vk::ImageLayout layout, vk::Flags& stages, vk::Flags& access) {
    switch (layout) {
        case vk::kLayoutTransferDst: stages = vk::kPipeTransfer; access = vk::kAccTransferWrite; return;
        case vk::kLayoutTransferSrc: stages = vk::kPipeTransfer; access = vk::kAccTransferRead; return;
        case vk::kLayoutShaderReadOnly: stages = vk::kPipeFragmentShader | vk::kPipeVertexShader; access = vk::kAccShaderRead; return;
        case vk::kLayoutColorAttachment: stages = vk::kPipeColorOutput; access = vk::kAccColorRead | vk::kAccColorWrite; return;
        case vk::kLayoutDepthStencilAttachment: stages = vk::kPipeEarlyTests | vk::kPipeLateTests; access = vk::kAccDepthRead | vk::kAccDepthWrite; return;
        default: stages = vk::kPipeTop; access = 0; return;
    }
}

// ---- Memory ---------------------------------------------------------------------------------------------------------

struct MemAlloc { int block = -1; vk::DeviceMemory mem = 0; vk::DeviceSize offset = 0, size = 0; unsigned char* cpu = nullptr; };

/// Blocks of device memory handed out in ranges (RangeAllocator per block). Host-visible blocks stay mapped.
class Memory {
public:
    void Init(const vk::Functions* f, vk::Device dev, const vk::PhysicalDeviceMemoryProperties& props) { F = f; m_dev = dev; m_props = props; }
    /// A range for `req` in a memory type with all of `want` (and `prefer` where one has it). `linear`: a buffer.
    bool Alloc(const vk::MemoryRequirements& req, vk::Flags want, vk::Flags prefer, bool linear, MemAlloc& out) {
        const int type = PickType(req.memoryTypeBits, want, prefer);
        if (type < 0) return false;
        const bool own = req.size > kOwnBlock;
        if (!own) {
            for (std::size_t i = 0; i < m_blocks.size(); ++i) {
                Block* b = m_blocks[i].get();
                if (!b || b->own || b->type != type || b->linear != linear) continue;
                vk::DeviceSize at = 0;
                if (b->ranges.Alloc(req.size, req.alignment, at)) { Fill(out, (int)i, at, req.size); return true; }
            }
        }
        const vk::DeviceSize size = own ? req.size : kBlockSize;
        vk::MemoryAllocateInfo ai; ai.allocationSize = size; ai.memoryTypeIndex = (std::uint32_t)type;
        vk::DeviceMemory mem = 0;
        if (F->AllocateMemory(m_dev, &ai, nullptr, &mem) != vk::kSuccess || !mem) return false;
        std::unique_ptr<Block> b(new Block());
        b->mem = mem; b->type = type; b->linear = linear; b->own = own; b->ranges.Reset(size);
        if (m_props.memoryTypes[type].propertyFlags & vk::kMemHostVisible) {
            void* p = nullptr;
            if (F->MapMemory(m_dev, mem, 0, size, 0, &p) != vk::kSuccess || !p) { F->FreeMemory(m_dev, mem, nullptr); return false; }
            b->cpu = static_cast<unsigned char*>(p);
        }
        vk::DeviceSize at = 0;
        b->ranges.Alloc(req.size, req.alignment, at);
        int slot = -1;
        for (std::size_t i = 0; i < m_blocks.size(); ++i) if (!m_blocks[i]) { slot = (int)i; break; }
        if (slot < 0) { slot = (int)m_blocks.size(); m_blocks.emplace_back(); }
        m_blocks[(std::size_t)slot] = std::move(b);
        Fill(out, slot, at, req.size);
        return true;
    }
    void Free(MemAlloc& a) {
        if (a.block < 0 || (std::size_t)a.block >= m_blocks.size() || !m_blocks[(std::size_t)a.block]) return;
        Block& b = *m_blocks[(std::size_t)a.block];
        b.ranges.Free(a.offset, a.size);
        if (b.own) Drop(a.block);   // a block of its own goes with its one resource; shared blocks are kept for reuse
        a = MemAlloc{};
    }
    void Destroy() { for (std::size_t i = 0; i < m_blocks.size(); ++i) Drop((int)i); m_blocks.clear(); }
    std::size_t Blocks() const { std::size_t n = 0; for (const auto& b : m_blocks) n += b ? 1 : 0; return n; }
    vk::DeviceSize UsedBytes() const { vk::DeviceSize n = 0; for (const auto& b : m_blocks) if (b) n += b->ranges.Used(); return n; }

private:
    struct Block { vk::DeviceMemory mem = 0; int type = 0; bool linear = false, own = false; unsigned char* cpu = nullptr; RangeAllocator ranges; };
    int PickType(std::uint32_t bits, vk::Flags want, vk::Flags prefer) const {
        int fallback = -1;
        for (std::uint32_t i = 0; i < m_props.memoryTypeCount && i < 32; ++i) {
            if (!(bits & (1u << i))) continue;
            const vk::Flags f = m_props.memoryTypes[i].propertyFlags;
            if ((f & want) != want) continue;
            if ((f & prefer) == prefer) return (int)i;
            if (fallback < 0) fallback = (int)i;
        }
        return fallback;
    }
    void Fill(MemAlloc& out, int block, vk::DeviceSize at, vk::DeviceSize size) const {
        const Block& b = *m_blocks[(std::size_t)block];
        out.block = block; out.mem = b.mem; out.offset = at; out.size = size; out.cpu = b.cpu ? b.cpu + at : nullptr;
    }
    void Drop(int i) {
        std::unique_ptr<Block>& b = m_blocks[(std::size_t)i];
        if (!b) return;
        if (b->cpu) F->UnmapMemory(m_dev, b->mem);
        F->FreeMemory(m_dev, b->mem, nullptr);
        b.reset();
    }
    const vk::Functions* F = nullptr;
    vk::Device m_dev = nullptr;
    vk::PhysicalDeviceMemoryProperties m_props{};
    std::vector<std::unique_ptr<Block>> m_blocks;
};

// ---- Records ----------------------------------------------------------------------------------------------------------

struct VBuf {
    vk::Buffer buf = 0; MemAlloc mem;     // device-local (not dynamic)
    std::size_t size = 0;
    bool dynamic = false;
    std::vector<unsigned char> shadow;    // dynamic: the whole contents
    vk::Buffer ringBuf = 0; vk::DeviceSize ringOff = 0; std::uint64_t ringFrame = ~0ull;   // dynamic: this frame's copy
};
struct VTex {
    std::uint32_t id = 0;
    vk::Image img = 0; MemAlloc mem;
    vk::ImageView view = 0;               // colour: the one view; depth: the attachment view
    vk::ImageView sampleView = 0;         // depth that is sampled: a depth-only view (else = view)
    vk::Format vkfmt = 0; vk::Flags aspect = vk::kAspectColor;
    vk::ImageLayout layout = vk::kLayoutUndefined;
    int w = 0, h = 0; Format fmt = Format::RGBA8;
    bool rt = false, sampled = true;
    std::uint32_t swapChain = 0;
};
struct VShader {
    vk::ShaderModule vs = 0, fs = 0;
    std::uint32_t cbBytes = 0;
    std::vector<int> inputs;              // the vertex stage's input locations
};
struct VPipe { PipelineDesc desc; };

struct UploadPage { vk::Buffer buf = 0; MemAlloc mem; vk::DeviceSize size = 0; };
struct UploadAlloc { vk::Buffer buf = 0; unsigned char* cpu = nullptr; vk::DeviceSize offset = 0; };

struct FrameSlot {
    vk::CommandPool pool = 0;
    std::vector<vk::CommandBuffer> cbs; std::size_t cbUsed = 0;
    std::vector<UploadPage> pages; std::size_t page = 0; vk::DeviceSize used = 0;
    std::vector<vk::DescriptorPool> dpools; std::size_t dpool = 0;
    std::uint64_t serial = 0;             // the last submission recorded in this slot
};

class VulkanDevice final : public Device {
public:
    explicit VulkanDevice(std::unique_ptr<Library> lib) : m_lib(std::move(lib)) {}
    bool Init(std::string& why);
    ~VulkanDevice() override;

    // dup-allow: the Device interface's overrides, declared by every backend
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
    std::size_t PipelineCount() const { return m_pipelines.size(); }
    std::size_t MemoryBlocks() const { return m_mem.Blocks(); }

protected:
    void Release(Kind k, std::uint32_t id) override;
    void FrameEnding() override;

private:
    // ---- submission, fences, the grave ----
    FrameSlot& Cur() { return m_slots[m_slot]; }
    bool Open();
    void Flush();
    void Poll();
    void WaitSerial(std::uint64_t serial, bool frameSlot);
    std::uint64_t PendingSerial() const { return m_open ? m_submitted + 1 : m_submitted; }
    enum class GK : std::uint8_t { Buffer, Image, View, Framebuffer, Pipeline, Module, Sampler };
    struct Grave { GK kind; vk::Handle64 h; MemAlloc mem; std::uint64_t serial; };
    void Bury(GK k, vk::Handle64 h, const MemAlloc& m = MemAlloc{}) { if (h || m.block >= 0) m_grave.push_back(Grave{k, h, m, PendingSerial()}); }
    void DestroyNow(Grave& g);
    void CollectGrave();
    // ---- memory and uploads ----
    bool MakeBuffer(vk::DeviceSize size, vk::Flags usage, vk::Flags want, vk::Flags prefer, vk::Buffer& buf, MemAlloc& mem);
    bool Upload(vk::DeviceSize bytes, vk::DeviceSize align, UploadAlloc& out);
    bool WriteDynamic(VBuf& b);
    bool DynamicRange(VBuf& b, vk::Buffer& buf, vk::DeviceSize& off) {
        if (b.ringFrame != m_deviceFrame && !WriteDynamic(b)) return false;
        buf = b.ringBuf; off = b.ringOff; return true;
    }
    bool CopyToBuffer(VBuf& b, std::size_t offset, const void* data, std::size_t bytes);
    bool CopyToTexture(VTex& t, const void* pixels);
    void BeforeTransferWrite();
    // ---- layouts ----
    void Layout(VTex& t, vk::ImageLayout want, bool attachment = false);
    void FlushBarriers();
    // ---- textures, passes, pipelines ----
    bool MakeTexture(const TextureDesc& d, VTex& t);
    void FreeTexture(VTex& t);
    vk::RenderPass Pass(vk::Format color, vk::Format depth, LoadOp colorLoad, LoadOp depthLoad);
    vk::Framebuffer Framebuffer(VTex* ct, VTex* dt, vk::RenderPass rp);
    std::string PipelineKey(const PipelineDesc& d, vk::Format color, vk::Format depth) const;
    vk::Pipeline PipelineFor(const PipelineDesc& d, const VShader& sh, vk::Format color, vk::Format depth);
    vk::DescriptorSet NewSet();

    std::unique_ptr<Library> m_lib;
    vk::Functions F;
    vk::Instance m_instance = nullptr;
    vk::PhysicalDevice m_phys = nullptr;
    vk::Device m_dev = nullptr;
    vk::Queue m_queue = nullptr;
    std::uint32_t m_family = 0;
    vk::Format m_depthFormat = vk::kFormatD32Sfloat;
    vk::Flags m_depthAspect = vk::kAspectDepth;
    Memory m_mem;
    vk::DescriptorSetLayout m_setLayout = 0;
    vk::PipelineLayout m_pipeLayout = 0;
    FrameSlot m_slots[kFrames];
    int m_slot = 0;
    std::uint64_t m_deviceFrame = 0;
    vk::CommandBuffer m_cb = nullptr;
    bool m_open = false;
    std::uint64_t m_submitted = 0, m_completed = 0;
    struct InFlight { std::uint64_t serial; vk::Fence fence; };
    std::vector<InFlight> m_inflight;      // in submission order
    std::vector<vk::Fence> m_freeFences;   // reset, ready for reuse
    std::vector<Grave> m_grave;
    std::vector<vk::ImageMemoryBarrier> m_imgBarriers; vk::Flags m_barSrc = 0, m_barDst = 0;
    bool m_transferPending = false;        // uploads recorded since the last barrier to readers
    bool m_readsSinceTransfer = false;     // draws recorded since the last barrier to transfer writes
    vk::Buffer m_readback = 0; MemAlloc m_readbackMem; vk::DeviceSize m_readbackSize = 0;
    vk::Buffer m_defaultAttr = 0; MemAlloc m_defaultAttrMem;   // (0, 0, 0, 1)
    vk::Buffer m_nullUbo = 0; MemAlloc m_nullUboMem;
    VTex m_nullTex; vk::Sampler m_defaultSampler = 0;
    std::unordered_map<std::uint64_t, vk::RenderPass> m_passes;   // key: formats and load ops
    struct Fb { std::uint32_t color, depth; vk::Framebuffer fb; };
    std::vector<Fb> m_fbs;
    std::unordered_map<std::string, vk::Pipeline> m_pipelines;    // the pipeline cache

    Caps m_caps;
    std::unordered_map<std::uint32_t, VBuf> m_buffers;
    std::unordered_map<std::uint32_t, VTex> m_textures;
    std::unordered_map<std::uint32_t, vk::Sampler> m_samplers;
    std::unordered_map<std::uint32_t, VShader> m_shaders;
    std::unordered_map<std::uint32_t, VPipe> m_pipes;
    std::unordered_map<std::uint32_t, std::uint32_t> m_swap;     // swap chain -> back buffer texture
};

// ---- Setup ------------------------------------------------------------------------------------------------------------

bool VulkanDevice::Init(std::string& why) {
    F.GetInstanceProcAddr = m_lib->gipa;
    Load(F.CreateInstance, F.GetInstanceProcAddr(nullptr, "vkCreateInstance"));
    if (!F.CreateInstance) { why = "no Vulkan: the loader has no vkCreateInstance"; return false; }
    vk::ApplicationInfo app; app.pApplicationName = "OkayEngine"; app.pEngineName = "OkayEngine"; app.apiVersion = vk::kApiVersion10;
    vk::InstanceCreateInfo ici; ici.pApplicationInfo = &app;
    const vk::Result r = F.CreateInstance(&ici, nullptr, &m_instance);
    if (r != vk::kSuccess || !m_instance) {
        why = r == vk::kErrorIncompatibleDriver ? "no Vulkan: no driver (the loader found no installable client driver)"
                                                : "no Vulkan: vkCreateInstance failed (" + std::to_string(r) + ")";
        m_instance = nullptr;
        return false;
    }
#define OKAY_VK_LOAD_INSTANCE(name, ret, params) Load(F.name, F.GetInstanceProcAddr(m_instance, "vk" #name));
    OKAY_VK_INSTANCE_FUNCS(OKAY_VK_LOAD_INSTANCE)
#undef OKAY_VK_LOAD_INSTANCE
    if (!F.DestroyInstance || !F.EnumeratePhysicalDevices || !F.CreateDevice || !F.GetDeviceProcAddr) { why = "no Vulkan: instance functions missing"; return false; }

    // The physical device: a graphics queue, then discrete before integrated before the rest.
    std::uint32_t n = 0;
    F.EnumeratePhysicalDevices(m_instance, &n, nullptr);
    if (n == 0) { why = "no Vulkan: no physical device"; return false; }
    std::vector<vk::PhysicalDevice> devs(n);
    F.EnumeratePhysicalDevices(m_instance, &n, devs.data());
    devs.resize(n);
    // The properties are written into a buffer with room to spare (a driver's structure is never larger than this).
    struct alignas(8) PropsBuf { vk::PhysicalDeviceProperties p; unsigned char spare[1024]; };
    std::unique_ptr<PropsBuf> best;
    int bestRank = -1;
    for (vk::PhysicalDevice pd : devs) {
        std::uint32_t qn = 0;
        F.GetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<vk::QueueFamilyProperties> qf(qn);
        F.GetPhysicalDeviceQueueFamilyProperties(pd, &qn, qf.data());
        int family = -1;
        for (std::uint32_t i = 0; i < qn && i < qf.size(); ++i) if ((qf[i].queueFlags & vk::kQueueGraphics) && qf[i].queueCount) { family = (int)i; break; }
        if (family < 0) continue;
        std::unique_ptr<PropsBuf> pb(new PropsBuf());
        std::memset(pb.get(), 0, sizeof(PropsBuf));
        F.GetPhysicalDeviceProperties(pd, &pb->p);
        const std::uint32_t t = pb->p.deviceType;
        const int rank = t == vk::kDeviceTypeDiscrete ? 4 : t == vk::kDeviceTypeIntegrated ? 3 : t == vk::kDeviceTypeVirtual ? 2 : t == vk::kDeviceTypeCpu ? 1 : 0;
        if (rank > bestRank) { bestRank = rank; best = std::move(pb); m_phys = pd; m_family = (std::uint32_t)family; }
    }
    if (!m_phys) { why = "no Vulkan: no device with a graphics queue"; return false; }

    const float prio = 1.0f;
    vk::DeviceQueueCreateInfo q; q.queueFamilyIndex = m_family; q.queueCount = 1; q.pQueuePriorities = &prio;
    vk::DeviceCreateInfo dci; dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &q;
    if (F.CreateDevice(m_phys, &dci, nullptr, &m_dev) != vk::kSuccess || !m_dev) { why = "Vulkan: vkCreateDevice failed"; m_dev = nullptr; return false; }
#define OKAY_VK_LOAD_DEVICE(name, ret, params) Load(F.name, F.GetDeviceProcAddr(m_dev, "vk" #name));
    OKAY_VK_DEVICE_FUNCS(OKAY_VK_LOAD_DEVICE)
#undef OKAY_VK_LOAD_DEVICE
    const char* missing = nullptr;
#define OKAY_VK_CHECK(name, ret, params) if (!F.name && !missing) missing = "vk" #name;
    OKAY_VK_DEVICE_FUNCS(OKAY_VK_CHECK)
#undef OKAY_VK_CHECK
    if (missing) {   // the device is given back here: the destructor calls device functions only with all of them loaded
        why = std::string("Vulkan: the device has no ") + missing;
        if (F.DestroyDevice) F.DestroyDevice(m_dev, nullptr);
        m_dev = nullptr;
        return false;
    }
    F.GetDeviceQueue(m_dev, m_family, 0, &m_queue);
    vk::PhysicalDeviceMemoryProperties mp; std::memset(&mp, 0, sizeof(mp));
    F.GetPhysicalDeviceMemoryProperties(m_phys, &mp);
    m_mem.Init(&F, m_dev, mp);

    // The depth format: 32-bit float when it can be an attachment, else 24-bit with stencil (one of the two must be).
    vk::FormatProperties fp{};
    F.GetPhysicalDeviceFormatProperties(m_phys, vk::kFormatD32Sfloat, &fp);
    if (!(fp.optimalTilingFeatures & vk::kFeatDepthStencilAttachment)) { m_depthFormat = vk::kFormatD24UnormS8Uint; m_depthAspect = vk::kAspectDepth | vk::kAspectStencil; }

    // Caps.
    m_caps.backend = Backend::Vulkan;
    m_caps.deviceName = std::string(best->p.deviceName, strnlen(best->p.deviceName, sizeof(best->p.deviceName)));
    char ver[64];
    std::snprintf(ver, sizeof ver, "Vulkan %u.%u.%u", best->p.apiVersion >> 22, (best->p.apiVersion >> 12) & 0x3FF, best->p.apiVersion & 0xFFF);
    m_caps.version = ver;
    char ven[32]; std::snprintf(ven, sizeof ven, "0x%04X", best->p.vendorID);
    m_caps.vendor = ven;
    m_caps.maxTextureSize = (int)(best->p.limits.maxImageDimension2D > 16384 ? 16384 : best->p.limits.maxImageDimension2D);
    m_caps.floatRenderTargets = true;   // RGBA16F and RGBA32F colour attachments are required of every Vulkan device
    m_caps.depthTextures = true;
    m_caps.indexU32 = true;
    m_caps.drawBaseVertex = true;
    m_caps.instancing = true;
    m_caps.needsBarriers = true;
    m_caps.framesInFlight = kFrames;

    // The one descriptor set layout and pipeline layout: binding 0 uniforms, 1..8 combined image samplers.
    vk::DescriptorSetLayoutBinding b[1 + kMaxTextureSlots];
    b[0].binding = spirv::kRhiUniformBinding; b[0].descriptorType = vk::kDescUniformBuffer; b[0].stageFlags = vk::kStageVertex | vk::kStageFragment;
    for (int i = 0; i < kMaxTextureSlots; ++i) {
        b[1 + i].binding = spirv::kRhiFirstTextureBinding + (std::uint32_t)i; b[1 + i].descriptorType = vk::kDescCombinedImageSampler;
        b[1 + i].stageFlags = vk::kStageVertex | vk::kStageFragment;
    }
    vk::DescriptorSetLayoutCreateInfo sl; sl.bindingCount = 1 + kMaxTextureSlots; sl.pBindings = b;
    if (F.CreateDescriptorSetLayout(m_dev, &sl, nullptr, &m_setLayout) != vk::kSuccess) { why = "Vulkan: descriptor set layout"; return false; }
    vk::PipelineLayoutCreateInfo pl; pl.setLayoutCount = 1; pl.pSetLayouts = &m_setLayout;
    if (F.CreatePipelineLayout(m_dev, &pl, nullptr, &m_pipeLayout) != vk::kSuccess) { why = "Vulkan: pipeline layout"; return false; }

    for (FrameSlot& s : m_slots) {
        vk::CommandPoolCreateInfo cp; cp.flags = vk::kPoolTransient; cp.queueFamilyIndex = m_family;
        if (F.CreateCommandPool(m_dev, &cp, nullptr, &s.pool) != vk::kSuccess) { why = "Vulkan: command pool"; return false; }
    }

    // What empty bindings hold: a 1x1 zero texture, a nearest / clamp sampler, a zeroed uniform range; and the (0, 0, 0, 1)
    // attribute value.
    TextureDesc nd; nd.width = nd.height = 1; nd.debugName = "null texture";
    const std::uint32_t zero = 0;
    nd.initialData = &zero;
    if (!MakeTexture(nd, m_nullTex) || !CopyToTexture(m_nullTex, &zero)) { why = "Vulkan: the null texture"; return false; }
    Layout(m_nullTex, vk::kLayoutShaderReadOnly);
    FlushBarriers();
    vk::SamplerCreateInfo sci; sci.magFilter = sci.minFilter = vk::kFilterNearest;
    if (F.CreateSampler(m_dev, &sci, nullptr, &m_defaultSampler) != vk::kSuccess) { why = "Vulkan: default sampler"; return false; }
    const float defAttr[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const unsigned char zeros[256] = {};
    if (!MakeBuffer(sizeof(defAttr), vk::kBufVertex | vk::kBufTransferDst, vk::kMemDeviceLocal, 0, m_defaultAttr, m_defaultAttrMem) ||
        !MakeBuffer(sizeof(zeros), vk::kBufUniform | vk::kBufTransferDst, vk::kMemDeviceLocal, 0, m_nullUbo, m_nullUboMem)) {
        why = "Vulkan: default buffers"; return false;
    }
    VBuf tmp; tmp.buf = m_defaultAttr; tmp.size = sizeof(defAttr);
    VBuf tmp2; tmp2.buf = m_nullUbo; tmp2.size = sizeof(zeros);
    if (!CopyToBuffer(tmp, 0, defAttr, sizeof(defAttr)) || !CopyToBuffer(tmp2, 0, zeros, sizeof(zeros))) { why = "Vulkan: default buffer upload"; return false; }
    return true;
}

VulkanDevice::~VulkanDevice() {
    if (m_dev) {
        Flush();
        F.DeviceWaitIdle(m_dev);
        Poll();
        ReleaseAllDeferred();
        for (auto& kv : m_textures) FreeTexture(kv.second);
        for (auto& kv : m_buffers) Bury(GK::Buffer, kv.second.buf, kv.second.mem);
        for (auto& kv : m_samplers) Bury(GK::Sampler, kv.second);
        for (auto& kv : m_shaders) { Bury(GK::Module, kv.second.vs); Bury(GK::Module, kv.second.fs); }
        for (auto& kv : m_pipelines) Bury(GK::Pipeline, kv.second);
        for (Fb& f : m_fbs) Bury(GK::Framebuffer, f.fb);
        m_textures.clear(); m_buffers.clear(); m_samplers.clear(); m_shaders.clear(); m_pipelines.clear(); m_fbs.clear();
        FreeTexture(m_nullTex);
        Bury(GK::Sampler, m_defaultSampler);
        Bury(GK::Buffer, m_defaultAttr, m_defaultAttrMem); Bury(GK::Buffer, m_nullUbo, m_nullUboMem); Bury(GK::Buffer, m_readback, m_readbackMem);
        for (Grave& g : m_grave) DestroyNow(g);   // the device is idle (waited above)
        m_grave.clear();
        for (FrameSlot& s : m_slots) {
            for (UploadPage& p : s.pages) { F.DestroyBuffer(m_dev, p.buf, nullptr); m_mem.Free(p.mem); }
            for (vk::DescriptorPool dp : s.dpools) F.DestroyDescriptorPool(m_dev, dp, nullptr);
            if (s.pool) F.DestroyCommandPool(m_dev, s.pool, nullptr);
        }
        for (InFlight& f : m_inflight) F.DestroyFence(m_dev, f.fence, nullptr);
        for (vk::Fence f : m_freeFences) F.DestroyFence(m_dev, f, nullptr);
        for (auto& kv : m_passes) F.DestroyRenderPass(m_dev, kv.second, nullptr);
        if (m_pipeLayout) F.DestroyPipelineLayout(m_dev, m_pipeLayout, nullptr);
        if (m_setLayout) F.DestroyDescriptorSetLayout(m_dev, m_setLayout, nullptr);
        m_mem.Destroy();
        F.DestroyDevice(m_dev, nullptr);
    }
    if (m_instance && F.DestroyInstance) F.DestroyInstance(m_instance, nullptr);
}

// ---- Submission ---------------------------------------------------------------------------------------------------------

bool VulkanDevice::Open() {
    if (m_open) return true;
    FrameSlot& s = Cur();
    if (s.cbUsed == s.cbs.size()) {
        vk::CommandBufferAllocateInfo ai; ai.commandPool = s.pool; ai.commandBufferCount = 1;
        vk::CommandBuffer cb = nullptr;
        if (F.AllocateCommandBuffers(m_dev, &ai, &cb) != vk::kSuccess || !cb) { SetError("Vulkan: command buffer allocation failed"); return false; }
        s.cbs.push_back(cb);
    }
    m_cb = s.cbs[s.cbUsed++];
    vk::CommandBufferBeginInfo bi; bi.flags = vk::kUsageOneTimeSubmit;
    if (F.BeginCommandBuffer(m_cb, &bi) != vk::kSuccess) { SetError("Vulkan: vkBeginCommandBuffer failed"); return false; }
    m_open = true;
    return true;
}

void VulkanDevice::Flush() {
    if (!m_open) return;
    FlushBarriers();
    F.EndCommandBuffer(m_cb);
    vk::Fence fence = 0;
    if (!m_freeFences.empty()) { fence = m_freeFences.back(); m_freeFences.pop_back(); }
    else { vk::FenceCreateInfo fi; F.CreateFence(m_dev, &fi, nullptr, &fence); }
    vk::SubmitInfo si; si.commandBufferCount = 1; si.pCommandBuffers = &m_cb;
    if (F.QueueSubmit(m_queue, 1, &si, fence) != vk::kSuccess) Log::Error("[rhi vulkan] vkQueueSubmit failed (device lost?)");
    ++m_submitted;
    m_inflight.push_back(InFlight{m_submitted, fence});
    Cur().serial = m_submitted;
    m_open = false; m_cb = nullptr;
}

// Submissions whose fences have signalled, oldest first (each fence is checked; a later one may finish first).
void VulkanDevice::Poll() {
    std::size_t keep = 0;
    for (std::size_t i = 0; i < m_inflight.size(); ++i) {
        if (F.GetFenceStatus(m_dev, m_inflight[i].fence) == vk::kSuccess) {
            F.ResetFences(m_dev, 1, &m_inflight[i].fence);
            m_freeFences.push_back(m_inflight[i].fence);
        } else m_inflight[keep++] = m_inflight[i];
    }
    m_inflight.resize(keep);
    m_completed = m_inflight.empty() ? m_submitted : m_inflight.front().serial - 1;
}

void VulkanDevice::WaitSerial(std::uint64_t serial, bool frameSlot) {
    Poll();
    if (m_completed >= serial) return;
    ++m_stats.cpuWaits;
    if (frameSlot) ++m_stats.frameWaits;
    std::vector<vk::Fence> wait;
    for (const InFlight& f : m_inflight) if (f.serial <= serial) wait.push_back(f.fence);
    if (!wait.empty()) F.WaitForFences(m_dev, (std::uint32_t)wait.size(), wait.data(), 1u, ~0ull);
    Poll();
}

void VulkanDevice::DestroyNow(Grave& g) {
    switch (g.kind) {
        case GK::Buffer: if (g.h) F.DestroyBuffer(m_dev, g.h, nullptr); break;
        case GK::Image: if (g.h) F.DestroyImage(m_dev, g.h, nullptr); break;
        case GK::View: if (g.h) F.DestroyImageView(m_dev, g.h, nullptr); break;
        case GK::Framebuffer: if (g.h) F.DestroyFramebuffer(m_dev, g.h, nullptr); break;
        case GK::Pipeline: if (g.h) F.DestroyPipeline(m_dev, g.h, nullptr); break;
        case GK::Module: if (g.h) F.DestroyShaderModule(m_dev, g.h, nullptr); break;
        case GK::Sampler: if (g.h) F.DestroySampler(m_dev, g.h, nullptr); break;
    }
    m_mem.Free(g.mem);   // after the object that was bound to it
}

void VulkanDevice::CollectGrave() {
    Poll();
    std::size_t keep = 0;
    for (std::size_t i = 0; i < m_grave.size(); ++i) {
        if (m_grave[i].serial <= m_completed) DestroyNow(m_grave[i]);
        else m_grave[keep++] = m_grave[i];
    }
    m_grave.resize(keep);
}

// End of the device's frame: send it, take the next slot (waiting only when that slot's work is not done), reset it.
void VulkanDevice::FrameEnding() {
    Flush();
    m_slot = (m_slot + 1) % kFrames;
    ++m_deviceFrame;
    FrameSlot& s = Cur();
    WaitSerial(s.serial, true);
    F.ResetCommandPool(m_dev, s.pool, 0);
    s.cbUsed = 0;
    s.page = 0; s.used = 0;
    for (vk::DescriptorPool dp : s.dpools) F.ResetDescriptorPool(m_dev, dp, 0);
    s.dpool = 0;
    CollectGrave();
}

// ---- Memory and uploads -------------------------------------------------------------------------------------------------

bool VulkanDevice::MakeBuffer(vk::DeviceSize size, vk::Flags usage, vk::Flags want, vk::Flags prefer, vk::Buffer& buf, MemAlloc& mem) {
    vk::BufferCreateInfo bi; bi.size = size; bi.usage = usage;
    if (F.CreateBuffer(m_dev, &bi, nullptr, &buf) != vk::kSuccess || !buf) { buf = 0; return false; }
    vk::MemoryRequirements req{};
    F.GetBufferMemoryRequirements(m_dev, buf, &req);
    if (!m_mem.Alloc(req, want, prefer, true, mem) || F.BindBufferMemory(m_dev, buf, mem.mem, mem.offset) != vk::kSuccess) {
        F.DestroyBuffer(m_dev, buf, nullptr); buf = 0; m_mem.Free(mem); return false;
    }
    return true;
}

bool VulkanDevice::Upload(vk::DeviceSize bytes, vk::DeviceSize align, UploadAlloc& out) {
    const vk::Flags usage = vk::kBufTransferSrc | vk::kBufVertex | vk::kBufIndex | vk::kBufUniform;
    const vk::Flags host = vk::kMemHostVisible | vk::kMemHostCoherent;
    if (bytes > kDedicatedUpload) {   // its own staging buffer, destroyed once this frame's work is done
        vk::Buffer b = 0; MemAlloc m;
        if (!MakeBuffer(bytes, usage, host, 0, b, m) || !m.cpu) return false;
        out.buf = b; out.cpu = m.cpu; out.offset = 0;
        if (!Open()) { F.DestroyBuffer(m_dev, b, nullptr); m_mem.Free(m); return false; }
        Bury(GK::Buffer, b, m);
        return true;
    }
    FrameSlot& s = Cur();
    for (;;) {
        if (s.page < s.pages.size()) {
            UploadPage& pg = s.pages[s.page];
            const vk::DeviceSize at = (s.used + align - 1) / align * align;
            if (at + bytes <= pg.size) {
                out.buf = pg.buf; out.cpu = pg.mem.cpu + at; out.offset = at;
                s.used = at + bytes;
                return true;
            }
            ++s.page; s.used = 0;
            continue;
        }
        UploadPage pg; pg.size = kUploadPage;
        if (!MakeBuffer(pg.size, usage, host, 0, pg.buf, pg.mem) || !pg.mem.cpu) return false;
        s.pages.push_back(pg);
    }
}

bool VulkanDevice::WriteDynamic(VBuf& b) {
    UploadAlloc up;
    if (!Upload(b.size, 16, up)) { SetError("Vulkan: upload memory could not be made"); return false; }
    std::memcpy(up.cpu, b.shadow.data(), b.size);
    b.ringBuf = up.buf; b.ringOff = up.offset; b.ringFrame = m_deviceFrame;
    return true;
}

// Before a copy into a buffer or image that draws may still read: those reads finish first (write after read).
void VulkanDevice::BeforeTransferWrite() {
    if (!m_readsSinceTransfer) return;
    FlushBarriers();
    F.CmdPipelineBarrier(m_cb, vk::kPipeVertexInput | vk::kPipeVertexShader | vk::kPipeFragmentShader, vk::kPipeTransfer, 0, 0, nullptr, 0, nullptr, 0, nullptr);
    m_readsSinceTransfer = false;
}

bool VulkanDevice::CopyToBuffer(VBuf& b, std::size_t offset, const void* data, std::size_t bytes) {
    UploadAlloc up;
    if (!Open() || !Upload(bytes, 4, up)) { SetError("Vulkan: upload memory could not be made"); return false; }
    std::memcpy(up.cpu, data, bytes);
    BeforeTransferWrite();
    vk::BufferCopy c{up.offset, offset, bytes};
    F.CmdCopyBuffer(m_cb, up.buf, b.buf, 1, &c);
    m_transferPending = true;
    return true;
}

bool VulkanDevice::CopyToTexture(VTex& t, const void* pixels) {
    std::vector<unsigned char> px; table::ToGpu(t.fmt, pixels, t.w, t.h, px);
    UploadAlloc up;
    if (!Open() || !Upload(px.size(), 16, up)) { SetError("Vulkan: upload memory could not be made"); return false; }
    std::memcpy(up.cpu, px.data(), px.size());
    BeforeTransferWrite();
    Layout(t, vk::kLayoutTransferDst);
    FlushBarriers();
    vk::BufferImageCopy c; std::memset(&c, 0, sizeof(c));
    c.bufferOffset = up.offset;   // rows tightly packed (row length 0)
    c.imageSubresource.aspectMask = vk::kAspectColor; c.imageSubresource.layerCount = 1;
    c.imageExtent.width = (std::uint32_t)t.w; c.imageExtent.height = (std::uint32_t)t.h; c.imageExtent.depth = 1;
    F.CmdCopyBufferToImage(m_cb, up.buf, t.img, vk::kLayoutTransferDst, 1, &c);
    CountUpload(px.size());
    return true;
}

// ---- Layouts ------------------------------------------------------------------------------------------------------------

// Records the barrier that moves `t` to `want` (batched until FlushBarriers). An attachment gets a barrier even when its
// layout stays, so a pass that draws into it again waits for the last pass's writes.
void VulkanDevice::Layout(VTex& t, vk::ImageLayout want, bool attachment) {
    if (!t.img || (t.layout == want && !attachment)) return;
    for (const vk::ImageMemoryBarrier& o : m_imgBarriers)   // barriers in one call are unordered: a second change of one image waits
        if (o.image == t.img) { FlushBarriers(); break; }
    vk::ImageMemoryBarrier b;
    vk::Flags srcStage = 0, dstStage = 0;
    LayoutUse(t.layout, srcStage, b.srcAccessMask);
    LayoutUse(want, dstStage, b.dstAccessMask);
    b.oldLayout = t.layout; b.newLayout = want; b.image = t.img;
    b.subresourceRange.aspectMask = t.aspect;
    m_imgBarriers.push_back(b);
    m_barSrc |= srcStage; m_barDst |= dstStage;
    t.layout = want;
}

void VulkanDevice::FlushBarriers() {
    if (m_imgBarriers.empty() || !m_open) return;
    F.CmdPipelineBarrier(m_cb, m_barSrc, m_barDst, 0, 0, nullptr, 0, nullptr, (std::uint32_t)m_imgBarriers.size(), m_imgBarriers.data());
    m_imgBarriers.clear(); m_barSrc = m_barDst = 0;
}

// ---- Resources ----------------------------------------------------------------------------------------------------------

BufferHandle VulkanDevice::CreateBuffer(const BufferDesc& d) {
    if (d.size == 0 || d.size > 0x7fffffffu) { SetError("CreateBuffer: bad size"); return {}; }
    VBuf b;
    const BufferHandle h{NextId()};
    if (table::InitBufferRecord(b, d)) { m_buffers[h.id] = std::move(b); return h; }   // dynamic: lives in the ring
    const vk::Flags usage = vk::kBufTransferDst | (d.usage == BufferUsage::Index ? vk::kBufIndex : vk::kBufVertex);
    if (!MakeBuffer(d.size, usage, vk::kMemDeviceLocal, 0, b.buf, b.mem)) { SetError("CreateBuffer: no device memory"); return {}; }
    VBuf& in = m_buffers[h.id] = std::move(b);
    if (d.initialData && !CopyToBuffer(in, 0, d.initialData, d.size)) { Bury(GK::Buffer, in.buf, in.mem); m_buffers.erase(h.id); return {}; }
    return h;
}

bool VulkanDevice::MakeTexture(const TextureDesc& d, VTex& t) {
    t.w = d.width; t.h = d.height; t.fmt = d.format; t.rt = d.renderTarget; t.sampled = d.sampled;
    const bool depth = IsDepth(d.format);
    t.vkfmt = depth ? m_depthFormat : ColorFormat(d.format);
    t.aspect = depth ? m_depthAspect : vk::kAspectColor;
    vk::ImageCreateInfo ii;
    ii.format = t.vkfmt; ii.extent.width = (std::uint32_t)d.width; ii.extent.height = (std::uint32_t)d.height;
    ii.usage = vk::kImgTransferSrc | vk::kImgTransferDst;
    if (d.sampled || depth == false) ii.usage |= vk::kImgSampled;   // colour textures can always be sampled (the null slot reads them)
    if (depth) ii.usage |= vk::kImgDepthStencilAttachment;
    else if (d.renderTarget) ii.usage |= vk::kImgColorAttachment;
    if (F.CreateImage(m_dev, &ii, nullptr, &t.img) != vk::kSuccess || !t.img) { t.img = 0; return false; }
    vk::MemoryRequirements req{};
    F.GetImageMemoryRequirements(m_dev, t.img, &req);
    if (!m_mem.Alloc(req, vk::kMemDeviceLocal, 0, false, t.mem) || F.BindImageMemory(m_dev, t.img, t.mem.mem, t.mem.offset) != vk::kSuccess) {
        F.DestroyImage(m_dev, t.img, nullptr); t.img = 0; m_mem.Free(t.mem); return false;
    }
    vk::ImageViewCreateInfo vi; vi.image = t.img; vi.format = t.vkfmt; vi.subresourceRange.aspectMask = t.aspect;
    if (F.CreateImageView(m_dev, &vi, nullptr, &t.view) != vk::kSuccess) { FreeTexture(t); return false; }
    t.sampleView = t.view;
    if (depth && d.sampled && t.aspect != vk::kAspectDepth) {   // a sampled view reads one aspect
        vi.subresourceRange.aspectMask = vk::kAspectDepth;
        if (F.CreateImageView(m_dev, &vi, nullptr, &t.sampleView) != vk::kSuccess) { FreeTexture(t); return false; }
    }
    t.layout = vk::kLayoutUndefined;
    return true;
}

void VulkanDevice::FreeTexture(VTex& t) {
    for (std::size_t i = 0; i < m_fbs.size();) {   // framebuffers made with it
        if (t.id && (m_fbs[i].color == t.id || m_fbs[i].depth == t.id)) { Bury(GK::Framebuffer, m_fbs[i].fb); m_fbs.erase(m_fbs.begin() + (std::ptrdiff_t)i); }
        else ++i;
    }
    if (t.sampleView != t.view) Bury(GK::View, t.sampleView);
    Bury(GK::View, t.view);
    Bury(GK::Image, t.img, t.mem);
    t.img = 0; t.view = t.sampleView = 0; t.mem = MemAlloc{};
}

TextureHandle VulkanDevice::CreateTexture(const TextureDesc& d) {
    if (const char* bad = table::CheckTextureDesc(d, m_caps.maxTextureSize)) { SetError(bad); return {}; }
    VTex t;
    const TextureHandle h{NextId()};
    t.id = h.id;
    if (!MakeTexture(d, t)) { SetError("CreateTexture: the device refused the image or its memory"); return {}; }
    VTex& in = m_textures[h.id] = t;
    if (d.initialData && !CopyToTexture(in, d.initialData)) { FreeTexture(in); m_textures.erase(h.id); return {}; }
    return h;
}

SamplerHandle VulkanDevice::CreateSampler(const SamplerDesc& d) {
    vk::SamplerCreateInfo si;
    si.magFilter = d.magFilter == Filter::Linear ? vk::kFilterLinear : vk::kFilterNearest;
    si.minFilter = d.minFilter == Filter::Linear ? vk::kFilterLinear : vk::kFilterNearest;
    si.addressModeU = d.wrapU == Wrap::Repeat ? vk::kAddressRepeat : vk::kAddressClampToEdge;
    si.addressModeV = d.wrapV == Wrap::Repeat ? vk::kAddressRepeat : vk::kAddressClampToEdge;
    vk::Sampler s = 0;
    if (F.CreateSampler(m_dev, &si, nullptr, &s) != vk::kSuccess) { SetError("CreateSampler: vkCreateSampler failed"); return {}; }
    const SamplerHandle h{NextId()};
    m_samplers[h.id] = s;
    return h;
}

ShaderHandle VulkanDevice::CreateShader(const ShaderDesc& d) {
    std::string err = ValidateShaderDesc(d);
    if (!err.empty()) { SetError("CreateShader: " + err); return {}; }
    const std::string who = std::string("CreateShader '") + d.debugName + "': ";
    if (d.spirvVertex.empty() || d.spirvFragment.empty()) { SetError(who + "no SPIR-V for the Vulkan backend"); return {}; }
    err = ValidateSpirvDesc(d);
    if (!err.empty()) { SetError(who + err); return {}; }
    VShader s;
    s.cbBytes = (d.uniformBytes + 15u) & ~15u;
    spirv::ModuleInfo mi;
    spirv::Validate(d.spirvVertex, &mi);
    s.inputs = mi.inputLocations;
    vk::ShaderModuleCreateInfo ci;
    ci.codeSize = d.spirvVertex.size() * 4; ci.pCode = d.spirvVertex.data();
    if (F.CreateShaderModule(m_dev, &ci, nullptr, &s.vs) != vk::kSuccess) { SetError(who + "the device refused the vertex module"); return {}; }
    ci.codeSize = d.spirvFragment.size() * 4; ci.pCode = d.spirvFragment.data();
    if (F.CreateShaderModule(m_dev, &ci, nullptr, &s.fs) != vk::kSuccess) {
        F.DestroyShaderModule(m_dev, s.vs, nullptr);
        SetError(who + "the device refused the fragment module"); return {};
    }
    const ShaderHandle h{NextId()};
    m_shaders[h.id] = std::move(s);
    return h;
}

vk::RenderPass VulkanDevice::Pass(vk::Format color, vk::Format depth, LoadOp colorLoad, LoadOp depthLoad) {
    auto op = [](LoadOp l) { return l == LoadOp::Clear ? vk::kLoadClear : l == LoadOp::DontCare ? vk::kLoadDontCare : vk::kLoadLoad; };
    const std::uint64_t key = (std::uint64_t)color | ((std::uint64_t)depth << 16) | ((std::uint64_t)op(colorLoad) << 32) | ((std::uint64_t)op(depthLoad) << 40);
    auto it = m_passes.find(key);
    if (it != m_passes.end()) return it->second;
    vk::AttachmentDescription at[2];
    vk::AttachmentReference cref{0, vk::kLayoutColorAttachment}, dref{color ? 1u : 0u, vk::kLayoutDepthStencilAttachment};
    std::uint32_t n = 0;
    if (color) {
        at[n].format = color; at[n].loadOp = op(colorLoad); at[n].storeOp = vk::kStoreStore;
        at[n].initialLayout = at[n].finalLayout = vk::kLayoutColorAttachment; ++n;
    }
    if (depth) {
        at[n].format = depth; at[n].loadOp = op(depthLoad); at[n].storeOp = vk::kStoreStore;
        at[n].stencilLoadOp = vk::kLoadDontCare; at[n].stencilStoreOp = vk::kStoreDontCare;
        at[n].initialLayout = at[n].finalLayout = vk::kLayoutDepthStencilAttachment; ++n;
    }
    vk::SubpassDescription sp;
    sp.colorAttachmentCount = color ? 1u : 0u; sp.pColorAttachments = color ? &cref : nullptr;
    sp.pDepthStencilAttachment = depth ? &dref : nullptr;
    vk::RenderPassCreateInfo ci; ci.attachmentCount = n; ci.pAttachments = at; ci.subpassCount = 1; ci.pSubpasses = &sp;
    vk::RenderPass rp = 0;
    if (F.CreateRenderPass(m_dev, &ci, nullptr, &rp) != vk::kSuccess) return 0;
    m_passes[key] = rp;
    return rp;
}

vk::Framebuffer VulkanDevice::Framebuffer(VTex* ct, VTex* dt, vk::RenderPass rp) {
    const std::uint32_t c = ct ? ct->id : 0, d = dt ? dt->id : 0;
    for (const Fb& f : m_fbs) if (f.color == c && f.depth == d) return f.fb;
    vk::ImageView views[2]; std::uint32_t n = 0;
    if (ct) views[n++] = ct->view;
    if (dt) views[n++] = dt->view;
    const VTex& any = ct ? *ct : *dt;
    vk::FramebufferCreateInfo fi; fi.renderPass = rp; fi.attachmentCount = n; fi.pAttachments = views;
    fi.width = (std::uint32_t)any.w; fi.height = (std::uint32_t)any.h;
    vk::Framebuffer fb = 0;
    if (F.CreateFramebuffer(m_dev, &fi, nullptr, &fb) != vk::kSuccess) return 0;
    m_fbs.push_back(Fb{c, d, fb});
    return fb;
}

std::string VulkanDevice::PipelineKey(const PipelineDesc& d, vk::Format color, vk::Format depth) const {
    // The shader id first (a shader's pipelines go with it), then every field that changes the pipeline.
    std::string k;
    auto put = [&k](const void* p, std::size_t n) { k.append(static_cast<const char*>(p), n); };
    put(&d.shader.id, 4);
    const std::uint32_t streams = (std::uint32_t)d.layout.StreamCount();
    put(&streams, 4);
    for (int s = 0; s < d.layout.StreamCount(); ++s) { const VertexStream vs = d.layout.Stream(s); put(&vs.stride, 4); put(&vs.rate, 1); }
    for (const VertexAttribute& a : d.layout.attributes) { put(&a.location, 4); put(&a.format, 1); put(&a.offset, 4); put(&a.stream, 1); }
    const std::uint8_t fixed[] = {(std::uint8_t)d.topology, (std::uint8_t)d.cull, (std::uint8_t)d.blend.enable, (std::uint8_t)d.blend.srcColor,
                                  (std::uint8_t)d.blend.dstColor, (std::uint8_t)d.blend.srcAlpha, (std::uint8_t)d.blend.dstAlpha, d.blend.writeMask,
                                  (std::uint8_t)d.depth.test, (std::uint8_t)d.depth.write, (std::uint8_t)d.depth.compare};
    put(fixed, sizeof fixed);
    put(&color, 4); put(&depth, 4);
    return k;
}

vk::Pipeline VulkanDevice::PipelineFor(const PipelineDesc& d, const VShader& sh, vk::Format color, vk::Format depth) {
    const std::string key = PipelineKey(d, color, depth);
    auto it = m_pipelines.find(key);
    if (it != m_pipelines.end()) return it->second;
    const vk::RenderPass rp = Pass(color, depth, LoadOp::Load, LoadOp::Load);
    if (!rp) return 0;
    const VertexLayout& L = d.layout;
    std::vector<vk::VertexInputBindingDescription> binds;
    std::vector<vk::VertexInputAttributeDescription> attrs;
    for (int s = 0; s < L.StreamCount() && s < kMaxVertexStreams; ++s) {
        if (table::StreamElementEnd(L, s) == 0) continue;
        const VertexStream vs = L.Stream(s);
        binds.push_back({(std::uint32_t)s, vs.stride, vs.rate == InputRate::PerInstance ? vk::kInputRateInstance : vk::kInputRateVertex});
    }
    for (const VertexAttribute& a : L.attributes) attrs.push_back({(std::uint32_t)a.location, a.stream, VertexFormatVk(a.format), a.offset});
    bool needDefault = false;
    for (int loc : sh.inputs) {   // inputs the layout does not give read (0, 0, 0, 1)
        bool given = false;
        for (const VertexAttribute& a : L.attributes) if (a.location == loc) given = true;
        if (!given) { attrs.push_back({(std::uint32_t)loc, kDefaultBinding, vk::kFormatR32G32B32A32Sfloat, 0}); needDefault = true; }
    }
    if (needDefault) binds.push_back({kDefaultBinding, 0, vk::kInputRateVertex});
    vk::PipelineShaderStageCreateInfo st[2];
    st[0].stage = vk::kStageVertex; st[0].module = sh.vs;
    st[1].stage = vk::kStageFragment; st[1].module = sh.fs;
    vk::PipelineVertexInputStateCreateInfo vi;
    vi.vertexBindingDescriptionCount = (std::uint32_t)binds.size(); vi.pVertexBindingDescriptions = binds.empty() ? nullptr : binds.data();
    vi.vertexAttributeDescriptionCount = (std::uint32_t)attrs.size(); vi.pVertexAttributeDescriptions = attrs.empty() ? nullptr : attrs.data();
    vk::PipelineInputAssemblyStateCreateInfo ia;
    vk::PipelineViewportStateCreateInfo vp;   // viewport and scissor are dynamic (counts 1)
    vk::PipelineRasterizationStateCreateInfo rs;
    rs.cullMode = d.cull == CullMode::None ? vk::kCullNone : d.cull == CullMode::Back ? vk::kCullBack : vk::kCullFront;
    rs.frontFace = vk::kFrontClockwise;   // the RHI's counter-clockwise (OpenGL's area sign); see the top of this file
    vk::PipelineMultisampleStateCreateInfo ms;
    vk::PipelineDepthStencilStateCreateInfo ds;
    ds.depthTestEnable = d.depth.test ? 1u : 0u;
    ds.depthWriteEnable = d.depth.test && d.depth.write ? 1u : 0u;
    ds.depthCompareOp = (std::uint32_t)d.depth.compare;   // the same order as Vulkan's VkCompareOp
    vk::PipelineColorBlendAttachmentState ba;
    ba.blendEnable = d.blend.enable ? 1u : 0u;
    ba.srcColorBlendFactor = (std::uint32_t)d.blend.srcColor; ba.dstColorBlendFactor = (std::uint32_t)d.blend.dstColor;   // the same order as VkBlendFactor
    ba.srcAlphaBlendFactor = (std::uint32_t)d.blend.srcAlpha; ba.dstAlphaBlendFactor = (std::uint32_t)d.blend.dstAlpha;
    ba.colorWriteMask = d.blend.writeMask & 0xFu;   // the same bits: r 1, g 2, b 4, a 8
    vk::PipelineColorBlendStateCreateInfo cb; cb.attachmentCount = color ? 1u : 0u; cb.pAttachments = color ? &ba : nullptr;
    const std::uint32_t dyn[2] = {vk::kDynamicViewport, vk::kDynamicScissor};
    vk::PipelineDynamicStateCreateInfo dy; dy.dynamicStateCount = 2; dy.pDynamicStates = dyn;
    vk::GraphicsPipelineCreateInfo gi;
    gi.stageCount = 2; gi.pStages = st; gi.pVertexInputState = &vi; gi.pInputAssemblyState = &ia; gi.pViewportState = &vp;
    gi.pRasterizationState = &rs; gi.pMultisampleState = &ms; gi.pDepthStencilState = depth ? &ds : nullptr;
    gi.pColorBlendState = &cb; gi.pDynamicState = &dy; gi.layout = m_pipeLayout; gi.renderPass = rp;
    vk::Pipeline p = 0;
    if (F.CreateGraphicsPipelines(m_dev, 0, 1, &gi, nullptr, &p) != vk::kSuccess || !p) return 0;
    m_pipelines[key] = p;
    return p;
}

PipelineHandle VulkanDevice::CreatePipeline(const PipelineDesc& d) {
    auto sh = m_shaders.find(d.shader.id);
    if (!CheckPipeline(d, sh != m_shaders.end())) return {};
    // Made now for the usual target (RGBA8, with a depth buffer when the pipeline uses depth), so a description the device
    // refuses fails here, as on the Direct3D devices. Other targets: at first use.
    const vk::Format depth = d.depth.test || d.depth.write ? m_depthFormat : 0;
    if (!PipelineFor(d, sh->second, vk::kFormatR8G8B8A8Unorm, depth)) {
        SetError(std::string("CreatePipeline '") + d.debugName + "': the device refused the pipeline");
        return {};
    }
    PipelineHandle h{NextId()}; m_pipes[h.id] = VPipe{d}; return h;
}

SwapChainHandle VulkanDevice::CreateSwapChain(int width, int height) {
    return table::MakeSwapChain(m_swap, m_textures, width, height, NextId(), [this](const TextureDesc& td) { return CreateTexture(td); });
}

bool VulkanDevice::ResizeSwapChain(SwapChainHandle s, int width, int height) {
    auto it = m_swap.find(s.id);
    const std::uint32_t backId = it == m_swap.end() ? 0 : it->second;
    const bool ok = table::ResizeBackBuffer(m_swap, m_textures, s.id, width, height,
                                            [this](const TextureDesc& td) { return CreateTexture(td); }, [this](VTex& t) { FreeTexture(t); });
    if (ok && backId) m_textures[backId].id = backId;   // the new image keeps the back buffer's handle (its framebuffers went with the old)
    return ok;
}

bool VulkanDevice::UpdateBuffer(BufferHandle h, std::size_t offset, const void* data, std::size_t bytes) {
    const char* e = table::UpdateRingBuffer(m_buffers, h.id, offset, data, bytes, [this](VBuf& b) { return WriteDynamic(b); },
        [this](VBuf& b, std::size_t o, const void* p, std::size_t n) { return CopyToBuffer(b, o, p, n); },
        [this](std::size_t n) { CountUpload(n); });
    if (e && *e) SetError(e);
    return !e;
}

bool VulkanDevice::UpdateBufferDiscard(BufferHandle h, const void* data, std::size_t bytes) {
    bool notDynamic = false;
    const char* e = table::DiscardRingBuffer(m_buffers, h.id, data, bytes, notDynamic, [this](VBuf& b) -> unsigned char* {
        UploadAlloc up;   // a fresh range of this frame's ring
        if (!Upload(b.size, 16, up)) return nullptr;
        b.ringBuf = up.buf; b.ringOff = up.offset; b.ringFrame = m_deviceFrame;
        return up.cpu;
    }, [this](std::size_t n) { CountUpload(n); });
    if (notDynamic) return UpdateBuffer(h, 0, data, bytes);
    if (e && *e) SetError(e);
    return !e;
}

bool VulkanDevice::UpdateTexture(TextureHandle h, const void* pixels) {
    auto it = m_textures.find(h.id);
    if (it == m_textures.end() || !pixels || IsDepth(it->second.fmt) || !it->second.img) { SetError("UpdateTexture: bad texture"); return false; }
    return CopyToTexture(it->second, pixels);
}

bool VulkanDevice::ReadTexture(TextureHandle h, std::vector<std::uint8_t>& out) {
    auto it = m_textures.find(h.id);
    if (it == m_textures.end() || IsDepth(it->second.fmt) || !it->second.img) { SetError("ReadTexture: bad texture (depth cannot be read back on Vulkan yet)"); return false; }
    VTex& t = it->second;
    const vk::DeviceSize bpp = (vk::DeviceSize)table::GpuBytesPerPixel(t.fmt);
    const vk::DeviceSize total = bpp * (vk::DeviceSize)t.w * (vk::DeviceSize)t.h;
    if (m_readbackSize < total) {
        if (m_readback) {   // the old buffer may still be the target of an earlier read-back's copy
            Flush(); WaitSerial(m_submitted, false);
            F.DestroyBuffer(m_dev, m_readback, nullptr); m_mem.Free(m_readbackMem); m_readback = 0; m_readbackSize = 0;
        }
        if (!MakeBuffer(total, vk::kBufTransferDst, vk::kMemHostVisible | vk::kMemHostCoherent, vk::kMemHostCached, m_readback, m_readbackMem) || !m_readbackMem.cpu) {
            SetError("ReadTexture: read-back buffer failed"); return false;
        }
        m_readbackSize = total;
    }
    if (!Open()) return false;
    Layout(t, vk::kLayoutTransferSrc);
    FlushBarriers();
    vk::BufferImageCopy c; std::memset(&c, 0, sizeof(c));
    c.imageSubresource.aspectMask = vk::kAspectColor; c.imageSubresource.layerCount = 1;
    c.imageExtent.width = (std::uint32_t)t.w; c.imageExtent.height = (std::uint32_t)t.h; c.imageExtent.depth = 1;
    F.CmdCopyImageToBuffer(m_cb, t.img, vk::kLayoutTransferSrc, m_readback, 1, &c);
    // The copy's writes made visible to the host (a host read needs this barrier: transfer write -> host read).
    vk::BufferMemoryBarrier hb; hb.srcAccessMask = vk::kAccTransferWrite; hb.dstAccessMask = vk::kAccHostRead; hb.buffer = m_readback;
    F.CmdPipelineBarrier(m_cb, vk::kPipeTransfer, vk::kPipeHost, 0, 0, nullptr, 1, &hb, 0, nullptr);
    Flush();
    WaitSerial(m_submitted, false);   // the caller wants the pixels now: the one wait a read-back needs
    const int cpuBpp = BytesPerPixel(t.fmt);
    out.assign((std::size_t)t.w * t.h * cpuBpp, 0);
    for (int y = 0; y < t.h; ++y)
        table::FromGpuRow(t.fmt, m_readbackMem.cpu + (std::size_t)y * t.w * bpp, t.w, out.data() + (std::size_t)y * t.w * cpuBpp);
    CountReadback(out.size());
    return true;
}

void VulkanDevice::Release(Kind k, std::uint32_t id) {
    switch (k) {
        case Kind::Buffer: table::Erase(m_buffers, id, [this](VBuf& b) { Bury(GK::Buffer, b.buf, b.mem); b.buf = 0; }); break;
        case Kind::Texture: {
            auto it = m_textures.find(id);
            if (it == m_textures.end() || it->second.swapChain) break;   // a back buffer goes with its swap chain
            FreeTexture(it->second); m_textures.erase(it); break;
        }
        case Kind::Sampler: table::Erase(m_samplers, id, [this](vk::Sampler& s) { Bury(GK::Sampler, s); }); break;
        case Kind::Shader: {
            for (auto it = m_pipelines.begin(); it != m_pipelines.end();) {   // its pipelines (the key starts with the shader id)
                std::uint32_t sid = 0; std::memcpy(&sid, it->first.data(), sizeof(sid));
                if (sid == id) { Bury(GK::Pipeline, it->second); it = m_pipelines.erase(it); } else ++it;
            }
            table::Erase(m_shaders, id, [this](VShader& s) { Bury(GK::Module, s.vs); Bury(GK::Module, s.fs); });
            break;
        }
        case Kind::Pipeline: m_pipes.erase(id); break;   // its VkPipeline stays cached for pipelines with the same description
        case Kind::SwapChain: table::ReleaseSwapChain(m_swap, m_textures, id, [this](VTex& t) { FreeTexture(t); }); break;
    }
}

// ---- Submit -------------------------------------------------------------------------------------------------------------

vk::DescriptorSet VulkanDevice::NewSet() {
    FrameSlot& s = Cur();
    for (;;) {
        if (s.dpool >= s.dpools.size()) {
            const vk::DescriptorPoolSize sizes[2] = {{vk::kDescUniformBuffer, kSetsPerPool}, {vk::kDescCombinedImageSampler, kSetsPerPool * kMaxTextureSlots}};
            vk::DescriptorPoolCreateInfo pi; pi.maxSets = kSetsPerPool; pi.poolSizeCount = 2; pi.pPoolSizes = sizes;
            vk::DescriptorPool p = 0;
            if (F.CreateDescriptorPool(m_dev, &pi, nullptr, &p) != vk::kSuccess) return 0;
            s.dpools.push_back(p);
        }
        vk::DescriptorSetAllocateInfo ai; ai.descriptorPool = s.dpools[s.dpool]; ai.descriptorSetCount = 1; ai.pSetLayouts = &m_setLayout;
        vk::DescriptorSet set = 0;
        const vk::Result r = F.AllocateDescriptorSets(m_dev, &ai, &set);
        if (r == vk::kSuccess && set) return set;
        if (r != vk::kErrorOutOfPoolMemory && r != vk::kErrorFragmentedPool) return 0;
        ++s.dpool;   // this pool is full: the next one (made on demand)
    }
}

bool VulkanDevice::Submit(const CommandList& list) {
    if (!list.Error().empty()) { SetError("Submit: the list has an error: " + list.Error()); return false; }
    if (!Open()) return false;
    ++m_stats.submits;
    const std::vector<CommandList::Command>& cmds = list.Commands();
    table::SubmitBindings<VPipe, VShader, VBuf> bound;   // pipeline, buffers, uniforms, texture slots (BackendTables.hpp)
    vk::Format colorFmt = 0, depthFmt = 0;
    bool inPass = false, vbDirty = true, ibDirty = true, setDirty = true, defaultBound = false;
    bool ok = true;
    auto fail = [&](const std::string& e) { SetError("Submit: " + e); ok = false; };

    for (std::size_t ci = 0; ci < cmds.size() && ok; ++ci) {
        const CommandList::Command& cmd = cmds[ci];
        switch (cmd.op) {
            case CommandList::Op::Transition: {
                ++m_stats.transitions;
                auto it = m_textures.find(cmd.a);
                if (it != m_textures.end()) {
                    const vk::ImageLayout l = LayoutOf((ResourceState)cmd.b, IsDepth(it->second.fmt));
                    if (l != vk::kLayoutUndefined) Layout(it->second, l);
                }
                break;
            }
            case CommandList::Op::BeginPass: {
                const RenderPassDesc& p = list.Pass(cmd.a);
                VTex* ct = nullptr; VTex* dt = nullptr;
                if (!table::FindAttachments(m_textures, p, ct, dt, [](const VTex& t) { return t.rt && !IsDepth(t.fmt) && t.view; },
                                            [](const VTex& t) { return IsDepth(t.fmt) && t.view; })) { fail("bad render pass attachment"); break; }
                if (!ct && !dt) { fail("a render pass without attachments"); break; }
                // Everything the pass will read, in its layout before the pass begins: its sampled textures, its attachments,
                // and the buffers uploads wrote.
                for (std::size_t k = ci + 1; k < cmds.size() && cmds[k].op != CommandList::Op::EndPass; ++k) {
                    if (cmds[k].op != CommandList::Op::Texture || !cmds[k].b) continue;
                    auto t = m_textures.find(cmds[k].b);
                    if (t != m_textures.end() && t->second.sampled) Layout(t->second, vk::kLayoutShaderReadOnly);
                }
                if (ct) Layout(*ct, vk::kLayoutColorAttachment, true);
                if (dt) Layout(*dt, vk::kLayoutDepthStencilAttachment, true);
                FlushBarriers();
                if (m_transferPending) {
                    vk::GlobalBarrier gb; gb.srcAccessMask = vk::kAccTransferWrite;
                    gb.dstAccessMask = vk::kAccVertexRead | vk::kAccIndexRead | vk::kAccUniformRead | vk::kAccShaderRead;
                    F.CmdPipelineBarrier(m_cb, vk::kPipeTransfer, vk::kPipeVertexInput | vk::kPipeVertexShader | vk::kPipeFragmentShader, 0, 1, &gb, 0, nullptr, 0, nullptr);
                    m_transferPending = false;
                }
                colorFmt = ct ? ct->vkfmt : 0; depthFmt = dt ? dt->vkfmt : 0;
                const vk::RenderPass rp = Pass(colorFmt, depthFmt, ct ? p.colorLoad : LoadOp::DontCare, dt ? p.depthLoad : LoadOp::DontCare);
                const vk::Framebuffer fb = rp ? Framebuffer(ct, dt, rp) : 0;
                if (!rp || !fb) { fail("the device refused the render pass or framebuffer"); break; }
                const VTex& any = ct ? *ct : *dt;
                vk::ClearValue clears[2]; std::memset(clears, 0, sizeof(clears));
                std::uint32_t nc = 0;
                if (ct) { for (int k = 0; k < 4; ++k) clears[nc].color.float32[k] = p.clearColor[k]; ++nc; }
                if (dt) { clears[nc].depthStencil.depth = p.clearDepth; ++nc; }
                vk::RenderPassBeginInfo bi; bi.renderPass = rp; bi.framebuffer = fb;
                bi.renderArea.extent.width = (std::uint32_t)any.w; bi.renderArea.extent.height = (std::uint32_t)any.h;
                bi.clearValueCount = nc; bi.pClearValues = clears;
                F.CmdBeginRenderPass(m_cb, &bi, vk::kContentsInline);
                inPass = true;
                const vk::Viewport v{0.0f, 0.0f, (float)any.w, (float)any.h, 0.0f, 1.0f};
                F.CmdSetViewport(m_cb, 0, 1, &v);
                const vk::Rect2D sc{{0, 0}, {(std::uint32_t)any.w, (std::uint32_t)any.h}};
                F.CmdSetScissor(m_cb, 0, 1, &sc);
                bound.PassBegins();
                vbDirty = ibDirty = setDirty = true; defaultBound = false;
                ++m_stats.passes;
                break;
            }
            case CommandList::Op::EndPass:
                if (inPass) F.CmdEndRenderPass(m_cb);
                inPass = false;
                break;
            case CommandList::Op::Viewport: {
                const vk::Viewport v{(float)cmd.a, (float)cmd.b, (float)cmd.c, (float)cmd.d, 0.0f, 1.0f};   // rows as stored: no flip
                F.CmdSetViewport(m_cb, 0, 1, &v);
                break;
            }
            case CommandList::Op::Pipeline: {
                if (const char* e = table::FindPipeline(m_pipes, m_shaders, cmd.a, bound.pipe, bound.shader)) { fail(e); break; }
                const vk::Pipeline p = PipelineFor(bound.pipe->desc, *bound.shader, colorFmt, depthFmt);
                if (!p) { fail("the device refused the pipeline for this pass's targets"); break; }
                F.CmdBindPipeline(m_cb, vk::kBindGraphics, p);
                vbDirty = setDirty = true; defaultBound = false;   // the uniform block's size may differ
                CountPipelineBind(cmd.a);
                break;
            }
            case CommandList::Op::VertexBuffer:   // dup-allow: the dispatch into the shared SubmitBindings (BackendTables.hpp), not logic of its own
            case CommandList::Op::IndexBuffer:
                if (const char* e = bound.SetBuffer(m_buffers, cmd)) { fail(e); break; }
                if (cmd.op == CommandList::Op::VertexBuffer) vbDirty = true; else ibDirty = true;
                break;
            case CommandList::Op::Texture:
                if (const char* e = bound.SetTexture(m_textures, m_samplers, cmd, [](const VTex& t) { return t.sampled; })) { fail(e); break; }
                setDirty = true;
                break;
            case CommandList::Op::Uniforms:
                bound.SetUniforms(list, cmd); setDirty = true; break;
            case CommandList::Op::Draw:
            case CommandList::Op::DrawIndexed: {
                table::DrawArgs da;
                if (const char* bad = bound.DrawOf(cmd, da)) { fail(bad); break; }
                const VertexLayout& L = bound.pipe->desc.layout;
                for (int st = 0; st < kMaxVertexStreams; ++st)   // a dynamic buffer's ring copy belongs to one frame
                    if (bound.vb[st] && bound.vb[st]->dynamic && bound.vb[st]->ringFrame != m_deviceFrame) vbDirty = true;
                if (da.indexed && bound.ib->dynamic && bound.ib->ringFrame != m_deviceFrame) ibDirty = true;
                if (vbDirty) {
                    for (int st = 0; st < L.StreamCount() && st < kMaxVertexStreams; ++st) {
                        if (!bound.vb[st] || table::StreamElementEnd(L, st) == 0) continue;
                        vk::Buffer buf = bound.vb[st]->buf; vk::DeviceSize off = 0;
                        if (bound.vb[st]->dynamic && !DynamicRange(*bound.vb[st], buf, off)) { fail("vertex buffer has no memory"); break; }
                        off += bound.vbOffset[st];
                        F.CmdBindVertexBuffers(m_cb, (std::uint32_t)st, 1, &buf, &off);
                    }
                    if (!ok) break;
                    if (!defaultBound) {   // the (0, 0, 0, 1) attribute's binding (only read when the pipeline needs it)
                        const vk::DeviceSize zero = 0;
                        F.CmdBindVertexBuffers(m_cb, kDefaultBinding, 1, &m_defaultAttr, &zero);
                        defaultBound = true;
                    }
                    vbDirty = false;
                }
                if (da.indexed && ibDirty) {
                    vk::Buffer buf = bound.ib->buf; vk::DeviceSize off = 0;
                    if (bound.ib->dynamic && !DynamicRange(*bound.ib, buf, off)) { fail("index buffer has no memory"); break; }
                    F.CmdBindIndexBuffer(m_cb, buf, off + bound.ibOffset, bound.ibType == IndexType::U16 ? vk::kIndexU16 : vk::kIndexU32);
                    ibDirty = false;
                }
                if (setDirty) {   // a descriptor set: the uniform block (a ring range) and the 8 texture slots
                    vk::DescriptorBufferInfo ubo{m_nullUbo, 0, 256};
                    if (bound.shader->cbBytes) {
                        UploadAlloc up;
                        if (!Upload(bound.shader->cbBytes, kUniformAlign, up)) { fail("upload memory for uniforms"); break; }
                        std::memset(up.cpu, 0, bound.shader->cbBytes);
                        if (bound.uniforms) std::memcpy(up.cpu, bound.uniforms, bound.uniformBytes < bound.shader->cbBytes ? bound.uniformBytes : bound.shader->cbBytes);
                        ubo = vk::DescriptorBufferInfo{up.buf, up.offset, bound.shader->cbBytes};
                    }
                    vk::DescriptorImageInfo img[kMaxTextureSlots];
                    for (int k = 0; k < kMaxTextureSlots; ++k) {
                        img[k] = vk::DescriptorImageInfo{m_defaultSampler, m_nullTex.view, vk::kLayoutShaderReadOnly};
                        if (!bound.slotTex[k]) continue;
                        auto it = m_textures.find(bound.slotTex[k]);
                        auto sm = m_samplers.find(bound.slotSampler[k]);
                        if (it == m_textures.end() || sm == m_samplers.end()) { fail("a bound texture or sampler was destroyed"); break; }
                        if (it->second.layout != vk::kLayoutShaderReadOnly) { fail("a texture is sampled in a pass that draws into it"); break; }
                        img[k] = vk::DescriptorImageInfo{sm->second, it->second.sampleView, vk::kLayoutShaderReadOnly};
                    }
                    if (!ok) break;
                    const vk::DescriptorSet set = NewSet();
                    if (!set) { fail("no descriptor set"); break; }
                    vk::WriteDescriptorSet w[2];
                    w[0].dstSet = set; w[0].dstBinding = spirv::kRhiUniformBinding; w[0].descriptorCount = 1;
                    w[0].descriptorType = vk::kDescUniformBuffer; w[0].pBufferInfo = &ubo;
                    w[1].dstSet = set; w[1].dstBinding = spirv::kRhiFirstTextureBinding; w[1].descriptorCount = kMaxTextureSlots;
                    w[1].descriptorType = vk::kDescCombinedImageSampler; w[1].pImageInfo = img;
                    F.UpdateDescriptorSets(m_dev, 2, w, 0, nullptr);
                    F.CmdBindDescriptorSets(m_cb, vk::kBindGraphics, m_pipeLayout, 0, 1, &set, 0, nullptr);
                    setDirty = false;
                }
                if (da.indexed) F.CmdDrawIndexed(m_cb, da.count, da.instances, da.first, da.baseVertex, 0);
                else F.CmdDraw(m_cb, da.count, da.instances, da.first, 0);
                m_readsSinceTransfer = true;
                CountDraw(da.count, da.instances);
                break;
            }
        }
    }
    if (inPass) F.CmdEndRenderPass(m_cb);   // a failed list still leaves the command buffer outside a render pass
    return ok;
}

} // namespace

std::unique_ptr<Device> CreateVulkanDevice(std::string* why) {
    std::string reason;
    std::unique_ptr<Library> lib(new Library());
    if (!lib->Open(reason)) { if (why) *why = reason; return nullptr; }
    std::unique_ptr<VulkanDevice> d(new VulkanDevice(std::move(lib)));
    if (!d->Init(reason)) {
        if (why) *why = reason;
        return nullptr;
    }
    return std::unique_ptr<Device>(d.release());
}

bool VulkanAvailable(std::string* why) { return CreateVulkanDevice(why) != nullptr; }

std::size_t VulkanPipelineCount(Device& dev) {
    if (dev.GetBackend() != Backend::Vulkan) return 0;
    return static_cast<VulkanDevice&>(dev).PipelineCount();
}

std::size_t VulkanMemoryBlocks(Device& dev) {
    if (dev.GetBackend() != Backend::Vulkan) return 0;
    return static_cast<VulkanDevice&>(dev).MemoryBlocks();
}

} // namespace rhi
} // namespace okay
