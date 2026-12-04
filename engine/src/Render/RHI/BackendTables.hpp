#pragma once
// The bookkeeping every GPU backend of the RHI shares: its resources live in maps from handle id
// to the backend's own record (GLDevice, D3D11Device). These small helpers are the one copy of the
// lookups those backends make the same way. Internal to engine/src/Render/RHI. Written by us.
#include "okay/Render/RHI/RHI.hpp"
#include "okay/Texture/Convert.hpp"   // FloatToHalf / HalfToFloat (RGBA16F upload and read-back)

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace okay {
namespace rhi {
namespace table {

/// Resources alive in all the maps given.
template <class... Maps> std::size_t Count(const Maps&... maps) { return (std::size_t{0} + ... + maps.size()); }

/// Width and height of a texture record (fields w, h); false for an unknown id.
template <class Map> bool TextureSize(const Map& textures, std::uint32_t id, int& w, int& h) {
    auto it = textures.find(id);
    if (it == textures.end()) return false;
    w = it->second.w; h = it->second.h;
    return true;
}

/// The back buffer texture of a swap chain (map: swap chain id -> texture id).
template <class Map> TextureHandle BackBuffer(const Map& swap, std::uint32_t id) {
    auto it = swap.find(id);
    return it == swap.end() ? TextureHandle{} : TextureHandle{it->second};
}

/// Free a record with `release(record)` and forget it; nothing for an unknown id.
template <class Map, class F> void Erase(Map& m, std::uint32_t id, F&& release) {
    auto it = m.find(id);
    if (it == m.end()) return;
    release(it->second);
    m.erase(it);
}

/// A pipeline and its shader for a SetPipeline command (records with desc.shader). Null and the
/// reason when either is gone.
template <class PipeMap, class ShaderMap, class P, class S>
const char* FindPipeline(PipeMap& pipes, ShaderMap& shaders, std::uint32_t id, P*& pipe, S*& shader) {
    auto it = pipes.find(id);
    if (it == pipes.end()) return "unknown pipeline";
    auto sh = shaders.find(it->second.desc.shader.id);
    if (sh == shaders.end()) return "the pipeline's shader was destroyed";
    pipe = &it->second; shader = &sh->second;
    return nullptr;
}

/// The buffer record an UpdateBufferDiscard writes (records with a `size`), or null when the id is unknown, `bytes`
/// is larger than the buffer or the data is missing.
template <class Map> auto DiscardTarget(Map& buffers, std::uint32_t id, std::size_t bytes, const void* data) -> decltype(&buffers.begin()->second) {
    auto it = buffers.find(id);
    if (it == buffers.end() || bytes > it->second.size || (bytes && !data)) return nullptr;
    return &it->second;
}

/// Bytes one element of `stream` reads past its start (the end of its last attribute); 0 when no attribute reads it.
inline std::size_t StreamElementEnd(const VertexLayout& L, int stream) {
    std::size_t end = 0;
    for (const VertexAttribute& a : L.attributes)
        if (a.stream == stream && a.offset + (std::size_t)VertexFormatBytes(a.format) > end) end = a.offset + (std::size_t)VertexFormatBytes(a.format);
    return end;
}

/// Whether elements [first, first + count) of `stream` lie inside a buffer of `bufferSize` bytes bound at `offset`
/// (the check a GPU backend makes before a draw, so the device never reads past a buffer).
inline bool StreamFits(const VertexLayout& L, int stream, std::size_t bufferSize, std::uint32_t offset,
                       std::uint64_t first, std::uint64_t count) {
    const std::size_t end = StreamElementEnd(L, stream);
    if (end == 0 || count == 0) return true;
    return (std::uint64_t)offset + (first + count - 1) * L.Stream(stream).stride + end <= bufferSize;
}

/// The vertex-stream checks a GPU backend makes before a draw: every stream the layout reads has a buffer, and the
/// draw stays inside it (per-instance streams always; per-vertex streams of a non-indexed draw). bound[i] / sizes[i] /
/// offsets[i]: stream i's buffer. `first` and `count`: the draw's first vertex and vertex count. Null when fine, else
/// the reason. `perInstance` is set when the layout reads a per-instance stream.
inline const char* CheckDrawStreams(const VertexLayout& L, const bool* bound, const std::size_t* sizes, const std::uint32_t* offsets,
                                    bool indexed, std::uint32_t first, std::uint32_t count, std::uint32_t instances, bool& perInstance) {
    perInstance = false;
    for (int st = 0; st < L.StreamCount() && st < kMaxVertexStreams; ++st) {
        if (StreamElementEnd(L, st) == 0) continue;
        if (!bound[st]) return "the pipeline reads a vertex stream that has no buffer set";
        const bool inst = L.Stream(st).rate == InputRate::PerInstance;
        perInstance = perInstance || inst;
        if (inst && !StreamFits(L, st, sizes[st], offsets[st], 0, instances)) return "instance read past the end of its vertex buffer";
        if (!inst && !indexed && !StreamFits(L, st, sizes[st], offsets[st], first, count)) return "draw reads past the end of the vertex buffer";
    }
    return nullptr;
}

/// Whether indices [first, first + count) of type `type` lie inside an index buffer of `bufferSize` bytes bound at `offset`.
inline bool IndexRangeFits(std::size_t bufferSize, std::uint32_t offset, IndexType type, std::uint32_t first, std::uint32_t count) {
    return (std::size_t)offset + ((std::size_t)first + count) * (type == IndexType::U16 ? 2u : 4u) <= bufferSize;
}

/// What a Draw / DrawIndexed command asks for (CommandList: a = count, b = first, c = base vertex, d = instances).
struct DrawArgs {
    bool indexed = false;
    std::uint32_t count = 0, first = 0, instances = 1;   ///< count rounded down to whole triangles; instances at least 1
    std::int32_t baseVertex = 0;
};
inline DrawArgs DrawArgsOf(const CommandList::Command& cmd) {
    DrawArgs a;
    a.indexed = cmd.op == CommandList::Op::DrawIndexed;
    a.count = cmd.a - cmd.a % 3; a.first = cmd.b; a.baseVertex = (std::int32_t)cmd.c; a.instances = cmd.d ? cmd.d : 1;
    return a;
}

/// Every check a GPU backend makes before a draw: a pipeline (`layout` non-null), an index buffer for an indexed draw,
/// a buffer for every stream the layout reads, and nothing read past a buffer's end. Buffer records have a `size`.
/// Null when fine, else the reason; `perInstanceOut` (optional) says whether a per-instance stream is read.
template <class Buf, class IndexBuf>
const char* CheckDraw(const VertexLayout* layout, Buf* const* vb, const std::uint32_t* vbOffsets, const IndexBuf* ib, std::uint32_t ibOffset,
                      IndexType ibType, const DrawArgs& a, bool* perInstanceOut = nullptr) {
    bool perInstance = false;
    if (perInstanceOut) *perInstanceOut = false;
    if (!layout) return "draw without a pipeline";
    if (a.indexed && !ib) return "DrawIndexed without an index buffer";
    bool bound[kMaxVertexStreams] = {}; std::size_t sizes[kMaxVertexStreams] = {};
    for (int k = 0; k < kMaxVertexStreams; ++k) if (vb[k]) { bound[k] = true; sizes[k] = vb[k]->size; }
    if (const char* bad = CheckDrawStreams(*layout, bound, sizes, vbOffsets, a.indexed, a.first, a.count, a.instances, perInstance)) return bad;
    if (perInstanceOut) *perInstanceOut = perInstance;
    if (a.indexed && !IndexRangeFits(ib->size, ibOffset, ibType, a.first, a.count)) return "draw reads past the end of the index buffer";
    return nullptr;
}

/// A Uniforms command's bytes in the list (null when it sets none) and their size.
inline void UniformsOf(const CommandList& list, const CommandList::Command& cmd, const std::uint8_t*& data, std::uint32_t& bytes) {
    data = cmd.b ? list.UniformData(cmd.a) : nullptr; bytes = cmd.b;
}

/// The buffer record an UpdateBuffer writes, or null when the id is unknown, the data is missing or the range does not fit.
template <class Map> auto UpdateTarget(Map& buffers, std::uint32_t id, std::size_t offset, std::size_t bytes, const void* data)
    -> decltype(&buffers.begin()->second) {
    auto it = buffers.find(id);
    if (it == buffers.end() || !data || offset + bytes > it->second.size) return nullptr;
    return &it->second;
}

/// CreateTexture's checks every backend makes (size within `maxSize`, no initial data for depth). Null when fine.
inline const char* CheckTextureDesc(const TextureDesc& d, int maxSize) {
    if (d.width <= 0 || d.height <= 0 || d.width > maxSize || d.height > maxSize) return "CreateTexture: bad size";
    if (IsDepth(d.format) && d.initialData) return "CreateTexture: a depth texture takes no initial data";
    return nullptr;
}

/// The colour and depth attachment records of a render pass (null when the pass has none). False when one is unknown or
/// cannot be an attachment (`canColor` / `canDepth` say whether a record has the view it needs).
template <class Map, class Rec, class CanColor, class CanDepth>
bool FindAttachments(Map& textures, const RenderPassDesc& p, Rec*& color, Rec*& depth, CanColor canColor, CanDepth canDepth) {
    color = depth = nullptr;
    if (p.color) { auto it = textures.find(p.color.id); if (it == textures.end() || !canColor(it->second)) return false; color = &it->second; }
    if (p.depth) { auto it = textures.find(p.depth.id); if (it == textures.end() || !canDepth(it->second)) return false; depth = &it->second; }
    return true;
}

/// An off-screen swap chain's back buffer made again at a new size, keeping its handle. `make(desc)` creates a texture
/// (a handle in `textures`), `release(record)` frees the old one. False for an unknown swap chain or a bad size.
template <class SwapMap, class TexMap, class Make, class Free>
bool ResizeBackBuffer(SwapMap& swap, TexMap& textures, std::uint32_t id, int width, int height, Make make, Free release) {
    auto it = swap.find(id);
    if (it == swap.end() || width <= 0 || height <= 0) return false;
    const auto& old = textures[it->second];
    if (old.w == width && old.h == height) return true;
    TextureDesc td; td.width = width; td.height = height; td.renderTarget = true; td.sampled = true;
    const TextureHandle t = make(td);
    if (!t) return false;
    auto fresh = textures[t.id];
    textures.erase(t.id);
    auto& back = textures[it->second];
    release(back);
    fresh.swapChain = id;
    back = fresh;
    return true;
}

// ---- What the devices that run ahead share (Direct3D 12, Vulkan) ----
// Their buffer records have `size`, `dynamic` and `shadow` (a dynamic buffer's CPU copy; its GPU copy lives in the frame's
// upload ring); their texture records `swapChain`; their pipeline records `desc`.

/// CreateBuffer's dynamic case: the record's size and kind, and for a dynamic buffer its CPU copy (zero, then the initial
/// data). True when the buffer is dynamic (nothing more to make).
template <class Rec> bool InitBufferRecord(Rec& b, const BufferDesc& d) {
    b.size = d.size; b.dynamic = d.dynamic;
    if (!d.dynamic) return false;
    b.shadow.assign(d.size, 0);
    if (d.initialData) std::memcpy(b.shadow.data(), d.initialData, d.size);
    return true;
}

/// UpdateBuffer for a device with a ring: a dynamic buffer's CPU copy is changed and the whole buffer written into the ring
/// (`writeRing(record)`); any other is copied (`copy(record, offset, data, bytes)`). `count(bytes)` counts the upload. Null
/// when done, "" when a callback failed (it set the error), else the error.
template <class Map, class WriteRing, class Copy, class Count>
const char* UpdateRingBuffer(Map& buffers, std::uint32_t id, std::size_t offset, const void* data, std::size_t bytes,
                             WriteRing writeRing, Copy copy, Count count) {
    auto* b = UpdateTarget(buffers, id, offset, bytes, data);
    if (!b) return "UpdateBuffer: bad buffer or range";
    if (!bytes) return nullptr;
    if (b->dynamic) {
        std::memcpy(b->shadow.data() + offset, data, bytes);
        if (!writeRing(*b)) return "";
        count(b->size);
        return nullptr;
    }
    if (!copy(*b, offset, data, bytes)) return "";
    count(bytes);
    return nullptr;
}

/// UpdateBufferDiscard for a device with a ring: a fresh ring range (`fresh(record)` makes it, records where it is and returns
/// its CPU address, null on failure) gets the bytes, and so does the CPU copy; draws recorded before keep reading the range
/// they were given. `notDynamic` is set (and nothing done) for a buffer that is not dynamic. Null / "" / error as above.
template <class Map, class Fresh, class Count>
const char* DiscardRingBuffer(Map& buffers, std::uint32_t id, const void* data, std::size_t bytes, bool& notDynamic, Fresh fresh, Count count) {
    notDynamic = false;
    auto* b = DiscardTarget(buffers, id, bytes, data);
    if (!b) return "UpdateBufferDiscard: bad buffer or size";
    if (!b->dynamic) { notDynamic = true; return nullptr; }
    unsigned char* cpu = fresh(*b);
    if (!cpu) return "UpdateBufferDiscard: upload memory could not be made";
    if (bytes) { std::memcpy(cpu, data, bytes); std::memcpy(b->shadow.data(), data, bytes); }
    count(bytes);
    return nullptr;
}

/// An off-screen swap chain: a render-target texture made by `make(desc)` (a handle), tagged with the swap chain id `id`.
template <class SwapMap, class TexMap, class Make>
SwapChainHandle MakeSwapChain(SwapMap& swap, TexMap& textures, int width, int height, std::uint32_t id, Make make) {
    TextureDesc td; td.width = width; td.height = height; td.renderTarget = true; td.sampled = true; td.debugName = "back buffer";
    const TextureHandle t = make(td);
    if (!t) return {};
    textures[t.id].swapChain = id;
    swap[id] = t.id;
    return SwapChainHandle{id};
}

/// Release a swap chain and its back buffer (`release(record)` frees the texture's objects).
template <class SwapMap, class TexMap, class Free> void ReleaseSwapChain(SwapMap& swap, TexMap& textures, std::uint32_t id, Free release) {
    auto it = swap.find(id);
    if (it == swap.end()) return;
    auto t = textures.find(it->second);
    if (t != textures.end()) { release(t->second); textures.erase(t); }
    swap.erase(it);
}

/// What a GPU backend's Submit keeps between commands: the pipeline and its shader, the vertex and index buffers, the
/// uniforms and the texture slots. Everything set inside a pass ends with it (PassBegins).
template <class Pipe, class Shader, class Buf> struct SubmitBindings {
    const Pipe* pipe = nullptr; const Shader* shader = nullptr;
    Buf* vb[kMaxVertexStreams] = {}; std::uint32_t vbId[kMaxVertexStreams] = {}, vbOffset[kMaxVertexStreams] = {};
    Buf* ib = nullptr; std::uint32_t ibId = 0; IndexType ibType = IndexType::U16; std::uint32_t ibOffset = 0;
    const std::uint8_t* uniforms = nullptr; std::uint32_t uniformBytes = 0;
    std::uint32_t slotTex[kMaxTextureSlots] = {}, slotSampler[kMaxTextureSlots] = {};

    void PassBegins() {
        pipe = nullptr; shader = nullptr; ib = nullptr; uniforms = nullptr; uniformBytes = 0;
        for (int k = 0; k < kMaxVertexStreams; ++k) { vb[k] = nullptr; vbOffset[k] = 0; }
        for (int k = 0; k < kMaxTextureSlots; ++k) slotTex[k] = slotSampler[k] = 0;
    }
    /// A VertexBuffer or IndexBuffer command. Null when fine, else the reason.
    template <class Map> const char* SetBuffer(Map& buffers, const CommandList::Command& cmd) {
        auto it = buffers.find(cmd.a);
        const bool vertex = cmd.op == CommandList::Op::VertexBuffer;
        if (it == buffers.end()) return vertex ? "unknown vertex buffer" : "unknown index buffer";
        if (vertex) { vb[cmd.c] = &it->second; vbId[cmd.c] = cmd.a; vbOffset[cmd.c] = cmd.b; }
        else { ib = &it->second; ibId = cmd.a; ibType = (IndexType)cmd.b; ibOffset = cmd.c; }
        return nullptr;
    }
    /// A Texture command (slot a, texture b or 0, sampler c). `canSample(record)`: the texture was made to be sampled.
    template <class TexMap, class SamplerMap, class CanSample>
    const char* SetTexture(TexMap& textures, SamplerMap& samplers, const CommandList::Command& cmd, CanSample canSample) {
        if (cmd.b) {
            auto it = textures.find(cmd.b);
            if (it == textures.end() || !samplers.count(cmd.c)) return "unknown texture or sampler";
            if (!canSample(it->second)) return "texture was not made to be sampled";
        }
        slotTex[cmd.a] = cmd.b; slotSampler[cmd.a] = cmd.b ? cmd.c : 0;
        return nullptr;
    }
    /// The Uniforms command's bytes in the list.
    void SetUniforms(const CommandList& list, const CommandList::Command& cmd) { UniformsOf(list, cmd, uniforms, uniformBytes); }
    /// A Draw / DrawIndexed command's arguments and every check before it (CheckDraw). Null when fine, else the reason.
    const char* DrawOf(const CommandList::Command& cmd, DrawArgs& da) const {
        da = DrawArgsOf(cmd);
        return CheckDraw(pipe ? &pipe->desc.layout : nullptr, vb, vbOffset, ib, ibOffset, ibType, da);
    }
};

// ---- Pixels between the RHI's CPU layout and a GPU texture (Direct3D 11 / 12, Vulkan) ----
/// Bytes per pixel of the GPU texture of format `f` (RGBA16F is stored as halves).
inline int GpuBytesPerPixel(Format f) { return f == Format::RGBA8 || f == Format::Depth ? 4 : (f == Format::RGBA16F ? 8 : 16); }
/// CPU pixels (BytesPerPixel layout) -> GPU rows, tightly packed (RGBA16F becomes halves).
inline void ToGpu(Format f, const void* src, int w, int h, std::vector<unsigned char>& out) {
    const std::size_t n = (std::size_t)w * h * 4;
    if (f == Format::RGBA16F) {
        out.resize(n * 2);
        const float* s = static_cast<const float*>(src);
        std::uint16_t* d = reinterpret_cast<std::uint16_t*>(out.data());
        for (std::size_t i = 0; i < n; ++i) d[i] = tex::FloatToHalf(s[i]);
    } else {
        const std::size_t bytes = n * (f == Format::RGBA32F ? 4 : 1);
        out.assign(static_cast<const unsigned char*>(src), static_cast<const unsigned char*>(src) + bytes);
    }
}

/// One GPU row of `w` pixels -> the CPU layout (RGBA16F halves become floats).
inline void FromGpuRow(Format f, const unsigned char* src, int w, unsigned char* dst) {
    if (f == Format::RGBA16F) {
        for (int i = 0; i < w * 4; ++i) {
            std::uint16_t hv; std::memcpy(&hv, src + i * 2, 2);
            const float v = tex::HalfToFloat(hv);
            std::memcpy(dst + i * 4, &v, 4);
        }
    } else {
        std::memcpy(dst, src, (std::size_t)w * BytesPerPixel(f));
    }
}

} // namespace table
} // namespace rhi
} // namespace okay
