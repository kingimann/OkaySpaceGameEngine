// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's post-processing chain on okr::Device (PostPasses.hpp; docs/rendering/okay_renderer.md, "Stage 2").
// The steps, their order, target sizes and uniforms are rhi::PostChain::Apply's and rhi::BloomPass::Apply's (our own
// code, PostChain.cpp / BloomPass.cpp), so both chains draw the same picture; the effects' shaders are the same
// OkayShader surfaces (rhi::PostSources) in post.okayshader. One okr view per pass. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/PostPasses.hpp"

#include "okay/Core/Log.hpp"
#include "okay/Render/OkayRenderer/CameraEffects.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/TextureAsset.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace okay {
namespace okr {

struct PostPasses::Set {
    int w = 0, h = 0; bool hdr = false;
    RenderTargetHandle bA, bB, bC, bD;   // half and quarter size, the frame's format (bloom, depth of field)
    RenderTargetHandle ping[2];          // full size RGBA8
    RenderTargetHandle aoA, aoB;         // the depth image's size, RGBA8 (made when first needed)
    int dw = 0, dh = 0;
    // The horizon-based occlusion at full size (RGBA16F: occlusion, distance): this frame's, and per view two history
    // pictures (ping-pong).
    RenderTargetHandle hRaw, hHist[4][2];
    int hCur[4] = {0, 0, 0, 0};
    bool hValid[4] = {false, false, false, false};
    float hStrength[4] = {1, 1, 1, 1}, hPower[4] = {1, 1, 1, 1};   // what the resolve last used (lit applies them too)
    // The camera effects' targets, the frame's format, made when first used: the bloom's halvings and its built-up levels,
    // and two full-size pictures the effects before the uber pass write in turn (motion blur, the bloom's composite).
    RenderTargetHandle bl[camfx::kBloomLevels], up[camfx::kBloomLevels - 1], fx[2];
    RenderTargetHandle fl[2];            // the lens flare's two quarter-size pictures (bright, ghosts; blurred in turn)
    std::uint64_t lastUse = 0;
    /// Every target of the set (for destroying).
    std::vector<RenderTargetHandle*> All() {
        std::vector<RenderTargetHandle*> v = {&bA, &bB, &bC, &bD, &ping[0], &ping[1], &aoA, &aoB, &hRaw, &fx[0], &fx[1], &fl[0], &fl[1]};
        for (auto& h : hHist) for (RenderTargetHandle& t : h) v.push_back(&t);
        for (RenderTargetHandle& t : bl) v.push_back(&t);
        for (RenderTargetHandle& t : up) v.push_back(&t);
        return v;
    }
};

namespace {
constexpr int kMaxSets = 4;   // target sets kept (one per frame size and format; the oldest is forgotten)
}

PostPasses::PostPasses() = default;
PostPasses::~PostPasses() { Destroy(); }

bool PostPasses::Init(Device& dev) {
    Destroy();
    m_error.clear();
    const std::vector<rhi::PostSource>& src = rhi::PostSources();
    if (src.size() != (std::size_t)rhi::kPostProgCount) { m_error = "post sources: unexpected count"; return false; }
    for (const rhi::PostSource& s : src) {
        std::unique_ptr<PassProgram> p(new PassProgram());
        if (!p->Build(dev, "post", s.text)) {
            m_error = std::string(s.name) + ": " + p->Error();
            m_prog.clear();
            return false;
        }
        m_prog.push_back(std::move(p));
    }
    if (!m_quad.Make(dev)) { m_error = "post quad: " + dev.LastError(); m_prog.clear(); return false; }
    BuildCameraEffects(dev);   // an effect whose programs fail is skipped (the frame is complete without it)
    // The horizon-based occlusion's three passes; without them the old SSAO stays.
    for (int mode = 0; mode < 3; ++mode)
        if (!m_gtao[mode].Build(dev, "gtao", std::string(), {{"MODE", (float)mode}})) {
            Log::Warning("[OkayRenderer] horizon-based ambient occlusion: ", m_gtao[mode].Error(), " (the depth-only SSAO is used)");
            for (PassProgram& p : m_gtao) p.Destroy();
            break;
        }
    m_dev = &dev;
    return true;
}

void PostPasses::Destroy() {
    if (m_dev) {
        for (auto& s : m_sets)
            for (RenderTargetHandle* t : s->All()) if (t->Valid()) m_dev->Destroy(*t);
    }
    DestroyCameraEffects();
    m_sets.clear();
    m_prog.clear();
    for (PassProgram& p : m_gtao) p.Destroy();
    m_quad.Destroy();
    m_dev = nullptr;
}

TextureHandle PostPasses::Color(RenderTargetHandle rt) const { return m_dev ? m_dev->RenderTargetColor(rt) : TextureHandle{}; }

PostPasses::Set* PostPasses::EnsureSet(const PostTargets& t) {
    ++m_use;
    for (auto& s : m_sets)
        if (s->w == t.w && s->h == t.h && s->hdr == t.hdr) { s->lastUse = m_use; return s.get(); }
    if ((int)m_sets.size() >= kMaxSets) {
        std::size_t old = 0;
        for (std::size_t i = 1; i < m_sets.size(); ++i) if (m_sets[i]->lastUse < m_sets[old]->lastUse) old = i;
        for (RenderTargetHandle* h : m_sets[old]->All()) if (h->Valid()) m_dev->Destroy(*h);
        m_sets.erase(m_sets.begin() + (std::ptrdiff_t)old);
    }
    std::unique_ptr<Set> s(new Set());
    s->w = t.w; s->h = t.h; s->hdr = t.hdr; s->lastUse = m_use;
    const int hw = t.w / 2 > 0 ? t.w / 2 : 1, hh = t.h / 2 > 0 ? t.h / 2 : 1;
    const int qw = hw / 2 > 0 ? hw / 2 : 1, qh = hh / 2 > 0 ? hh / 2 : 1;
    auto make = [&](int w, int h, TextureFormat f) {
        RenderTargetDesc d;
        d.width = w; d.height = h; d.color = true; d.colorFormat = f; d.depth = false;
        return m_dev->CreateRenderTarget(d);
    };
    const TextureFormat ff = t.hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
    s->bA = make(hw, hh, ff); s->bB = make(hw, hh, ff);
    s->bC = make(qw, qh, ff); s->bD = make(qw, qh, ff);
    s->ping[0] = make(t.w, t.h, TextureFormat::RGBA8); s->ping[1] = make(t.w, t.h, TextureFormat::RGBA8);
    if (!s->bA.Valid() || !s->bB.Valid() || !s->bC.Valid() || !s->bD.Valid() || !s->ping[0].Valid() || !s->ping[1].Valid()) {
        m_error = "post targets: " + m_dev->LastError();
        for (RenderTargetHandle* h : {&s->bA, &s->bB, &s->bC, &s->bD, &s->ping[0], &s->ping[1]}) if (h->Valid()) m_dev->Destroy(*h);
        return nullptr;
    }
    m_sets.push_back(std::move(s));
    return m_sets.back().get();
}

bool PostPasses::EnsureAo(Set& s, int dw, int dh) {
    if (s.aoA.Valid() && s.dw == dw && s.dh == dh) return true;
    if (s.aoA.Valid()) m_dev->Destroy(s.aoA);
    if (s.aoB.Valid()) m_dev->Destroy(s.aoB);
    RenderTargetDesc d;
    d.width = dw; d.height = dh; d.color = true; d.depth = false;
    s.aoA = m_dev->CreateRenderTarget(d);
    s.aoB = m_dev->CreateRenderTarget(d);
    s.dw = dw; s.dh = dh;
    if (!s.aoA.Valid() || !s.aoB.Valid()) {
        if (s.aoA.Valid()) m_dev->Destroy(s.aoA);
        if (s.aoB.Valid()) m_dev->Destroy(s.aoB);
        s.aoA = s.aoB = RenderTargetHandle{};
        s.dw = s.dh = 0;
        return false;
    }
    return true;
}

void PostPasses::Pass(std::uint16_t& view, RenderTargetHandle dst, int w, int h, int prog, std::initializer_list<Bind> tex,
                      RenderState::Blend blend) {
    PassProgram& p = *m_prog[(std::size_t)prog];
    for (const Bind& b : tex) {
        SamplerDesc sd;
        sd.clamp = true;
        sd.linear = !b.nearest;
        p.Texture(b.name, b.tex, sd);
    }
    PassOn(view, dst, w, h, p, blend);
}

void PostPasses::PassOn(std::uint16_t& view, RenderTargetHandle dst, int w, int h, PassProgram& p, RenderState::Blend blend) {
    ViewDesc v;
    v.target = dst;
    v.width = w; v.height = h;
    m_dev->SetView(view, v);
    // The passes read v = 0 at the bottom row (OpenGL's way); where a target's row 0 is its top, the host flips it.
    p.Uniform4("u_uvFlip", m_dev->GetCaps().originBottomLeft ? 0.0f : 1.0f, 0.0f, 0.0f, 0.0f);
    p.Uniform4("u_time", 0.0f, 0.0f, 0.0f, 0.0f);
    m_quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    st.blend = blend;
    p.Submit(view, st);
    ++view;
    ++m_lastPasses;
}

TextureHandle PostPasses::HorizonAo(int w, int h, bool hdr, int slot, float& strength, float& power) const {
    if (slot < 0 || slot >= 4) return {};
    for (const auto& s : m_sets) {
        if (s->w != w || s->h != h || s->hdr != hdr || !s->hValid[slot]) continue;
        strength = s->hStrength[slot];
        power = s->hPower[slot];
        return Color(s->hHist[slot][s->hCur[slot]]);
    }
    return {};
}

void PostPasses::ResetAoHistory(int slot) {
    if (slot < 0 || slot >= 4) return;
    for (auto& s : m_sets) s->hValid[slot] = false;
}

bool PostPasses::RecordHorizonAo(std::uint16_t& view, const PostTargets& t, Set& s, float radius, float strength, float power) {
    if (!t.motion.Valid() || !t.surface.Valid() || !m_gtao[0].Valid() || t.slot < 0 || t.slot >= 4) return false;
    RenderTargetDesc d;
    d.width = t.w; d.height = t.h; d.colorFormat = TextureFormat::RGBA16F; d.depth = false;
    if (!s.hRaw.Valid()) s.hRaw = m_dev->CreateRenderTarget(d);
    for (RenderTargetHandle& h : s.hHist[t.slot]) if (!h.Valid()) h = m_dev->CreateRenderTarget(d);
    if (!s.hRaw.Valid() || !s.hHist[t.slot][0].Valid() || !s.hHist[t.slot][1].Valid()) return false;
    const int prev = s.hCur[t.slot];
    const int cur = prev ^ 1;
    s.hCur[t.slot] = cur;
    // The slices turn by the golden ratio's fraction each frame: the history sees every angle within a few frames.
    const double g = (double)(t.frameNumber % 1024u) * 0.6180339887;
    const float turn = (float)(g - std::floor(g));
    for (PassProgram& p : m_gtao) {
        p.Uniform("u_aoInvViewProj", t.invViewProj.m);
        p.Uniform4("u_aoEye", t.eye.x, t.eye.y, t.eye.z, (float)t.w / (float)t.h);
        p.Uniform4("u_aoParams", radius, t.focalHalf, turn, s.hValid[t.slot] ? 0.9f : 0.0f);
        p.Uniform4("u_aoTexel", 1.0f / (float)t.w, 1.0f / (float)t.h, strength, power);
        p.Uniform("u_aoViewProj", t.viewProj.m);
        p.Uniform4("u_aoContact", t.contact[0], t.contact[1], t.contact[2], t.contact[3]);
    }
    auto bindIn = [&](PassProgram& p) {
        SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
        p.Texture("motion", t.motion, nearest);
        p.Texture("surface", t.surface, nearest);
    };
    SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
    SamplerDesc linear; linear.clamp = true;
    bindIn(m_gtao[0]);
    PassOn(view, s.hRaw, t.w, t.h, m_gtao[0], RenderState::Blend::None);
    bindIn(m_gtao[1]);
    m_gtao[1].Texture("ao", Color(s.hRaw), nearest);
    m_gtao[1].Texture("hist", Color(s.hHist[t.slot][prev]), linear);
    PassOn(view, s.hHist[t.slot][cur], t.w, t.h, m_gtao[1], RenderState::Blend::None);
    if (m_aoToFrame) {   // else lit.okayshader applied last frame's to the ambient light only (SetAoToFrame)
        bindIn(m_gtao[2]);
        m_gtao[2].Texture("ao", Color(s.hHist[t.slot][cur]), nearest);
        PassOn(view, t.frame, t.w, t.h, m_gtao[2], RenderState::Blend::Multiply);
    }
    s.hValid[t.slot] = true;
    s.hStrength[t.slot] = strength;
    s.hPower[t.slot] = power;
    return true;
}

void PostPasses::RecordAo(std::uint16_t& view, const PostTargets& t, Set& s, float radius, float strength, float power,
                          float depthFar) {
    m_lastHorizon = RecordHorizonAo(view, t, s, radius, strength, power);
    if (m_lastHorizon) return;
    const float dw = (float)s.dw, dh = (float)s.dh;
    PassProgram& ao = *m_prog[rhi::kPostAo];
    ao.Prop("texel", 1.0f / dw, 1.0f / dh); ao.Prop("radius", radius); ao.Prop("far", depthFar);
    Pass(view, s.aoA, s.dw, s.dh, rhi::kPostAo, {{"depth", t.depth, true}});
    PassProgram& blur = *m_prog[rhi::kPostBlur];
    blur.Prop("dir", 1.0f / dw, 0.0f);
    Pass(view, s.aoB, s.dw, s.dh, rhi::kPostBlur, {{"src", Color(s.aoA), false}});
    blur.Prop("dir", 0.0f, 1.0f / dh);
    Pass(view, s.aoA, s.dw, s.dh, rhi::kPostBlur, {{"src", Color(s.aoB), false}});
    PassProgram& apply = *m_prog[rhi::kPostAoApply];
    apply.Prop("strength", strength > 1.0f ? 1.0f : strength); apply.Prop("power", power);
    Pass(view, t.frame, t.w, t.h, rhi::kPostAoApply, {{"ao", Color(s.aoA), false}}, RenderState::Blend::Multiply);
}

std::uint16_t PostPasses::ApplyAo(std::uint16_t firstView, const PostTargets& t, float radius, float strength, float power,
                                  float depthFar) {
    m_lastPasses = 0;
    m_lastHorizon = false;
    const bool horizon = t.motion.Valid() && t.surface.Valid() && m_gtao[0].Valid();
    if (!m_dev || !t.frame.Valid() || t.w <= 0 || t.h <= 0) return firstView;
    if (!horizon && (!t.depth.Valid() || t.dw <= 0 || t.dh <= 0)) return firstView;
    Set* s = EnsureSet(t);
    if (!s || (!horizon && !EnsureAo(*s, t.dw, t.dh))) return firstView;
    std::uint16_t view = firstView;
    RecordAo(view, t, *s, radius, strength, power, depthFar);
    return view;
}

std::uint16_t PostPasses::ApplyBloom(std::uint16_t firstView, const PostTargets& t, float threshold, float intensity) {
    m_lastPasses = 0;
    if (!m_dev || !t.frame.Valid() || t.w <= 0 || t.h <= 0) return firstView;
    Set* sp = EnsureSet(t);
    if (!sp) return firstView;
    Set& s = *sp;
    const int hw = t.w / 2 > 0 ? t.w / 2 : 1, hh = t.h / 2 > 0 ? t.h / 2 : 1;
    std::uint16_t view = firstView;
    m_prog[rhi::kPostBright]->Prop("thresh", threshold);
    Pass(view, s.bA, hw, hh, rhi::kPostBright, {{"src", Color(t.frame), false}});
    PassProgram& blur = *m_prog[rhi::kPostBlur];
    for (int it = 0; it < 2; ++it) {
        blur.Prop("dir", 1.0f / (float)hw, 0.0f);
        Pass(view, s.bB, hw, hh, rhi::kPostBlur, {{"src", Color(s.bA), false}});
        blur.Prop("dir", 0.0f, 1.0f / (float)hh);
        Pass(view, s.bA, hw, hh, rhi::kPostBlur, {{"src", Color(s.bB), false}});
    }
    m_prog[rhi::kPostAdd]->Prop("strength", intensity);
    Pass(view, t.frame, t.w, t.h, rhi::kPostAdd, {{"src", Color(s.bA), false}}, RenderState::Blend::Sum);
    return view;
}

// ---- camera effects ----------------------------------------------------------------------------------------------------
bool PostPasses::BuildCameraEffects(Device& dev) {
    DestroyCameraEffects();
    m_fxDev = &dev;
    bool ok = true;
    for (int m = 0; m < 4; ++m) ok = m_bloom[m].Build(dev, "bloom", std::string(), {{"MODE", (float)m}}) && ok;
    for (int m = 0; m < 2; ++m) ok = m_bokeh[m].Build(dev, "bokeh", std::string(), {{"MODE", (float)m}}) && ok;
    ok = m_motionBlur.Build(dev, "motionblur") && ok;
    ok = m_finish.Build(dev, "finish") && ok;
    for (int m = 0; m < 3; ++m) ok = m_flare[m].Build(dev, "flare", std::string(), {{"MODE", (float)m}}) && ok;
    if (!ok) Log::Warning("[OkayRenderer] camera effects: a program did not build (that effect is skipped)");
    // Automatic exposure needs compute: three compute passes and the apply pass that reads their buffer.
    ShaderTarget target;
    std::string src, path;
    if (dev.GetComputeCaps().compute && ShaderTargetFor(dev.GetCaps().backend, target) && EngineShaderSource("exposure", src, &path) &&
        m_aeApply.Build(dev, "exposure_apply")) {
        static const char* const kNames[6] = {"tiles", "tilesIn", "hist", "histIn", "stateIn", "stateOut"};
        for (int mode = 0; mode < 3; ++mode) {
            oshader::ProgramOptions o;
            o.defines = {{"MODE", (float)mode}};
            o.spirv = target == ShaderTarget::Spirv;   // the exporter's precompile options (its cache key)
            const ProgramBinaries b = BuildProgram(src, o, target, path.empty() ? "exposure.okayshader (built in)" : path);
            if (!b.ok) { Log::Warning("[OkayRenderer] automatic exposure: ", b.error); break; }
            m_ae[mode] = dev.CreateComputeProgram(ToComputeProgramDesc(b));
            for (int k = 0; k < 6; ++k) m_aeStage[mode][k] = -1;
            for (const oshader::ProgramBuffer& pb : b.info.buffers)
                for (int k = 0; k < 6; ++k) if (pb.name == kNames[k]) m_aeStage[mode][k] = pb.stage;
        }
        const std::uint32_t tileRecords = (std::uint32_t)(camfx::kTilesX * camfx::kTilesY * camfx::kBins);
        m_aeTiles = dev.CreateComputeBuffer(tileRecords);
        m_aeHist = dev.CreateComputeBuffer((std::uint32_t)camfx::kBins);
        const float zero[4] = {0, 0, 0, 0};
        for (auto& pair : m_aeState) for (ComputeBufferHandle& b : pair) b = dev.CreateComputeBuffer(1, zero);
        for (ComputeBufferHandle& b : m_aeDummy) b = dev.CreateComputeBuffer(1, zero);
        if (!m_ae[0].Valid() || !m_ae[1].Valid() || !m_ae[2].Valid() || !m_aeTiles.Valid() || !m_aeHist.Valid()) {
            Log::Warning("[OkayRenderer] automatic exposure: ", dev.LastError(), " (off)");
            for (ProgramHandle& p : m_ae) { dev.Destroy(p); p = ProgramHandle{}; }
        }
    }
    return ok;
}

void PostPasses::DestroyCameraEffects() {
    for (PassProgram& p : m_bloom) p.Destroy();
    for (PassProgram& p : m_bokeh) p.Destroy();
    m_motionBlur.Destroy();
    m_finish.Destroy();
    m_aeApply.Destroy();
    for (PassProgram& p : m_flare) p.Destroy();
    if (m_fxDev) {
        for (ProgramHandle& p : m_ae) if (p.Valid()) m_fxDev->Destroy(p);
        if (m_aeTiles.Valid()) m_fxDev->Destroy(m_aeTiles);
        if (m_aeHist.Valid()) m_fxDev->Destroy(m_aeHist);
        for (auto& pair : m_aeState) for (ComputeBufferHandle& b : pair) if (b.Valid()) m_fxDev->Destroy(b);
        for (ComputeBufferHandle& b : m_aeDummy) if (b.Valid()) m_fxDev->Destroy(b);
        if (m_lutTex.Valid()) m_fxDev->Destroy(m_lutTex);
    }
    for (ProgramHandle& p : m_ae) p = ProgramHandle{};
    m_aeTiles = m_aeHist = ComputeBufferHandle{};
    for (auto& pair : m_aeState) for (ComputeBufferHandle& b : pair) b = ComputeBufferHandle{};
    for (ComputeBufferHandle& b : m_aeDummy) b = ComputeBufferHandle{};
    for (bool& v : m_aeValid) v = false;
    m_lutTex = TextureHandle{};
    m_lutName.clear();
    m_lutSize = 0;
    m_fxDev = nullptr;
}

std::uint32_t PostPasses::CameraEffectsUnboundDraws() const {
    std::uint32_t n = m_motionBlur.UnboundDraws() + m_finish.UnboundDraws() + m_aeApply.UnboundDraws();
    for (const PassProgram& p : m_bloom) n += p.UnboundDraws();
    for (const PassProgram& p : m_bokeh) n += p.UnboundDraws();
    for (const PassProgram& p : m_flare) n += p.UnboundDraws();
    return n;
}

void PostPasses::ResetExposure(int slot) {
    if (slot >= 0 && slot < 4) m_aeValid[slot] = false;
}

bool PostPasses::EnsureCameraTargets(Set& s, bool bloom, bool fx, bool flare) {
    const TextureFormat ff = s.hdr ? TextureFormat::RGBA16F : TextureFormat::RGBA8;
    auto make = [&](RenderTargetHandle& h, int w, int ht) {
        if (h.Valid()) return true;
        RenderTargetDesc d;
        d.width = std::max(w, 1); d.height = std::max(ht, 1); d.color = true; d.colorFormat = ff; d.depth = false;
        h = m_dev->CreateRenderTarget(d);
        return h.Valid();
    };
    bool ok = true;
    if (bloom)
        for (int i = 0; i < camfx::kBloomLevels; ++i) {
            ok = make(s.bl[i], s.w >> (i + 1), s.h >> (i + 1)) && ok;
            if (i < camfx::kBloomLevels - 1) ok = make(s.up[i], s.w >> (i + 1), s.h >> (i + 1)) && ok;
        }
    if (fx) { ok = make(s.fx[0], s.w, s.h) && ok; ok = make(s.fx[1], s.w, s.h) && ok; }
    if (flare) { ok = make(s.fl[0], s.w / 4, s.h / 4) && ok; ok = make(s.fl[1], s.w / 4, s.h / 4) && ok; }
    if (!ok) m_error = "camera effect targets: " + m_dev->LastError();
    return ok;
}

bool PostPasses::EnsureLut(const std::string& name) {
    if (name == m_lutName) return m_lutSize > 0;
    m_lutName = name;
    m_lutError.clear();
    if (m_lutTex.Valid()) { m_dev->Destroy(m_lutTex); m_lutTex = TextureHandle{}; }
    m_lutSize = 0;
    camfx::Lut3D lut;
    const std::string ext = name.size() > 5 ? name.substr(name.size() - 5) : std::string();
    if (ext == ".cube" || ext == ".CUBE") {
        std::ifstream f(name, std::ios::binary);
        if (!f) { m_lutError = "cannot read " + name; Log::Warning("[OkayRenderer] look-up table: ", m_lutError); return false; }
        std::ostringstream ss;
        ss << f.rdbuf();
        if (!camfx::ParseCubeLut(ss.str(), lut, &m_lutError)) { Log::Warning("[OkayRenderer] look-up table ", name, ": ", m_lutError); return false; }
    } else {
        const TextureAsset* a = textures::ForRender(name);
        if (!a || !a->image.Valid() || !camfx::LutFromStrip(a->image.Data(), a->image.Width(), a->image.Height(), lut)) {
            m_lutError = "not a picture N x N wide and N tall: " + name;
            Log::Warning("[OkayRenderer] look-up table: ", m_lutError);
            return false;
        }
    }
    const std::vector<std::uint8_t> strip = camfx::LutStrip(lut);
    TextureDesc d;
    d.width = lut.size * lut.size; d.height = lut.size; d.format = TextureFormat::RGBA8;
    d.sampler.clamp = true; d.sampler.linear = true;
    m_lutTex = m_dev->CreateTexture(d, strip.data());
    if (!m_lutTex.Valid()) { m_lutError = m_dev->LastError(); return false; }
    m_lutSize = lut.size;
    return true;
}

bool PostPasses::RecordAutoExposure(std::uint16_t& view, const PostTargets& t, const rhi::PostChainSettings& ps) {
    if (!m_ae[0].Valid() || !m_ae[1].Valid() || !m_ae[2].Valid() || !m_aeApply.Valid()) return false;
    const int slot = std::min(std::max(t.slot, 0), 3);
    const int prev = m_aeCur[slot], cur = prev ^ 1;
    if (!m_aeState[slot][0].Valid() || !m_aeState[slot][1].Valid()) return false;
    const float grid[4] = {(float)camfx::kTilesX, (float)camfx::kTilesY, (float)camfx::kBins, (float)camfx::kTileSamples};
    const float range[4] = {camfx::kMinLog2, camfx::kMaxLog2, camfx::kLowShare, camfx::kHighShare};
    const float ae[4] = {std::max(t.dt, 0.0f), std::max(ps.adaptationSpeed, 0.0f), ps.exposureCompensation, m_aeValid[slot] ? 0.0f : 1.0f};
    for (int mode = 0; mode < 3; ++mode) {
        const ProgramHandle p = m_ae[mode];
        auto set = [&](const char* n, const float* v) { const UniformHandle u = m_dev->FindUniform(p, n); if (u.Valid()) m_dev->SetUniform(u, v); };
        set("u_aeGrid", grid); set("u_aeRange", range); set("u_ae", ae);
        auto buf = [&](int k, ComputeBufferHandle b, BufferAccess a) { if (m_aeStage[mode][k] >= 0) m_dev->SetComputeBuffer((std::uint8_t)m_aeStage[mode][k], b, a); };
        // Every buffer the program declares gets a stage; the ones this mode does not use get a small buffer of their own,
        // so no buffer is bound for reading and writing in one dispatch (Direct3D 11 refuses that).
        buf(0, mode == 0 ? m_aeTiles : m_aeDummy[0], BufferAccess::Write);
        buf(1, mode == 1 ? m_aeTiles : m_aeDummy[1], BufferAccess::Read);
        buf(2, mode == 1 ? m_aeHist : m_aeDummy[2], BufferAccess::Write);
        buf(3, mode == 2 ? m_aeHist : m_aeDummy[3], BufferAccess::Read);
        buf(4, mode == 2 ? m_aeState[slot][prev] : m_aeDummy[4], BufferAccess::Read);
        buf(5, mode == 2 ? m_aeState[slot][cur] : m_aeDummy[5], BufferAccess::Write);
        if (mode == 0) {
            SamplerDesc lin; lin.clamp = true; lin.linear = true;
            m_dev->SetTexture(0, m_dev->FindUniform(p, "s_frame"), Color(t.frame), lin);
        }
        const std::uint32_t n = mode == 0 ? (std::uint32_t)(camfx::kTilesX * camfx::kTilesY * camfx::kBins) : mode == 1 ? (std::uint32_t)camfx::kBins : 1u;
        m_dev->Dispatch(view, p, (n + 63) / 64);
        ++view;
        ++m_lastPasses;
    }
    m_aeApply.Buffer("state", m_aeState[slot][cur]);
    PassOn(view, t.frame, t.w, t.h, m_aeApply, RenderState::Blend::Multiply);
    m_aeCur[slot] = cur;
    m_aeValid[slot] = true;
    return true;
}

// Lens flare (flare.okayshader; CameraEffects.hpp "lens flare"): the bright parts to quarter size, the ghosts and the halo
// from them, two rounds of the chain's gaussian blur (rhi::PostSources' "post blur", as the old glow), then the composite
// with the sun's star. Every pass binds all three of the program's textures right before its own submit.
void PostPasses::RecordLensFlare(std::uint16_t& view, const PostTargets& t, const rhi::PostChainSettings& ps, Set& s,
                                 TextureHandle frame, RenderTargetHandle dst) {
    SamplerDesc lin; lin.clamp = true; lin.linear = true;
    SamplerDesc nearest; nearest.clamp = true; nearest.linear = false;
    const int qw = std::max(t.w / 4, 1), qh = std::max(t.h / 4, 1);
    const float aspect = (float)t.w / (float)t.h;
    const bool haveDepth = t.depth.Valid() && t.dw > 0 && t.dh > 0;
    auto bindAll = [&](PassProgram& p, TextureHandle src, TextureHandle flare, TextureHandle depth) {
        p.Texture("src", src, lin);
        p.Texture("flare", flare, lin);
        p.Texture("depth", depth, nearest);
    };
    // MODE 0: the light above the threshold, to quarter size (four bilinear reads one texel of the frame off the centre).
    m_flare[0].Uniform4("u_flare", 1.0f / (float)t.w, 1.0f / (float)t.h,
                        t.hdr ? camfx::kFlareThresholdHdr : camfx::kFlareThresholdLdr, aspect);
    bindAll(m_flare[0], frame, frame, haveDepth ? t.depth : frame);
    PassOn(view, s.fl[0], qw, qh, m_flare[0], RenderState::Blend::None);
    // The chain's gaussian (two quarter texels a tap apart) before the ghosts (a copy smaller than its source would skip
    // texels) and after them (soft ghosts, the halo's reads joined into a ring).
    PassProgram& blur = *m_prog[rhi::kPostBlur];
    blur.Prop("dir", 2.0f / (float)qw, 0.0f);
    Pass(view, s.fl[1], qw, qh, rhi::kPostBlur, {{"src", Color(s.fl[0]), false}});
    blur.Prop("dir", 0.0f, 2.0f / (float)qh);
    Pass(view, s.fl[0], qw, qh, rhi::kPostBlur, {{"src", Color(s.fl[1]), false}});
    // MODE 1: the ghosts and the halo (fl[0] -> fl[1]), then blurred again (into fl[0]).
    m_flare[1].Uniform4("u_flare", 1.0f / (float)qw, 1.0f / (float)qh, 0.0f, aspect);
    bindAll(m_flare[1], Color(s.fl[0]), Color(s.fl[0]), haveDepth ? t.depth : Color(s.fl[0]));
    PassOn(view, s.fl[1], qw, qh, m_flare[1], RenderState::Blend::None);
    blur.Prop("dir", 2.0f / (float)qw, 0.0f);
    Pass(view, s.fl[0], qw, qh, rhi::kPostBlur, {{"src", Color(s.fl[1]), false}});
    blur.Prop("dir", 0.0f, 2.0f / (float)qh);
    Pass(view, s.fl[1], qw, qh, rhi::kPostBlur, {{"src", Color(s.fl[0]), false}});
    // MODE 2: the composite and the sun's star (its visibility from the depth picture; without one, no star).
    const bool star = t.sunStar && haveDepth && t.sunFade > 0.0f;
    m_flare[2].Uniform4("u_flare", 1.0f / (float)t.w, 1.0f / (float)t.h, ps.lensFlare, aspect);
    m_flare[2].Uniform4("u_flareSun", t.sunUv[0], t.sunUv[1], std::max(t.sunRadius, 1e-4f),
                        star ? camfx::kFlareSunStar * ps.lensFlare * t.sunFade : 0.0f);
    m_flare[2].Uniform4("u_flareSunColor", t.sunLight[0], t.sunLight[1], t.sunLight[2], 0.0f);
    bindAll(m_flare[2], frame, Color(s.fl[1]), haveDepth ? t.depth : frame);
    PassOn(view, dst, t.w, t.h, m_flare[2], RenderState::Blend::None);
    m_lastFx.lensFlare = true;
    m_lastFx.sunStar = star;
}

std::uint16_t PostPasses::Apply(std::uint16_t firstView, const PostTargets& t, const rhi::PostChainSettings& ps) {
    m_lastPasses = 0;
    m_lastHorizon = false;
    m_lastFx = CameraEffectsRan{};
    if (!m_dev || !t.frame.Valid() || !t.out.Valid() || t.w <= 0 || t.h <= 0) { m_error = "post: nothing to work on"; return firstView; }
    Set* sp = EnsureSet(t);
    if (!sp) return firstView;
    Set& s = *sp;
    const bool haveDepth = t.depth.Valid() && t.dw > 0 && t.dh > 0;
    const bool horizon = t.motion.Valid() && t.surface.Valid() && m_gtao[0].Valid();
    const bool aoOn = ps.ao && (horizon || (haveDepth && EnsureAo(s, t.dw, t.dh)));
    const bool dofOn = ps.dof && haveDepth;
    // The camera effects this frame (each also needs its programs).
    const bool aeOn = ps.autoExposure && t.camera.autoExposure && m_ae[0].Valid();
    const bool mbOn = ps.motionBlur && t.camera.motionBlur && t.velocity.Valid() && m_motionBlur.Valid() && ps.motionShutter > 0.0f;
    const bool pbOn = ps.bloom && t.camera.physicalBloom && m_bloom[0].Valid() && m_bloom[1].Valid() && m_bloom[2].Valid() && m_bloom[3].Valid();
    const bool bokehOn = dofOn && t.camera.bokeh && m_bokeh[0].Valid() && m_bokeh[1].Valid();
    const bool lutOn = !ps.lut.empty() && t.camera.lut && ps.lutStrength > 0.0f && m_finish.Valid() && EnsureLut(ps.lut);
    const bool grainOn = ps.grain > 0.0f && t.camera.filmGrain && m_finish.Valid();
    const bool flareOn = ps.lensFlare > 0.0f && t.camera.lensFlare && m_flare[0].Valid() && m_flare[1].Valid() && m_flare[2].Valid();
    if ((mbOn || pbOn || flareOn) && !EnsureCameraTargets(s, pbOn, true, flareOn)) return firstView;
    std::uint16_t view = firstView;
    TextureHandle frame = Color(t.frame);
    // 1) ambient occlusion, multiplied onto the frame
    if (aoOn) RecordAo(view, t, s, ps.aoRadius, ps.aoStrength, ps.aoPower, ps.depthFar);
    // 1b) automatic exposure, multiplied onto the frame (before anything spreads its light)
    if (aeOn) m_lastFx.autoExposure = RecordAutoExposure(view, t, ps);
    // 1c) motion blur, into the first of the two full-size pictures
    int fxNext = 0;
    if (mbOn) {
        if (t.beforeMotionBlur) view = t.beforeMotionBlur(view);   // the water's own motion (SceneRenderer), after the AO
        SamplerDesc lin; lin.clamp = true; lin.linear = true;
        SamplerDesc nearest; nearest.clamp = true; nearest.linear = false;
        m_motionBlur.Texture("frame", frame, lin);
        m_motionBlur.Texture("motion", t.velocity, nearest);
        m_motionBlur.Uniform4("u_mb", ps.motionShutter, camfx::kMotionMaxPixels, (float)t.w, (float)t.h);
        PassOn(view, s.fx[fxNext], t.w, t.h, m_motionBlur, RenderState::Blend::None);
        frame = Color(s.fx[fxNext]);
        fxNext ^= 1;
        m_lastFx.motionBlur = true;
    }
    // 2) bloom: the physically based chain (halvings, built back up, a share of the frame replaced), or the old glow:
    //    bright pass to half size, blur, down to quarter, blur (the uber pass adds both levels)
    const int hwI = t.w / 2 > 0 ? t.w / 2 : 1, hhI = t.h / 2 > 0 ? t.h / 2 : 1;
    const int qwI = hwI / 2 > 0 ? hwI / 2 : 1, qhI = hhI / 2 > 0 ? hhI / 2 : 1;
    const float hw = (float)hwI, hh = (float)hhI, qw = (float)qwI, qh = (float)qhI;
    if (pbOn) {
        SamplerDesc lin; lin.clamp = true; lin.linear = true;
        const int L = camfx::kBloomLevels;
        auto lw = [&](int i) { return std::max(t.w >> (i + 1), 1); };
        auto lh = [&](int i) { return std::max(t.h >> (i + 1), 1); };
        TextureHandle srcTex = frame;
        int sw = t.w, sh = t.h;
        for (int i = 0; i < L; ++i) {
            PassProgram& p = m_bloom[i == 0 ? 0 : 1];
            p.Texture("src", srcTex, lin);
            p.Texture("own", srcTex, lin);   // not read by the halvings; bound so no slot is left empty
            p.Uniform4("u_bloom", 1.0f / (float)sw, 1.0f / (float)sh, 0.0f, 0.0f);
            PassOn(view, s.bl[i], lw(i), lh(i), p, RenderState::Blend::None);
            srcTex = Color(s.bl[i]); sw = lw(i); sh = lh(i);
        }
        for (int i = L - 2; i >= 0; --i) {
            const TextureHandle smaller = i == L - 2 ? Color(s.bl[L - 1]) : Color(s.up[i + 1]);
            m_bloom[2].Texture("src", smaller, lin);
            m_bloom[2].Texture("own", Color(s.bl[i]), lin);
            m_bloom[2].Uniform4("u_bloom", 1.0f / (float)lw(i + 1), 1.0f / (float)lh(i + 1), 0.0f, 0.0f);
            PassOn(view, s.up[i], lw(i), lh(i), m_bloom[2], RenderState::Blend::None);
        }
        m_bloom[3].Texture("src", frame, lin);
        m_bloom[3].Texture("own", Color(s.up[0]), lin);
        m_bloom[3].Uniform4("u_bloom", 0.0f, 0.0f, camfx::BloomStrength(ps.bloomIntensity), (float)L);
        PassOn(view, s.fx[fxNext], t.w, t.h, m_bloom[3], RenderState::Blend::None);
        frame = Color(s.fx[fxNext]);
        fxNext ^= 1;
        m_lastFx.physicalBloom = true;
    } else if (ps.bloom) {
        PassProgram& down = *m_prog[rhi::kPostDown];
        PassProgram& blur = *m_prog[rhi::kPostBlur];
        down.Prop("texel", 1.0f / (float)t.w, 1.0f / (float)t.h); down.Prop("thresh", ps.bloomThreshold);
        down.Prop("radius", 1.0f); down.Prop("soft", ps.bloomSoftness);
        Pass(view, s.bA, hwI, hhI, rhi::kPostDown, {{"src", frame, false}});
        for (int it = 0; it < 2; ++it) {
            blur.Prop("dir", ps.bloomRadius / hw, 0.0f);
            Pass(view, s.bB, hwI, hhI, rhi::kPostBlur, {{"src", Color(s.bA), false}});
            blur.Prop("dir", 0.0f, ps.bloomRadius / hh);
            Pass(view, s.bA, hwI, hhI, rhi::kPostBlur, {{"src", Color(s.bB), false}});
        }
        down.Prop("texel", 1.0f / hw, 1.0f / hh); down.Prop("thresh", 0.0f); down.Prop("radius", 1.0f); down.Prop("soft", 0.0f);
        Pass(view, s.bC, qwI, qhI, rhi::kPostDown, {{"src", Color(s.bA), false}});
        for (int it = 0; it < 2; ++it) {
            blur.Prop("dir", ps.bloomRadius * 1.5f / qw, 0.0f);
            Pass(view, s.bD, qwI, qhI, rhi::kPostBlur, {{"src", Color(s.bC), false}});
            blur.Prop("dir", 0.0f, ps.bloomRadius * 1.5f / qh);
            Pass(view, s.bC, qwI, qhI, rhi::kPostBlur, {{"src", Color(s.bD), false}});
        }
    }
    // 2b) lens flare (round 9): ghosts and the halo of the bright parts, and the sun's star, added in the frame's light
    //     before the tone curve, into the next full-size picture
    if (flareOn) {
        RecordLensFlare(view, t, ps, s, frame, s.fx[fxNext]);
        frame = Color(s.fx[fxNext]);
        fxNext ^= 1;
    }
    const bool oldBloom = ps.bloom && !pbOn;
    // 3) exposure, bloom composite, tone curve, grading, vignette -> out, or a ping target when more passes follow
    int after = (dofOn ? 1 : 0) + (lutOn || grainOn ? 1 : 0) + (ps.edgeSmooth ? 1 : 0);
    int ping = 0;
    auto next = [&]() -> RenderTargetHandle {
        if (after == 0) return t.out;
        --after;
        const RenderTargetHandle r = s.ping[ping];
        ping ^= 1;
        return r;
    };
    RenderTargetHandle cur = next();
    {
        PassProgram& u = *m_prog[rhi::kPostUber];
        u.Prop("exposure", ps.exposure); u.Prop("linearIn", ps.linearIn ? 1.0f : 0.0f); u.Prop("tonemap", (float)ps.tonemap);
        u.Prop("bloomOn", oldBloom ? 1.0f : 0.0f); u.Prop("bloomIntensity", ps.bloomIntensity);
        u.Prop("gradeOn", ps.grade ? 1.0f : 0.0f); u.Prop("temperature", ps.temperature); u.Prop("tint", ps.tint);
        u.Prop("saturation", ps.saturation); u.Prop("contrast", ps.contrast);
        u.Prop("lift", ps.lift[0], ps.lift[1], ps.lift[2]); u.Prop("gammaAdj", ps.gamma[0], ps.gamma[1], ps.gamma[2]);
        u.Prop("gain", ps.gain[0], ps.gain[1], ps.gain[2]);
        u.Prop("vignette", ps.vignette > 1.0f ? 1.0f : ps.vignette); u.Prop("vignetteSmooth", ps.vignetteSmooth);
        u.Prop("aspect", (float)t.w / (float)t.h);
        // Without the old bloom its two pictures are not read; the frame stands in so no sampler is left unbound.
        Pass(view, cur, t.w, t.h, rhi::kPostUber, {{"src", frame, false},
             {"bloomA", oldBloom ? Color(s.bA) : frame, false}, {"bloomC", oldBloom ? Color(s.bC) : frame, false}});
    }
    // 4) depth of field: a premultiplied half-size copy, then the bokeh gather and its composite (the lens or the focus
    //    range), or the old two rgba blur rounds mixed in by the circle of confusion
    if (dofOn) {
        Pass(view, s.bA, hwI, hhI, rhi::kPostDofCopy, {{"src", Color(cur), false}});
        const RenderTargetHandle dst = next();
        if (bokehOn) {
            SamplerDesc lin; lin.clamp = true; lin.linear = true;
            SamplerDesc nearest; nearest.clamp = true; nearest.linear = false;
            const bool lens = ps.dofFStop > 0.0f;
            const float maxCoc = std::max(12.0f, (float)t.h * 0.06f);   // the largest circle: 6 % of the picture's height
            for (PassProgram& p : m_bokeh) {
                p.Uniform4("u_bokeh", lens ? 1.0f : 0.0f, ps.dofFocus, lens ? ps.dofFocalLength : ps.dofRange, ps.dofFStop);
                p.Uniform4("u_bokeh2", ps.dofSensorHeight, (float)t.h, maxCoc, ps.depthFar);
                p.Uniform4("u_bokeh3", 1.0f / hw, 1.0f / hh, 1.0f / (float)t.w, 1.0f / (float)t.h);
            }
            // Every texture of a pass bound right before its own submit: bgfx forgets them with each submit. (Binding the
            // depth for both passes before the first one left the composite without it: OpenGL kept the stage's last
            // picture and blurred, Direct3D 11 read zero distance there, so no circle and no blur.)
            m_bokeh[0].Texture("src", Color(s.bA), lin);
            m_bokeh[0].Texture("depth", t.depth, nearest);
            m_bokeh[0].Texture("blur", Color(s.bA), lin);   // not read by the gather; bound so no slot is left empty
            PassOn(view, s.bB, hwI, hhI, m_bokeh[0], RenderState::Blend::None);
            m_bokeh[1].Texture("src", Color(cur), lin);
            m_bokeh[1].Texture("depth", t.depth, nearest);
            m_bokeh[1].Texture("blur", Color(s.bB), lin);
            PassOn(view, dst, t.w, t.h, m_bokeh[1], RenderState::Blend::None);
            m_lastFx.bokeh = true;
        } else {
            PassProgram& blur = *m_prog[rhi::kPostBlurRgba];
            for (int it = 0; it < 2; ++it) {
                blur.Prop("dir", 1.0f / hw, 0.0f);
                Pass(view, s.bB, hwI, hhI, rhi::kPostBlurRgba, {{"src", Color(s.bA), false}});
                blur.Prop("dir", 0.0f, 1.0f / hh);
                Pass(view, s.bA, hwI, hhI, rhi::kPostBlurRgba, {{"src", Color(s.bB), false}});
            }
            PassProgram& dof = *m_prog[rhi::kPostDof];
            dof.Prop("focus", ps.dofFocus); dof.Prop("range", ps.dofRange); dof.Prop("far", ps.depthFar);
            Pass(view, dst, t.w, t.h, rhi::kPostDof, {{"src", Color(cur), false}, {"blur", Color(s.bA), false}, {"depth", t.depth, true}});
        }
        cur = dst;
    }
    // 4b) the look-up table and film grain on the display picture
    if (lutOn || grainOn) {
        SamplerDesc lin; lin.clamp = true; lin.linear = true;
        m_finish.Texture("src", Color(cur), lin);
        m_finish.Texture("lut", lutOn ? m_lutTex : Color(cur), lin);
        m_finish.Uniform4("u_finish", lutOn ? std::min(ps.lutStrength, 1.0f) : 0.0f, (float)std::max(m_lutSize, 2),
                          grainOn ? std::min(ps.grain, 1.0f) : 0.0f, std::max(ps.grainSize, 0.5f));
        m_finish.Uniform4("u_finish2", (float)(t.frameNumber % 4096u), (float)t.w, (float)t.h, 0.0f);
        const RenderTargetHandle dst = next();
        PassOn(view, dst, t.w, t.h, m_finish, RenderState::Blend::None);
        cur = dst;
        m_lastFx.lut = lutOn;
        m_lastFx.grain = grainOn;
    }
    // 5) edge smoothing last, on the display picture
    if (ps.edgeSmooth) {
        m_prog[rhi::kPostEdge]->Prop("texel", 1.0f / (float)t.w, 1.0f / (float)t.h);
        Pass(view, next(), t.w, t.h, rhi::kPostEdge, {{"src", Color(cur), false}});
    }
    return view;
}

} // namespace okr
} // namespace okay
