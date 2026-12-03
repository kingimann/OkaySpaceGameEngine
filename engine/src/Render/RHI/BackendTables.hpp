#pragma once
// The bookkeeping every GPU backend of the RHI shares: its resources live in maps from handle id
// to the backend's own record (GLDevice, D3D11Device). These small helpers are the one copy of the
// lookups those backends make the same way. Internal to engine/src/Render/RHI. Written by us.
#include "okay/Render/RHI/RHI.hpp"

#include <cstddef>
#include <cstdint>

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

} // namespace table
} // namespace rhi
} // namespace okay
