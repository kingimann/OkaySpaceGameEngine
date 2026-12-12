// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer textures: level sizes for okr::Device::CreateTextureLevels (Device.hpp, the texture block), DDS pictures
// on the device and texture streaming (Textures.hpp).
//
// Written from the texture layouts themselves: RGBA8 is 4 bytes a texel, RGBA16F four IEEE half floats, the BCn formats 8 or 16 bytes
// per 4 x 4 block (the BC1-BC7 block sizes of the DDS / Direct3D format descriptions); a complete mip
// chain halves each side (rounded down, at least 1) down to 1 x 1, as OpenGL and Direct3D define it. The DDS path reuses
// the OpenGL renderer's upload rule (gputex::PlanUpload) and our own BC decoder / encoder and mip filter (okay::tex); the
// streaming reuses the texture streaming planner (tex::StreamPlanner). Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Textures.hpp"
#include "okay/Optimize/MipBudget.hpp"   // FullMipCount
#include "okay/Core/Log.hpp"
#include "okay/Render/GpuTexture.hpp"
#include "okay/Render/Mesh.hpp"
#include "okay/Render/SoftwareRenderer.hpp"   // TextureSamplingOf
#include "okay/Render/TextureAsset.hpp"
#include "okay/Texture/Bc.hpp"
#include "okay/Texture/Mip.hpp"
#include "okay/Texture/Texture.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace okay {
namespace okr {

std::uint32_t TextureLevelBytes(TextureFormat f, int w, int h) {
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535) return 0;
    const std::uint64_t texels = (std::uint64_t)w * (std::uint64_t)h;
    std::uint64_t bytes = 0;
    switch (f) {
        case TextureFormat::RGBA8:   bytes = texels * 4u; break;
        case TextureFormat::RGBA16F: bytes = texels * 8u; break;
        case TextureFormat::RGBA32F: bytes = texels * 16u; break;
        case TextureFormat::BC1: case TextureFormat::BC4:
        case TextureFormat::BC2: case TextureFormat::BC3: case TextureFormat::BC5:
        case TextureFormat::BC6H: case TextureFormat::BC7: {
            const std::uint64_t blocks = (std::uint64_t)((w + 3) / 4) * (std::uint64_t)((h + 3) / 4);
            bytes = blocks * (f == TextureFormat::BC1 || f == TextureFormat::BC4 ? 8u : 16u);
            break;
        }
        default: return 0;   // depth formats are render targets only
    }
    return bytes > 0xffffffffull ? 0u : (std::uint32_t)bytes;
}

// ---- DDS pictures on the device ---------------------------------------------------------------------------------------

TextureFormat FormatOfDds(tex::DdsFormat f) {
    switch (f) {
        case tex::DdsFormat::BC1: return TextureFormat::BC1;
        case tex::DdsFormat::BC2: return TextureFormat::BC2;
        case tex::DdsFormat::BC3: return TextureFormat::BC3;
        case tex::DdsFormat::BC4: return TextureFormat::BC4;
        case tex::DdsFormat::BC5: return TextureFormat::BC5;
        case tex::DdsFormat::BC6H: return TextureFormat::BC6H;
        case tex::DdsFormat::BC7: return TextureFormat::BC7;
        case tex::DdsFormat::RGBA8: break;
    }
    return TextureFormat::RGBA8;
}

namespace {

// What the device samples natively, in the OpenGL renderer's terms (gputex::Caps: S3TC = BC1-BC3, RGTC = BC4 and BC5).
gputex::Caps GpuTexCaps(const Caps& c) {
    gputex::Caps g;
    g.s3tc = TextureFormatNative(c, TextureFormat::BC1) && TextureFormatNative(c, TextureFormat::BC2) && TextureFormatNative(c, TextureFormat::BC3);
    g.rgtc = TextureFormatNative(c, TextureFormat::BC4) && TextureFormatNative(c, TextureFormat::BC5);
    return g;
}

} // namespace

bool PlanDdsUpload(const tex::DdsImage& img, const Caps& caps, int baseMip, TextureUpload* out, std::string* error) {
    auto fail = [&](const char* why) { if (error) *error = why; return false; };
    if (!out) return fail("no output");
    if (img.mips.empty() || img.width <= 0 || img.height <= 0) return fail("empty picture");
    if (img.faces != 1) return fail("a cube map: CreateDdsCube makes it");
    const int have = (int)img.mips.size();
    // BC6H / BC7: no CPU decoder (Dds.hpp), so they go up as they are where the device takes them, else they are refused.
    if (tex::DdsNeedsGpuDecode(img.format)) {
        const TextureFormat f = FormatOfDds(img.format);
        int w = 0, h = 0;
        tex::MipSize(img.width, img.height, std::min(std::max(baseMip, 0), have - 1), &w, &h);
        if (!TextureFormatUsable(caps, f)) return fail("this device cannot sample BC6H / BC7, and there is no CPU decoder for them yet");
        if (w % 4 != 0 || h % 4 != 0) return fail("a BC6H / BC7 level whose size is not a multiple of 4 cannot go up (no CPU decoder)");
        const int base = std::min(std::max(baseMip, 0), have - 1);
        TextureUpload u;
        u.format = f; u.compressed = true; u.width = w; u.height = h;
        for (int l = base; l < have; ++l) u.levels.push_back(img.mips[(std::size_t)l]);
        // A chain that stops early cannot be completed without a decoder: then only its top level goes up.
        if ((int)u.levels.size() != optimize::FullMipCount(w, h)) { u.levels.resize(1); u.note = "its mip chain stops early: top level only"; }
        *out = std::move(u);
        if (error) error->clear();
        return true;
    }
    const int base = baseMip < 0 ? 0 : (baseMip >= have ? have - 1 : baseMip);
    tex::DdsImage sub;
    sub.format = img.format;
    sub.srgb = img.srgb;
    tex::MipSize(img.width, img.height, base, &sub.width, &sub.height);
    sub.mips.assign(img.mips.begin() + base, img.mips.end());
    // The OpenGL renderer's rule: compressed where the device samples it and the top level is a multiple of 4 (Direct3D
    // refuses other sizes), else every level decoded on the CPU.
    gputex::Plan plan;
    if (!gputex::PlanUpload(std::move(sub), GpuTexCaps(caps), &plan) || plan.levels.empty()) return fail("inconsistent DDS levels");
    TextureUpload u;
    u.compressed = plan.compressed;
    u.format = plan.compressed ? FormatOfDds(img.format) : TextureFormat::RGBA8;
    u.width = plan.levels[0].width;
    u.height = plan.levels[0].height;
    u.note = plan.note;
    for (gputex::Level& lv : plan.levels) u.levels.push_back(std::move(lv.bytes));
    // A chain that stops before 1 x 1: the rest made from its last level (our mip filter; our BC encoder when it is
    // compressed), since a device texture has one level or all of them.
    const int full = optimize::FullMipCount(u.width, u.height);
    if ((int)u.levels.size() > full) u.levels.resize((std::size_t)full);
    // (Also when only one level is left from `baseMip` on: the file had a chain, so the texture keeps one.)
    if ((u.levels.size() > 1 || have > 1) && (int)u.levels.size() < full) {
        const int last = (int)u.levels.size() - 1;
        int lw = 0, lh = 0;
        tex::MipSize(u.width, u.height, last, &lw, &lh);
        tex::BcFormat bc = tex::BcFormat::BC1;
        const bool block = u.compressed && tex::DdsBcFormat(img.format, &bc);
        const std::vector<std::uint8_t> rgba = block ? tex::DecodeBc(u.levels.back().data(), u.levels.back().size(), lw, lh, bc) : u.levels.back();
        if (rgba.size() != (std::size_t)lw * (std::size_t)lh * 4u) return fail("could not decode the last level");
        tex::MipOptions mo;
        mo.srgb = img.srgb;
        const std::vector<std::vector<std::uint8_t>> chain = tex::GenerateMipsRGBA8(rgba.data(), lw, lh, mo);
        int w = lw, h = lh;
        for (std::size_t i = 1; i < chain.size() && (int)u.levels.size() < full; ++i) {
            w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
            u.levels.push_back(block ? tex::EncodeBc(chain[i].data(), w, h, bc) : chain[i]);
            ++u.madeLevels;
        }
        if ((int)u.levels.size() != full) return fail("could not complete the mip chain");
    }
    *out = std::move(u);
    if (error) error->clear();
    return true;
}

TextureHandle CreateDdsCube(Device& dev, const tex::DdsImage& img, const SamplerDesc& s, std::string* error) {
    auto fail = [&](const std::string& why) { if (error) *error = why; return TextureHandle{}; };
    if (img.faces != 6 || img.width != img.height || img.mips.empty()) return fail("not a cube map");
    const Caps& caps = dev.GetCaps();
    const int levels = img.Levels();
    TextureDesc d;
    d.width = d.height = img.width;
    d.cube = true;
    d.sampler = s;
    std::vector<std::vector<std::uint8_t>> decoded;   // RGBA8 faces where the device cannot take the blocks
    std::vector<TextureLevel> lv;
    const TextureFormat f = FormatOfDds(img.format);
    const bool asIs = img.format == tex::DdsFormat::RGBA8 || (TextureFormatUsable(caps, f, true) && img.width % 4 == 0);
    if (!asIs && tex::DdsNeedsGpuDecode(img.format)) return fail("this device cannot take BC6H / BC7 cube maps, and there is no CPU decoder for them yet");
    d.format = asIs ? f : TextureFormat::RGBA8;
    // One level or the whole chain (a chain that stops early: its top level only).
    const int use = levels == optimize::FullMipCount(img.width, img.height) ? levels : 1;
    for (int face = 0; face < 6; ++face)
        for (int l = 0; l < use; ++l) {
            const std::vector<std::uint8_t>& m = img.mips[(std::size_t)(face * levels + l)];
            if (asIs) { lv.push_back(TextureLevel{m.data(), (std::uint32_t)m.size()}); continue; }
            int w = 0, h = 0;
            tex::MipSize(img.width, img.height, l, &w, &h);
            tex::BcFormat bc;
            if (!tex::DdsBcFormat(img.format, &bc)) return fail("cannot decode this cube map");
            decoded.push_back(tex::DecodeBc(m.data(), m.size(), w, h, bc));
        }
    if (!asIs) for (const auto& v : decoded) lv.push_back(TextureLevel{v.data(), (std::uint32_t)v.size()});
    const TextureHandle t = dev.CreateTextureLevels(d, lv.data(), use);
    if (!t.Valid()) return fail(dev.LastError());
    return t;
}

TextureHandle CreateUploadTexture(Device& dev, const TextureUpload& up, const SamplerDesc& s) {
    std::vector<TextureLevel> lv;
    lv.reserve(up.levels.size());
    for (const auto& l : up.levels) lv.push_back(TextureLevel{l.data(), (std::uint32_t)l.size()});
    TextureDesc d;
    d.width = up.width; d.height = up.height;
    d.format = up.format;
    d.sampler = s;
    return dev.CreateTextureLevels(d, lv.data(), (int)lv.size());
}

// ---- TextureStreamer ----------------------------------------------------------------------------------------------------

float EnvMegabytes(const char* name, float fallback) {
    const char* v = std::getenv(name);
    if (!v || !*v) return fallback;
    char* end = nullptr;
    const double mb = std::strtod(v, &end);
    return end != v && mb >= 0.0 ? (float)(mb * 1024.0 * 1024.0) : fallback;
}

namespace {

SamplerDesc SamplerOf(const TextureSampling& ts, bool pixel) {
    SamplerDesc s;
    const bool point = pixel || ts.filter == TextureSampling::Point;
    s.linear = !point;
    s.clamp = ts.wrap == TextureSampling::Clamp;
    s.mirror = ts.wrap == TextureSampling::Mirror;
    s.mipNearest = ts.filter == TextureSampling::Bilinear;
    s.anisotropic = !point && ts.mipmaps && ts.anisotropy > 1;
    return s;
}

} // namespace

TextureStreamer::Settings::Settings() {
    plan.budgetBytes = 512.0f * 1024.0f * 1024.0f;
    plan.uploadBytesPerFrame = 32.0f * 1024.0f * 1024.0f;
    plan.mipBias = -1.0f;
    if (const char* v = std::getenv("OKAY_TEXTURE_STREAMING")) on = !(v[0] == '0' && v[1] == 0);
    plan.budgetBytes = EnvMegabytes("OKAY_TEXTURE_STREAM_MB", plan.budgetBytes);
    plan.uploadBytesPerFrame = EnvMegabytes("OKAY_TEXTURE_STREAM_UPLOAD_MB", plan.uploadBytesPerFrame);
}

TextureStreamer::TextureStreamer(Device& dev) : m_dev(dev) {}

TextureStreamer::~TextureStreamer() { Clear(); }

void TextureStreamer::Clear() {
    for (auto& kv : m_entries) if (kv.second.tex.Valid()) m_dev.Destroy(kv.second.tex);
    m_entries.clear();
    m_sampling.clear();
    m_want.clear();
    m_usedNames.clear();
    m_instances.clear();
    m_uvSpans.clear();
    m_planner.Reset();
}

void TextureStreamer::BeginFrame(const Mat4& vp, const Vec3& eye, int screenHeight) {
    ++m_frame;
    m_usedNames.clear();
    m_instances.clear();
    m_want.clear();
    m_stats.remade = 0;
    m_stats.deferred = 0;
    m_stats.uploadedBytes = 0.0f;
    // The camera from the view-projection: row 1 of a perspective P * V is P[1][1] times the view's (unit) up axis, so
    // its length is 1 / tan(fovY / 2); row 3 is the view direction (w = depth), all zero for an orthographic camera.
    const float* m = vp.m;
    const float focal = std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]);
    const float persp = std::sqrt(m[3] * m[3] + m[7] * m[7] + m[11] * m[11]);
    m_camOk = m_settings.on && focal > 1e-6f && persp > 1e-6f && screenHeight > 0;
    m_cam.x = eye.x; m_cam.y = eye.y; m_cam.z = eye.z;
    m_cam.fovY = m_camOk ? 2.0f * std::atan(1.0f / focal) : 1.0f;
    m_cam.screenHeight = screenHeight;
}

float TextureStreamer::UvScale(const Mesh* mesh, float tilingX, float tilingY, bool triplanar, float boxLongest) {
    const float t = std::max(std::max(std::fabs(tilingX), std::fabs(tilingY)), 1e-3f);
    if (triplanar) return std::max(boxLongest, 1e-3f) * t;   // world-space projection: `tiling` repeats per world unit
    if (!mesh || mesh->uvs.empty()) return t;                // projected across the object: once
    if (m_uvSpans.size() > 4096) m_uvSpans.clear();
    UvSpan& c = m_uvSpans[mesh];
    if (c.data != (const void*)mesh->uvs.data() || c.count != mesh->uvs.size()) {
        float u0 = mesh->uvs[0].x, u1 = u0, v0 = mesh->uvs[0].y, v1 = v0;
        for (const Vec2& uv : mesh->uvs) { u0 = std::min(u0, uv.x); u1 = std::max(u1, uv.x); v0 = std::min(v0, uv.y); v1 = std::max(v1, uv.y); }
        c.data = mesh->uvs.data();
        c.count = mesh->uvs.size();
        c.span = std::max(u1 - u0, v1 - v0);
        if (!(c.span > 1e-4f)) c.span = 1.0f;
    }
    return c.span * t;
}

void TextureStreamer::Use(const std::string& name, const Bounds& box, float uvScale) {
    if (!m_settings.on || name.empty() || box.IsEmpty()) return;
    Entry* e = Load(name);
    if (!e) return;
    if (e->lastUse != m_frame) { e->lastUse = m_frame; m_usedNames.push_back(name); }
    e->scene = true;
    // The box's point nearest the camera: a surface the camera is close to (a floor it stands on) counts as near.
    const Vec3 mn = box.Min(), mx = box.Max();
    tex::StreamInstance si;
    si.textureId = e->id;
    si.x = std::min(std::max(m_cam.x, mn.x), mx.x);
    si.y = std::min(std::max(m_cam.y, mn.y), mx.y);
    si.z = std::min(std::max(m_cam.z, mn.z), mx.z);
    const Vec3 size = box.Size();
    si.worldSize = std::max(std::max(size.x, size.y), std::max(size.z, 1e-4f));
    si.uvScale = uvScale > 0.0f ? uvScale : 1.0f;
    m_instances.push_back(si);
}

void TextureStreamer::Plan() {
    if (!m_settings.on) return;
    std::vector<tex::StreamTexture> list;
    std::vector<const std::string*> names;
    for (auto& kv : m_entries) {
        Entry& e = kv.second;
        if (!e.scene) continue;   // only ever asked for by name (particles, a custom surface's pictures): kept whole
        const bool used = e.lastUse == m_frame;
        if (!used && m_frame - e.lastUse <= (std::uint64_t)std::max(m_settings.forgetFrames, 0)) continue;   // out of sight a short while: kept
        if (used && !m_camOk) { m_want[kv.first] = 0; continue; }   // no perspective camera: whole
        tex::StreamTexture t;
        t.id = e.id;
        t.name = kv.first;
        t.width = e.width; t.height = e.height;
        t.mipCount = e.levels;
        t.bytesPerPixel = e.bytesPerPixel;
        list.push_back(t);
        names.push_back(&kv.first);
    }
    if (list.empty()) return;
    const tex::StreamPlan plan = m_planner.Plan(m_cam, list, m_instances, m_settings.plan);
    for (std::size_t i = 0; i < plan.requests.size() && i < names.size(); ++i) m_want[*names[i]] = plan.requests[i].mip;
    m_stats.deferred = (std::uint32_t)plan.deferred;
    m_stats.residentBytes = plan.residentBytes;
    m_stats.overBudget = plan.overBudget;
}

TextureStreamer::Entry* TextureStreamer::Load(const std::string& name) {
    if (name.empty()) return nullptr;
    {   // A BC6H / BC7 .dds read before: no picture asset exists for it (no CPU decoder), the file itself is the source.
        auto g = m_entries.find(name);
        if (g != m_entries.end() && g->second.gpuOnly) return &g->second;
    }
    const TextureAsset* a = textures::ForRender(name);
    if ((!a || !a->image.Valid()) && tex::IsDdsPath(name)) {
        tex::DdsImage dds;
        std::string why;
        if (!gputex::Source(name, &dds, &why) || !tex::DdsNeedsGpuDecode(dds.format) || dds.faces != 1) return nullptr;
        Entry& e = m_entries[name];
        if (e.id == 0) e.id = m_nextId++;
        e.gpuOnly = true;
        e.serial = 0;
        e.mip = -1;
        e.dds = true;
        e.ddsImage = std::move(dds);
        e.chain.reset();
        e.width = e.ddsImage.width; e.height = e.ddsImage.height;
        e.levels = e.ddsImage.Levels();
        e.bytesPerPixel = 1.0f;
        return &e;
    }
    if (!a || !a->image.Valid()) return nullptr;
    auto it = m_entries.find(name);
    if (it != m_entries.end() && it->second.serial == a->serial) return &it->second;
    Entry& e = m_entries[name];
    if (e.tex.Valid()) { m_sampling.erase(e.tex.id); m_dev.Destroy(e.tex); e.tex = {}; }
    if (e.id == 0) e.id = m_nextId++;
    e.serial = a->serial;
    e.mip = -1;
    e.sampling = TextureSamplingOf(*a);
    // The DDS data the OpenGL renderer would upload (a .dds file, or the compressed copy the import settings ask for).
    tex::DdsImage dds;
    std::string why;
    e.dds = gputex::Source(name, &dds, &why);
    if (e.dds && dds.faces == 6) {   // a cube map used as a picture: its +X face (CreateDdsCube makes the cube itself)
        const int lv = dds.Levels();
        dds.mips.resize((std::size_t)lv);
        dds.faces = 1;
    }
    if (e.dds && !dds.mips.empty()) {
        e.ddsImage = std::move(dds);
        e.chain.reset();
        e.width = e.ddsImage.width; e.height = e.ddsImage.height;
        e.levels = (int)e.ddsImage.mips.size();
        tex::BcFormat bc;
        e.bytesPerPixel = tex::DdsBcFormat(e.ddsImage.format, &bc) ? tex::BcBytesPerPixel(bc) : tex::DdsNeedsGpuDecode(e.ddsImage.format) ? 1.0f : 4.0f;
    } else {
        if (!why.empty()) Log::Warning("OkayRenderer: texture '", name, "': ", why, "; using the picture itself");
        e.dds = false;
        e.ddsImage = tex::DdsImage();
        // The picture's own levels (our gamma-correct chain, as the OpenGL renderer uploads; just level 0 with Mipmaps off).
        e.chain = a->SharedMips();
        e.width = a->image.Width(); e.height = a->image.Height();
        e.levels = e.chain ? (int)e.chain->size() : 1;
        e.bytesPerPixel = 4.0f;
    }
    if (e.levels < 1) e.levels = 1;
    return &e;
}

bool TextureStreamer::Make(Entry& e, int mip) {
    mip = std::min(std::max(mip, 0), e.levels - 1);
    TextureHandle t;
    int onDevice = 1;
    std::uint64_t bytes = 0;
    bool compressed = false;
    std::string note;
    const SamplerDesc sd = SamplerOf(e.sampling, false);
    if (e.dds) {
        TextureUpload up;
        std::string err;
        if (!PlanDdsUpload(e.ddsImage, m_dev.GetCaps(), mip, &up, &err)) { Log::Warning("OkayRenderer: DDS texture: ", err); return false; }
        t = CreateUploadTexture(m_dev, up, sd);
        onDevice = (int)up.levels.size();
        for (const auto& l : up.levels) bytes += l.size();
        compressed = up.compressed;
        note = up.note;
    } else {
        if (!e.chain || e.chain->empty()) return false;
        const std::vector<Image>& c = *e.chain;
        if (mip >= (int)c.size()) mip = (int)c.size() - 1;
        std::vector<TextureLevel> lv;
        for (std::size_t l = (std::size_t)mip; l < c.size(); ++l) {
            lv.push_back(TextureLevel{c[l].Data(), (std::uint32_t)((std::size_t)c[l].Width() * (std::size_t)c[l].Height() * 4u)});
            bytes += lv.back().bytes;
        }
        TextureDesc d;
        d.width = c[(std::size_t)mip].Width(); d.height = c[(std::size_t)mip].Height();
        d.sampler = sd;
        // The asset's chain is complete down to 1 x 1 (or one level): any tail of it is too.
        if ((int)lv.size() != optimize::FullMipCount(d.width, d.height)) lv.resize(1);
        t = m_dev.CreateTextureLevels(d, lv.data(), (int)lv.size());
        onDevice = (int)lv.size();
    }
    if (!t.Valid()) { Log::Warning("OkayRenderer: texture refused: ", m_dev.LastError()); return false; }
    if (e.tex.Valid()) { m_sampling.erase(e.tex.id); m_dev.Destroy(e.tex); }
    e.tex = t;
    e.mip = mip;
    e.compressed = compressed;
    e.note = note;
    TextureSampling ts = e.sampling;
    if (onDevice < 2) ts.mipmaps = false;
    m_sampling[t.id] = ts;
    ++m_stats.remade;
    m_stats.uploadedBytes += (float)bytes;
    return true;
}

TextureHandle TextureStreamer::Get(const std::string& name) {
    Entry* e = Load(name);
    if (!e) return {};
    e->lastGet = m_frame;
    int want = 0;
    if (m_settings.on && e->scene) {
        auto it = m_want.find(name);
        want = it != m_want.end() ? it->second : (e->mip >= 0 ? e->mip : 0);
    }
    want = std::min(std::max(want, 0), e->levels - 1);
    if (e->tex.Valid() && e->mip == want) return e->tex;
    Make(*e, want);   // on failure the texture it had (if any) stays
    return e->tex;
}

SamplerDesc TextureStreamer::SamplerFor(TextureHandle t, bool pixel) const {
    auto it = m_sampling.find(t.id);
    return SamplerOf(it != m_sampling.end() ? it->second : TextureSampling{}, pixel);
}

int TextureStreamer::ResidentMip(const std::string& name) const {
    auto it = m_entries.find(name);
    return it == m_entries.end() || !it->second.tex.Valid() ? -1 : it->second.mip;
}

std::string TextureStreamer::Describe(const std::string& name) const {
    auto it = m_entries.find(name);
    if (it == m_entries.end() || !it->second.tex.Valid()) return std::string();
    const Entry& e = it->second;
    if (!e.dds) return "RGBA8";
    if (e.compressed) return tex::DdsFormatName(e.ddsImage.format);
    return std::string("RGBA8 (from ") + tex::DdsFormatName(e.ddsImage.format) + (e.note.empty() ? ")" : "; " + e.note + ")");
}

const TextureStreamer::Stats& TextureStreamer::LastStats() {
    m_stats.textures = m_stats.partial = m_stats.compressed = 0;
    for (const auto& kv : m_entries) {
        if (!kv.second.tex.Valid()) continue;
        ++m_stats.textures;
        if (kv.second.mip > 0) ++m_stats.partial;
        if (kv.second.compressed) ++m_stats.compressed;
    }
    return m_stats;
}

} // namespace okr
} // namespace okay
