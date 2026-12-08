// OkayRenderer shader cache and hot reload (see okay/Render/OkayRenderer/ShaderCache.hpp). Written by us.
//
// Entry file (<dir>/<key as 16 hex digits>.<target>.okrs), little-endian:
//   "OKRS", u32 format 1, u64 key, u8 target,
//   ProgramInfo: str name, u16 property count { str name, u8 type, u8 isColor, f32 def[4], u8 hasRange, f32 min, f32 max },
//                u16 texture count { str name, str default path }, u8 flags (1 writesColor, 2 hasSurface, 4 surfaceUnlit,
//                8 surfaceWritesAlpha, 16 a compute program, 32 a vertex / fragment program with read buffers); either
//                then lists its buffers: u16 count { str name, u8 access, u8 bits (1 indirect, 2 read by the vertex
//                stage, 4 by the fragment stage), u16 stage },
//   u32 size + the vertex container (a compute program: its compute container), u32 size + the fragment container
//   (a compute program: empty),
//   u64 FNV-1a 64 of every byte before it.
// str = u16 length + bytes.
#include "okay/Render/OkayRenderer/ShaderCache.hpp"
#include "okay/Render/MeshHash.hpp"
#include "okay/Core/Log.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

namespace okay {
namespace okr {

namespace {

constexpr std::uint32_t kEntryFormat = 1;
constexpr std::size_t kMaxEntry = 64u << 20;   // a cache file bigger than this is not ours

// The engine's shared byte hash (MeshHash.hpp meshhash::Bytes), chained through `h`.
std::uint64_t Fnv64(const void* data, std::size_t n, std::uint64_t h = meshhash::kSeed) {
    return meshhash::Bytes(data, n, h);
}
std::uint64_t Fnv64(const std::string& s, std::uint64_t h) { return Fnv64(s.data(), s.size(), h); }

struct Out {
    std::vector<std::uint8_t> b;
    void U8(std::uint8_t v) { b.push_back(v); }
    void U16(std::uint16_t v) { U8((std::uint8_t)v); U8((std::uint8_t)(v >> 8)); }
    void U32(std::uint32_t v) { for (int i = 0; i < 4; ++i) U8((std::uint8_t)(v >> (8 * i))); }
    void U64(std::uint64_t v) { for (int i = 0; i < 8; ++i) U8((std::uint8_t)(v >> (8 * i))); }
    void F32(float f) { std::uint32_t u; std::memcpy(&u, &f, 4); U32(u); }
    void Str(const std::string& s) { const std::size_t n = std::min<std::size_t>(s.size(), 65535); U16((std::uint16_t)n); b.insert(b.end(), s.begin(), s.begin() + (std::ptrdiff_t)n); }
    void Blob(const std::vector<std::uint8_t>& v) { U32((std::uint32_t)v.size()); b.insert(b.end(), v.begin(), v.end()); }
};
struct In {
    const std::vector<std::uint8_t>& b;
    std::size_t at = 0;
    bool ok = true;
    bool Need(std::size_t k) { if (!ok || k > b.size() - at) ok = false; return ok; }
    std::uint8_t U8() { return Need(1) ? b[at++] : 0; }
    std::uint16_t U16() { const std::uint16_t lo = U8(); return (std::uint16_t)(lo | (U8() << 8)); }
    std::uint32_t U32() { std::uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= (std::uint32_t)U8() << (8 * i); return v; }
    std::uint64_t U64() { std::uint64_t v = 0; for (int i = 0; i < 8; ++i) v |= (std::uint64_t)U8() << (8 * i); return v; }
    float F32() { const std::uint32_t u = U32(); float f; std::memcpy(&f, &u, 4); return f; }
    std::string Str() { const std::uint16_t n = U16(); if (!Need(n)) return {}; std::string s((const char*)b.data() + at, n); at += n; return s; }
    std::vector<std::uint8_t> Blob() {
        const std::uint32_t n = U32();
        if (!Need(n)) return {};
        std::vector<std::uint8_t> v(b.begin() + (std::ptrdiff_t)at, b.begin() + (std::ptrdiff_t)(at + n));
        at += n;
        return v;
    }
};

bool ReadFile(const std::string& path, std::string& out, std::size_t maxBytes) {
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec || size > maxBytes) return false;
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return (bool)f || f.eof();
}

std::int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

ShaderCache::ShaderCache(std::string dir, bool readOnly) : m_dir(std::move(dir)), m_readOnly(readOnly) {}

std::uint64_t ShaderCache::Key(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target) {
    std::vector<std::pair<std::string, float>> defs = options.defines;
    std::sort(defs.begin(), defs.end());
    std::string head = std::string(kShaderCompilerVersion) + "\n" + ShaderTargetName(target) + "\n";
    for (const auto& d : defs) {
        char v[48];
        std::snprintf(v, sizeof v, "%.9g", (double)d.second);
        head += d.first + "=" + v + "\n";
    }
    std::uint64_t h = Fnv64(head, meshhash::kSeed);
    h = Fnv64("program " + std::to_string(source.size()) + "\n", h);
    h = Fnv64(source, h);
    h = Fnv64("surface " + std::to_string(options.surface.size()) + "\n", h);
    h = Fnv64(options.surface, h);
    return h;
}

std::string ShaderCache::PathFor(std::uint64_t key, ShaderTarget target) const {
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)key);
    return m_dir + "/" + hex + "." + ShaderTargetName(target) + ".okrs";
}

bool ShaderCache::Load(std::uint64_t key, ShaderTarget target, ProgramBinaries& out) const {
    std::string raw;
    if (!ReadFile(PathFor(key, target), raw, kMaxEntry) || raw.size() < 8 + 8) return false;
    const std::vector<std::uint8_t> bytes(raw.begin(), raw.end());
    In in{bytes};
    in.at = bytes.size() - 8;
    const std::uint64_t sum = in.U64();
    if (Fnv64(bytes.data(), bytes.size() - 8) != sum) return false;   // damaged or cut short
    in.at = 0;
    if (in.U8() != 'O' || in.U8() != 'K' || in.U8() != 'R' || in.U8() != 'S') return false;
    if (in.U32() != kEntryFormat || in.U64() != key || in.U8() != (std::uint8_t)target) return false;
    ProgramBinaries b;
    b.target = target;
    b.info.name = in.Str();
    const std::uint16_t np = in.U16();
    for (std::uint16_t i = 0; i < np && in.ok; ++i) {
        oshader::Property p;
        p.name = in.Str();
        const std::uint8_t t = in.U8();
        if (t < (std::uint8_t)oshader::Type::Float || t > (std::uint8_t)oshader::Type::Vec4) return false;
        p.type = (oshader::Type)t;
        p.isColor = in.U8() != 0;
        for (float& d : p.def) d = in.F32();
        p.hasRange = in.U8() != 0;
        p.minV = in.F32();
        p.maxV = in.F32();
        b.info.props.push_back(p);
    }
    const std::uint16_t nt = in.U16();
    for (std::uint16_t i = 0; i < nt && in.ok; ++i) {
        oshader::TextureSlot t;
        t.name = in.Str();
        t.defaultPath = in.Str();
        b.info.textures.push_back(t);
    }
    const std::uint8_t flags = in.U8();
    b.info.writesColor = (flags & 1) != 0;
    b.info.hasSurface = (flags & 2) != 0;
    b.info.surfaceUnlit = (flags & 4) != 0;
    b.info.surfaceWritesAlpha = (flags & 8) != 0;
    b.info.isCompute = (flags & 16) != 0;
    if (b.info.isCompute || (flags & 32) != 0) {
        const std::uint16_t nb = in.U16();
        for (std::uint16_t i = 0; i < nb && in.ok; ++i) {
            oshader::ProgramBuffer pb;
            pb.name = in.Str();
            const std::uint8_t acc = in.U8();
            if (acc > 2) return false;
            pb.access = (oshader::ProgramBuffer::Access)acc;
            const std::uint8_t bits = in.U8();
            pb.indirect = (bits & 1) != 0;
            pb.inVertex = (bits & 2) != 0;
            pb.inFragment = (bits & 4) != 0;
            pb.stage = in.U16();
            b.info.buffers.push_back(pb);
        }
    }
    b.vertex = in.Blob();
    b.fragment = in.Blob();
    if (!in.ok || in.at != bytes.size() - 8) return false;
    ShaderBinary check;
    if (b.info.isCompute) {   // the compute container in the vertex slot; the buffers' stages come from a compile
        if (!b.fragment.empty() || !ReadShaderBinary(b.vertex.data(), b.vertex.size(), check) || check.kind != 'C') return false;
        b.compute = std::move(b.vertex);
        b.vertex.clear();
    } else {
        if (!ReadShaderBinary(b.vertex.data(), b.vertex.size(), check) || check.kind != 'V') return false;
        if (!ReadShaderBinary(b.fragment.data(), b.fragment.size(), check) || check.kind != 'F') return false;
    }
    b.ok = true;
    b.fromCache = true;
    out = std::move(b);
    return true;
}

bool ShaderCache::Store(std::uint64_t key, const ProgramBinaries& b) const {
    if (m_readOnly || !b.ok || m_dir.empty()) return false;
    Out o;
    o.U8('O'); o.U8('K'); o.U8('R'); o.U8('S');
    o.U32(kEntryFormat);
    o.U64(key);
    o.U8((std::uint8_t)b.target);
    o.Str(b.info.name);
    o.U16((std::uint16_t)b.info.props.size());
    for (const oshader::Property& p : b.info.props) {
        o.Str(p.name);
        o.U8((std::uint8_t)p.type);
        o.U8(p.isColor ? 1 : 0);
        for (float d : p.def) o.F32(d);
        o.U8(p.hasRange ? 1 : 0);
        o.F32(p.minV);
        o.F32(p.maxV);
    }
    o.U16((std::uint16_t)b.info.textures.size());
    for (const oshader::TextureSlot& t : b.info.textures) { o.Str(t.name); o.Str(t.defaultPath); }
    o.U8((std::uint8_t)((b.info.writesColor ? 1 : 0) | (b.info.hasSurface ? 2 : 0) | (b.info.surfaceUnlit ? 4 : 0) | (b.info.surfaceWritesAlpha ? 8 : 0) |
                        (b.info.isCompute ? 16 : 0) | (!b.info.isCompute && !b.info.buffers.empty() ? 32 : 0)));
    if (!b.info.buffers.empty() || b.info.isCompute) {
        o.U16((std::uint16_t)b.info.buffers.size());
        for (const oshader::ProgramBuffer& pb : b.info.buffers) { o.Str(pb.name); o.U8((std::uint8_t)pb.access); o.U8((std::uint8_t)((pb.indirect ? 1 : 0) | (pb.inVertex ? 2 : 0) | (pb.inFragment ? 4 : 0))); o.U16((std::uint16_t)pb.stage); }
    }
    o.Blob(b.info.isCompute ? b.compute : b.vertex);
    o.Blob(b.info.isCompute ? std::vector<std::uint8_t>() : b.fragment);
    o.U64(Fnv64(o.b.data(), o.b.size()));
    std::error_code ec;
    std::filesystem::create_directories(m_dir, ec);
    const std::string path = PathFor(key, b.target);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write((const char*)o.b.data(), (std::streamsize)o.b.size());
        if (!f) { f.close(); std::filesystem::remove(tmp, ec); return false; }
    }
    std::filesystem::rename(tmp, path, ec);
    if (ec) { std::filesystem::remove(tmp, ec); return false; }
    return true;
}

ProgramBinaries ShaderCache::Build(const std::string& source, const oshader::ProgramOptions& options, ShaderTarget target, const std::string& file) {
    const std::uint64_t key = Key(source, options, target);
    ProgramBinaries b;
    if (Load(key, target, b)) { ++m_hits; return b; }
    ++m_misses;
    if (m_readOnly && !CanCompileTarget(target, nullptr)) {   // a shipped game without the compiler for this target
        b.error = file + ": not in the shipped shader cache and " + ShaderTargetName(target) + " cannot be compiled here";
        return b;
    }
    b = CompileProgramUncached(source, options, target, file);
    if (b.ok) Store(key, b);
    return b;
}

bool ReadRequest(const ProgramRequest& req, std::string& source, oshader::ProgramOptions& options, std::string& error) {
    constexpr std::size_t kMax = 1u << 20;
    if (!ReadFile(req.path, source, kMax)) { error = req.path + ": cannot read the shader file"; return false; }
    options = oshader::ProgramOptions();
    options.defines = req.defines;
    if (!req.surfacePath.empty() && !ReadFile(req.surfacePath, options.surface, kMax)) {
        error = req.surfacePath + ": cannot read the surface file";
        return false;
    }
    return true;
}

namespace {
std::unique_ptr<ShaderCache>& RuntimeCacheSlot() { static std::unique_ptr<ShaderCache> c; return c; }
}

void SetRuntimeShaderCache(const std::string& dir, bool readOnly) {
    if (dir.empty()) RuntimeCacheSlot().reset();
    else RuntimeCacheSlot() = std::make_unique<ShaderCache>(dir, readOnly);
}

ShaderCache* RuntimeShaderCache() { return RuntimeCacheSlot().get(); }

int Precompile(ShaderCache& cache, const std::vector<ProgramRequest>& programs, const std::vector<ShaderTarget>& targets,
               std::vector<std::string>* errors, std::vector<std::string>* skipped) {
    int stored = 0;
    for (ShaderTarget t : targets) {
        std::string why;
        if (!CanCompileTarget(t, &why)) { if (skipped) skipped->push_back(std::string(ShaderTargetName(t)) + ": " + why); continue; }
        for (const ProgramRequest& r : programs) {
            std::string src, err;
            oshader::ProgramOptions opt;
            if (!ReadRequest(r, src, opt, err)) { if (errors) errors->push_back(err); continue; }
            const ProgramBinaries b = cache.Build(src, opt, t, r.path);
            if (!b.ok) { if (errors) errors->push_back(std::string(ShaderTargetName(t)) + ": " + b.error); continue; }
            ++stored;
        }
    }
    return stored;
}

// ---- ShaderLibrary ----

ShaderLibrary::ShaderLibrary(ShaderTarget target, ShaderCache* cache) : m_target(target), m_cache(cache) {}

int ShaderLibrary::Load(const ProgramRequest& request) {
    for (std::size_t i = 0; i < m_programs.size(); ++i) {
        const ProgramRequest& r = m_programs[i].request;
        if (r.path == request.path && r.surfacePath == request.surfacePath && r.defines == request.defines) return (int)i;
    }
    Program p;
    p.request = request;
    m_programs.push_back(p);
    const int id = (int)m_programs.size() - 1;
    Rebuild(id, true);
    return id;
}

const ShaderLibrary::Program* ShaderLibrary::Get(int id) const {
    return id >= 0 && id < (int)m_programs.size() ? &m_programs[(std::size_t)id] : nullptr;
}

bool ShaderLibrary::Rebuild(int id, bool force) {
    Program& p = m_programs[(std::size_t)id];
    std::string src, err;
    oshader::ProgramOptions opt;
    if (!ReadRequest(p.request, src, opt, err)) {
        if (p.error != err) Log::Error("[okr shader] ", err, p.binaries.ok ? " (the last good version keeps running)" : "");
        p.error = err;
        return false;
    }
    const std::uint64_t stamp = Fnv64(opt.surface, Fnv64(src, meshhash::kSeed));
    if (!force && stamp == p.stamp) return false;   // touched but not changed
    p.stamp = stamp;
    ProgramBinaries b = m_cache ? m_cache->Build(src, opt, m_target, p.request.path) : BuildProgram(src, opt, m_target, p.request.path);
    if (!b.ok) {
        if (p.error != b.error) Log::Error("[okr shader] ", b.error, p.binaries.ok ? " (the last good version keeps running)" : "");
        p.error = b.error;
        return false;
    }
    p.error.clear();
    p.binaries = std::move(b);
    ++p.generation;
    Log::Info("[okr shader] built ", p.request.path, " for ", ShaderTargetName(m_target), p.binaries.fromCache ? " (from the cache)" : "");
    if (m_onSwap) m_onSwap(id, p);
    return true;
}

int ShaderLibrary::Poll(int recheckMs) {
    const std::int64_t now = NowMs();
    if (recheckMs > 0 && m_lastPollMs >= 0 && now - m_lastPollMs < recheckMs) return 0;
    m_lastPollMs = now;
    int swapped = 0;
    for (std::size_t i = 0; i < m_programs.size(); ++i)
        if (Rebuild((int)i, false)) ++swapped;
    return swapped;
}

} // namespace okr
} // namespace okay
