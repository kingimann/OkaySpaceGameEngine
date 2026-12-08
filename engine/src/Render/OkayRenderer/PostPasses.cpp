// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's post-processing chain on okr::Device (PostPasses.hpp; docs/rendering/okay_renderer.md, "Stage 2").
// The steps, their order, target sizes and uniforms are rhi::PostChain::Apply's and rhi::BloomPass::Apply's (our own
// code, PostChain.cpp / BloomPass.cpp), so both chains draw the same picture; the effects' shaders are the same
// OkayShader surfaces (rhi::PostSources) in post.okayshader. One okr view per pass. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/PostPasses.hpp"

#include "okay/Core/Log.hpp"

#include <cmath>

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
    std::uint64_t lastUse = 0;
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
        {
            for (RenderTargetHandle* t : {&s->bA, &s->bB, &s->bC, &s->bD, &s->ping[0], &s->ping[1], &s->aoA, &s->aoB, &s->hRaw})
                if (t->Valid()) m_dev->Destroy(*t);
            for (auto& v : s->hHist) for (RenderTargetHandle& t : v) if (t.Valid()) m_dev->Destroy(t);
        }
    }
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
        Set& o = *m_sets[old];
        for (RenderTargetHandle* h : {&o.bA, &o.bB, &o.bC, &o.bD, &o.ping[0], &o.ping[1], &o.aoA, &o.aoB, &o.hRaw})
            if (h->Valid()) m_dev->Destroy(*h);
        for (auto& v : o.hHist) for (RenderTargetHandle& h : v) if (h.Valid()) m_dev->Destroy(h);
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

std::uint16_t PostPasses::Apply(std::uint16_t firstView, const PostTargets& t, const rhi::PostChainSettings& ps) {
    m_lastPasses = 0;
    m_lastHorizon = false;
    if (!m_dev || !t.frame.Valid() || !t.out.Valid() || t.w <= 0 || t.h <= 0) { m_error = "post: nothing to work on"; return firstView; }
    Set* sp = EnsureSet(t);
    if (!sp) return firstView;
    Set& s = *sp;
    const bool haveDepth = t.depth.Valid() && t.dw > 0 && t.dh > 0;
    const bool horizon = t.motion.Valid() && t.surface.Valid() && m_gtao[0].Valid();
    const bool aoOn = ps.ao && (horizon || (haveDepth && EnsureAo(s, t.dw, t.dh)));
    const bool dofOn = ps.dof && haveDepth;
    std::uint16_t view = firstView;
    const TextureHandle frame = Color(t.frame);
    // 1) ambient occlusion, multiplied onto the frame
    if (aoOn) RecordAo(view, t, s, ps.aoRadius, ps.aoStrength, ps.aoPower, ps.depthFar);
    // 2) bloom: bright pass to half size, blur, down to quarter, blur (the uber pass adds both levels)
    const int hwI = t.w / 2 > 0 ? t.w / 2 : 1, hhI = t.h / 2 > 0 ? t.h / 2 : 1;
    const int qwI = hwI / 2 > 0 ? hwI / 2 : 1, qhI = hhI / 2 > 0 ? hhI / 2 : 1;
    const float hw = (float)hwI, hh = (float)hhI, qw = (float)qwI, qh = (float)qhI;
    if (ps.bloom) {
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
    // 3) exposure, bloom composite, tone curve, grading, vignette -> out, or a ping target when more passes follow
    int after = (dofOn ? 1 : 0) + (ps.edgeSmooth ? 1 : 0);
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
        u.Prop("bloomOn", ps.bloom ? 1.0f : 0.0f); u.Prop("bloomIntensity", ps.bloomIntensity);
        u.Prop("gradeOn", ps.grade ? 1.0f : 0.0f); u.Prop("temperature", ps.temperature); u.Prop("tint", ps.tint);
        u.Prop("saturation", ps.saturation); u.Prop("contrast", ps.contrast);
        u.Prop("lift", ps.lift[0], ps.lift[1], ps.lift[2]); u.Prop("gammaAdj", ps.gamma[0], ps.gamma[1], ps.gamma[2]);
        u.Prop("gain", ps.gain[0], ps.gain[1], ps.gain[2]);
        u.Prop("vignette", ps.vignette > 1.0f ? 1.0f : ps.vignette); u.Prop("vignetteSmooth", ps.vignetteSmooth);
        u.Prop("aspect", (float)t.w / (float)t.h);
        // Without bloom the two bloom pictures are not read; the frame stands in so no sampler is left unbound.
        Pass(view, cur, t.w, t.h, rhi::kPostUber, {{"src", frame, false},
             {"bloomA", ps.bloom ? Color(s.bA) : frame, false}, {"bloomC", ps.bloom ? Color(s.bC) : frame, false}});
    }
    // 4) depth of field: a premultiplied half-size copy, two rgba blur rounds, mixed in by the circle of confusion
    if (dofOn) {
        Pass(view, s.bA, hwI, hhI, rhi::kPostDofCopy, {{"src", Color(cur), false}});
        PassProgram& blur = *m_prog[rhi::kPostBlurRgba];
        for (int it = 0; it < 2; ++it) {
            blur.Prop("dir", 1.0f / hw, 0.0f);
            Pass(view, s.bB, hwI, hhI, rhi::kPostBlurRgba, {{"src", Color(s.bA), false}});
            blur.Prop("dir", 0.0f, 1.0f / hh);
            Pass(view, s.bA, hwI, hhI, rhi::kPostBlurRgba, {{"src", Color(s.bB), false}});
        }
        const RenderTargetHandle dst = next();
        PassProgram& dof = *m_prog[rhi::kPostDof];
        dof.Prop("focus", ps.dofFocus); dof.Prop("range", ps.dofRange); dof.Prop("far", ps.depthFar);
        Pass(view, dst, t.w, t.h, rhi::kPostDof, {{"src", Color(cur), false}, {"blur", Color(s.bA), false}, {"depth", t.depth, true}});
        cur = dst;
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
