// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's temporal anti-aliasing and screen-space reflections (ScreenEffects.hpp). The Halton sequence is the
// radical inverse (the digits of the index in the base, mirrored behind the point), computed here; the jitter matrix adds
// a multiple of w to clip x and y. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/ScreenEffects.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>

namespace okay {
namespace okr {

bool EnsureFrameTarget(Device& dev, RenderTargetHandle& t, int& tw, int& th, TextureFormat& tf, int w, int h, TextureFormat format) {
    if (t.Valid() && tw == w && th == h && tf == format) return true;
    if (t.Valid()) dev.Destroy(t);
    RenderTargetDesc d;
    d.width = w; d.height = h; d.colorFormat = format; d.depth = false;
    d.readBack = format == TextureFormat::RGBA8;
    t = dev.CreateRenderTarget(d);
    tw = w; th = h; tf = format;
    return t.Valid();
}

float Halton(std::uint32_t index, std::uint32_t base) {
    if (base < 2) return 0.0f;
    double f = 1.0, r = 0.0;
    while (index > 0) {
        f /= (double)base;
        r += f * (double)(index % base);
        index /= base;
    }
    return (float)r;
}

void TaaJitter(std::uint64_t frame, int count, float* x, float* y) {
    if (count < 1) count = 1;
    const std::uint32_t i = (std::uint32_t)(frame % (std::uint64_t)count) + 1u;
    if (x) *x = Halton(i, 2) - 0.5f;
    if (y) *y = Halton(i, 3) - 0.5f;
}

void DrawnSize(int w, int h, float scale, int& rw, int& rh) {
    const float s = std::isfinite(scale) ? std::min(std::max(scale, 0.25f), 1.0f) : 1.0f;
    rw = std::max(1, (int)std::lround((double)w * s));
    rh = std::max(1, (int)std::lround((double)h * s));
    if (s >= 0.9999f) { rw = std::max(w, 1); rh = std::max(h, 1); }
}

int JitterFramesFor(int base, float scale) {
    if (base < 1) base = 1;
    const float s = std::min(std::max(scale, 0.25f), 1.0f);
    if (s >= 0.9999f) return base;
    return std::min(64, (int)std::ceil((double)base / ((double)s * (double)s) - 1e-6));
}

float RenderScaleController::Update(double frameMs, const UpscaleSettings& s) {
    const float lo = std::min(std::max(s.minScale, 0.25f), 1.0f), hi = std::min(std::max(s.maxScale, lo), 1.0f);
    m_scale = std::min(std::max(m_scale, lo), hi);
    if (!(frameMs > 0.0) || !(s.targetMs > 0.0f)) return m_scale;
    m_ema = m_ema < 0.0 ? frameMs : m_ema + 0.25 * (frameMs - m_ema);
    if (m_hold > 0) { --m_hold; return m_scale; }
    const double target = s.targetMs, ratio = target / m_ema;
    auto snap = [](double v) { return (float)(std::floor(v * 20.0 + 1e-6) / 20.0); };   // steps of 0.05, never above the need
    float next = m_scale;
    if (ratio < 0.92) {   // too slow: the scale the cost model needs, at once
        next = snap((double)m_scale * std::sqrt(ratio));
        if (next >= m_scale) next = m_scale - 0.05f;
    } else if (ratio > 1.08 && m_scale < hi) {   // room: up by at most 0.1, only if the larger size stays under 95 %
        float up = std::min(snap((double)m_scale * std::sqrt(ratio * 0.95)), m_scale + 0.1f);
        const double predicted = m_ema * ((double)up * up) / ((double)m_scale * m_scale);
        if (up > m_scale && predicted <= 0.95 * target) next = up;
    }
    next = std::min(std::max(next, lo), hi);
    if (std::fabs(next - m_scale) > 1e-4f) {
        // The smoothed time now stands for the new size (the cost model's guess), until frames at that size replace it.
        m_ema *= ((double)next * next) / ((double)m_scale * m_scale);
        m_scale = next;
        m_hold = 8;
        ++m_changes;
    }
    return m_scale;
}

Mat4 JitterMatrix(float ndcX, float ndcY) {
    Mat4 j;              // identity; column 3 (elements 12, 13) adds w times the offset to x and y
    j.m[12] = ndcX;
    j.m[13] = ndcY;
    return j;
}

const char* AntiAliasingName(AntiAliasing a) {
    switch (a) {
        case AntiAliasing::Host: return "host";
        case AntiAliasing::Msaa: return "msaa";
        case AntiAliasing::EdgeSmoothing: return "edge";
        case AntiAliasing::Temporal: return "taa";
        case AntiAliasing::Off: return "off";
    }
    return "taa";
}

bool ParseAntiAliasing(const char* text, AntiAliasing& out) {
    if (!text) return false;
    std::string s(text);
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    if (s == "host" || s == "legacy") { out = AntiAliasing::Host; return true; }
    if (s == "msaa") { out = AntiAliasing::Msaa; return true; }
    if (s == "edge" || s == "fxaa") { out = AntiAliasing::EdgeSmoothing; return true; }
    if (s == "taa" || s == "temporal" || s == "default" || s == "auto") { out = AntiAliasing::Temporal; return true; }
    if (s == "off" || s == "none") { out = AntiAliasing::Off; return true; }
    return false;
}

bool ScreenEffects::Init(Device& dev) {
    Destroy();
    m_error.clear();
    if (!m_taa.Build(dev, "taa")) { m_error = "taa: " + m_taa.Error(); return false; }
    if (!m_ssr.Build(dev, "ssr")) { m_error = "ssr: " + m_ssr.Error(); m_taa.Destroy(); return false; }
    if (!m_ssrBlur.Build(dev, "ssrblur")) { m_error = "ssrblur: " + m_ssrBlur.Error(); m_taa.Destroy(); m_ssr.Destroy(); return false; }
    m_ssrMask.Build(dev, "ssr", std::string(), {{"MASK", 1.0f}});   // (optional: ray tracing's reflections then trace every pixel)
    m_sharpen.Build(dev, "sharpen");   // (optional: the render scale's upscale is then not sharpened)
    if (!m_quad.Make(dev)) { m_error = "quad: " + dev.LastError(); m_taa.Destroy(); m_ssr.Destroy(); return false; }
    m_dev = &dev;
    return true;
}

void ScreenEffects::Destroy() {
    m_ssrMask.Destroy();
    m_sharpen.Destroy();
    m_sss[0].Destroy(); m_sss[1].Destroy();
    m_ssgi[0].Destroy(); m_ssgi[1].Destroy(); m_ssgi[2].Destroy();
    if (m_dev) for (History& H : m_giHist) for (RenderTargetHandle& t : H.t) if (t.Valid()) { m_dev->Destroy(t); t = RenderTargetHandle{}; }
    for (History& H : m_giHist) { H.w = H.h = 0; H.valid = false; }
    if (m_dev) for (RenderTargetHandle* t : {&m_albedo, &m_giGather, &m_giOut}) if (t->Valid()) m_dev->Destroy(*t);
    m_albedo = m_giGather = m_giOut = RenderTargetHandle{};
    m_albW = m_albH = m_ggW = m_ggH = m_goW = m_goH = 0;
    if (m_dev) for (RenderTargetHandle* t : {&m_sssWidths, &m_sssTmp, &m_sssOut}) if (t->Valid()) m_dev->Destroy(*t);
    m_sssWidths = m_sssTmp = m_sssOut = RenderTargetHandle{};
    m_sssWw = m_sssWh = m_sssW = m_sssH = 0;
    if (m_dev && m_sharpOut.Valid()) m_dev->Destroy(m_sharpOut);
    m_sharpOut = RenderTargetHandle{};
    m_shw = m_shh = 0;
    if (m_dev && m_maskOut.Valid()) m_dev->Destroy(m_maskOut);
    m_maskOut = RenderTargetHandle{};
    m_mw2 = m_mh2 = 0;
    m_maskReady = false;
    if (m_dev) {
        for (RenderTargetHandle* t : {&m_motion, &m_surface, &m_weight, &m_ssrOut, &m_blur[0], &m_blur[1]})
            if (t->Valid()) { m_dev->Destroy(*t); *t = RenderTargetHandle{}; }
        for (History& h : m_hist)
            for (RenderTargetHandle& t : h.t) if (t.Valid()) { m_dev->Destroy(t); t = RenderTargetHandle{}; }
    }
    m_taa.Destroy();
    m_ssr.Destroy();
    m_ssrBlur.Destroy();
    m_bw = m_bh = 0;
    m_quad.Destroy();
    m_mw = m_mh = m_sw = m_sh = 0;
    for (History& h : m_hist) h = History{};
    m_dev = nullptr;
}

bool ScreenEffects::EnsureTargets(int w, int h, bool surface) {
    if (!m_dev || w <= 0 || h <= 0) return false;
    if (m_mw != w || m_mh != h) {
        for (RenderTargetHandle* t : {&m_motion, &m_surface, &m_weight}) if (t->Valid()) { m_dev->Destroy(*t); *t = RenderTargetHandle{}; }
        m_mw = w; m_mh = h;
    }
    RenderTargetDesc d;
    d.width = w; d.height = h;
    d.color = true; d.colorFormat = TextureFormat::RGBA16F;
    d.depth = true;
    if (!m_motion.Valid()) m_motion = m_dev->CreateRenderTarget(d);
    if (surface && !m_surface.Valid()) m_surface = m_dev->CreateRenderTarget(d);
    if (surface && !m_weight.Valid()) m_weight = m_dev->CreateRenderTarget(d);
    if (!m_motion.Valid() || (surface && (!m_surface.Valid() || !m_weight.Valid()))) { m_error = "motion targets: " + m_dev->LastError(); return false; }
    return true;
}

// ---- round 13: light bounced on the screen (ssgi.okayshader) ----
bool ScreenEffects::InitScreenGi() {
    if (!m_dev) { m_error = "screen effects not started"; return false; }
    for (int m = 0; m < 3; ++m)
        if (!m_ssgi[m].Valid() && !m_ssgi[m].Build(*m_dev, "ssgi", std::string(), {{"MODE", (float)m}})) {
            m_error = "ssgi: " + m_ssgi[m].Error();
            return false;
        }
    return true;
}

bool ScreenEffects::EnsureAlbedoTarget(int w, int h) {
    if (!m_dev || w <= 0 || h <= 0) return false;
    if ((m_albW != w || m_albH != h) && m_albedo.Valid()) { m_dev->Destroy(m_albedo); m_albedo = RenderTargetHandle{}; }
    m_albW = w; m_albH = h;
    if (!m_albedo.Valid()) {
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.color = true; d.colorFormat = TextureFormat::RGBA8;
        d.depth = true;
        m_albedo = m_dev->CreateRenderTarget(d);
        if (!m_albedo.Valid()) { m_error = "diffuse colour target: " + m_dev->LastError(); return false; }
    }
    return true;
}

RenderTargetHandle ScreenEffects::ApplyScreenGi(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format,
                                                const Mat4& vp, const Vec3& eye, const ScreenGiSettings& s, float turn, int slot) {
    if (!m_dev || !m_ssgi[0].Valid() || !m_ssgi[1].Valid() || !m_ssgi[2].Valid() || !m_albedo.Valid() || !m_motion.Valid() ||
        !m_surface.Valid() || slot < 0 || slot >= kViews) {
        m_error = "bounced light not ready";
        return RenderTargetHandle{};
    }
    // Round 14: the gather and its history at half size (a quarter of the rays), or at the frame's own.
    const int gw = s.halfSize ? std::max(w / 2, 1) : w, gh = s.halfSize ? std::max(h / 2, 1) : h;
    if (!EnsureFrameTarget(*m_dev, m_giGather, m_ggW, m_ggH, m_ggF, gw, gh, TextureFormat::RGBA16F) ||
        !EnsureFrameTarget(*m_dev, m_giOut, m_goW, m_goH, m_goF, w, h, format)) {
        m_error = "bounced light targets: " + m_dev->LastError();
        return RenderTargetHandle{};
    }
    History& H = m_giHist[slot];
    if (!H.t[0].Valid() || H.w != gw || H.h != gh) {
        for (RenderTargetHandle& t : H.t) if (t.Valid()) { m_dev->Destroy(t); t = RenderTargetHandle{}; }
        TextureFormat hf = TextureFormat::RGBA16F;
        int hw = 0, hh = 0;
        for (RenderTargetHandle& t : H.t)
            if (!EnsureFrameTarget(*m_dev, t, hw, hh, hf, gw, gh, TextureFormat::RGBA16F)) {
                m_error = "bounced light history: " + m_dev->LastError();
                return RenderTargetHandle{};
            }
        H.w = gw; H.h = gh;
        H.valid = false;
    }
    const int prev = H.cur;
    H.cur ^= 1;
    const float keep = H.valid ? std::min(std::max(s.history, 0.0f), 0.98f) : 0.0f;
    SamplerDesc pt;
    pt.clamp = true; pt.linear = false;
    const Mat4 inv = vp.Inverse();
    for (int m : {0, 2, 1}) {   // gather, history, apply
        PassProgram& p = m_ssgi[m];
        p.Uniform("u_giViewProj", vp.m);
        p.Uniform("u_giInvViewProj", inv.m);
        p.Uniform4("u_giEye", eye.x, eye.y, eye.z, std::max(s.reach, 0.1f));
        p.Uniform4("u_giParams", std::max(s.thickness, 0.01f), std::max(s.strength, 0.0f), turn, (float)std::min(std::max(s.steps, 1), 16));
        p.Uniform4("u_giTexel", 1.0f / (float)w, 1.0f / (float)h, (float)std::min(std::max(s.rays, 1), 8), keep);
        p.Texture("frame", m == 2 ? m_dev->RenderTargetColor(H.t[prev]) : frame, pt);
        p.Texture("motion", m_dev->RenderTargetColor(m_motion), pt);
        p.Texture("surface", m_dev->RenderTargetColor(m_surface), pt);
        p.Texture("gather", m == 0 ? m_dev->RenderTargetColor(m_albedo)
                          : m_dev->RenderTargetColor(m == 2 ? m_giGather : H.t[H.cur]), pt);
        p.Texture("albedo", m_dev->RenderTargetColor(m_albedo), pt);
        if (m == 1) Pass(view++, m_giOut, w, h, p);
        else Pass(view++, m == 0 ? m_giGather : H.t[H.cur], gw, gh, p);
    }
    H.valid = true;
    return m_giOut;
}

// ---- round 13: light spread under the surface (sss.okayshader) ----
bool ScreenEffects::InitSubsurface() {
    if (!m_dev) { m_error = "screen effects not started"; return false; }
    for (int m = 0; m < 2; ++m)
        if (!m_sss[m].Valid() && !m_sss[m].Build(*m_dev, "sss", std::string(), {{"MODE", (float)m}})) {
            m_error = "sss: " + m_sss[m].Error();
            return false;
        }
    return true;
}

bool ScreenEffects::EnsureSubsurfaceTarget(int w, int h) {
    if (!m_dev || w <= 0 || h <= 0) return false;
    if (m_sssWw != w || m_sssWh != h) {
        if (m_sssWidths.Valid()) { m_dev->Destroy(m_sssWidths); m_sssWidths = RenderTargetHandle{}; }
        m_sssWw = w; m_sssWh = h;
    }
    if (!m_sssWidths.Valid()) {
        RenderTargetDesc d;
        d.width = w; d.height = h;
        d.color = true; d.colorFormat = TextureFormat::RGBA16F;
        d.depth = true;
        m_sssWidths = m_dev->CreateRenderTarget(d);
        if (!m_sssWidths.Valid()) { m_error = "subsurface widths target: " + m_dev->LastError(); return false; }
    }
    return true;
}

RenderTargetHandle ScreenEffects::ApplySubsurface(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format, float focalPx) {
    if (!m_dev || !m_sss[0].Valid() || !m_sss[1].Valid() || !m_sssWidths.Valid() || w <= 0 || h <= 0) {
        m_error = "subsurface blur not ready";
        return RenderTargetHandle{};
    }
    // (The output may be the picture that is read back: EnsureFrameTarget makes it readable where it is RGBA8.)
    int tw = m_sssW, th = m_sssH, ow = m_sssW, oh = m_sssH;
    TextureFormat tf = m_sssF, of = m_sssF;
    if (!EnsureFrameTarget(*m_dev, m_sssTmp, tw, th, tf, w, h, format) || !EnsureFrameTarget(*m_dev, m_sssOut, ow, oh, of, w, h, format)) {
        m_error = "subsurface targets: " + m_dev->LastError();
        return RenderTargetHandle{};
    }
    m_sssW = w; m_sssH = h; m_sssF = format;
    SamplerDesc lin;
    lin.clamp = true; lin.linear = true;
    SamplerDesc pt;
    pt.clamp = true; pt.linear = false;
    const TextureHandle widths = m_dev->RenderTargetColor(m_sssWidths);
    for (int m = 0; m < 2; ++m) {
        PassProgram& p = m_sss[m];
        p.Uniform4("u_sssInfo", focalPx, 1.0f / (float)w, 1.0f / (float)h, 48.0f);
        p.Texture("src", m == 0 ? frame : m_dev->RenderTargetColor(m_sssTmp), lin);
        p.Texture("frame", frame, pt);
        p.Texture("widths", widths, pt);
        Pass(view++, m == 0 ? m_sssTmp : m_sssOut, w, h, p);
    }
    return m_sssOut;
}

void ScreenEffects::Pass(std::uint16_t view, RenderTargetHandle dst, int w, int h, PassProgram& p, int x, int y) {
    ViewDesc v;
    v.target = dst;
    v.x = x; v.y = y;
    v.width = w; v.height = h;
    m_dev->SetView(view, v);
    p.Uniform4("u_uvFlip", m_dev->GetCaps().originBottomLeft ? 0.0f : 1.0f);
    m_quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    p.Submit(view, st);
    ++m_passes;
}

bool ScreenEffects::BlurChain(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format,
                              RenderTargetHandle atlas, int atlasCopies) {
    const int hw = std::max(w / 2, 1), hh = std::max(h / 2, 1), qw = std::max(w / 4, 1), qh = std::max(h / 4, 1);
    int bw0 = m_bw, bh0 = m_bh, bw1 = std::max(m_bw / 2, 1), bh1 = std::max(m_bh / 2, 1);
    TextureFormat bf0 = m_bf, bf1 = m_bf;
    if (!EnsureFrameTarget(*m_dev, m_blur[0], bw0, bh0, bf0, hw, hh, format) ||
        !EnsureFrameTarget(*m_dev, m_blur[1], bw1, bh1, bf1, qw, qh, format)) { m_error = "blur chain: " + m_dev->LastError(); return false; }
    m_bw = hw; m_bh = hh; m_bf = format;
    SamplerDesc lin; lin.clamp = true;
    // A texel step of 0 reads one point nine times: a plain copy (into the atlas' rectangles).
    auto copyInto = [&](TextureHandle src, int x, int y, int cw, int ch) {
        m_ssrBlur.Uniform4("u_blurTexel", 0.0f, 0.0f);
        m_ssrBlur.Texture("src", src, lin);
        Pass(view++, atlas, cw, ch, m_ssrBlur, x, y);
    };
    if (atlasCopies) copyInto(frame, 0, 0, w, h);
    m_ssrBlur.Uniform4("u_blurTexel", 1.0f / (float)w, 1.0f / (float)h);
    m_ssrBlur.Texture("src", frame, lin);
    Pass(view++, m_blur[0], hw, hh, m_ssrBlur);
    if (atlasCopies) copyInto(m_dev->RenderTargetColor(m_blur[0]), 0, h, hw, hh);
    m_ssrBlur.Uniform4("u_blurTexel", 1.0f / (float)hw, 1.0f / (float)hh);
    m_ssrBlur.Texture("src", m_dev->RenderTargetColor(m_blur[0]), lin);
    Pass(view++, m_blur[1], qw, qh, m_ssrBlur);
    if (atlasCopies) copyInto(m_dev->RenderTargetColor(m_blur[1]), hw, h, qw, qh);
    return true;
}

bool ScreenEffects::RefractionCopies(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format, RenderTargetHandle atlas) {
    m_passes = 0;
    if (!m_dev || !frame.Valid() || !atlas.Valid()) return false;
    return BlurChain(view, frame, w, h, format, atlas, 1);
}

RenderTargetHandle ScreenEffects::ApplySsr(std::uint16_t& view, TextureHandle frame, int w, int h, TextureFormat format,
                                           const Mat4& vp, const Vec3& eye, const SsrSettings& s, float startOffset,
                                           const float skyTop[3], const float skyHorizon[3], const float skyBottom[3],
                                           bool litSkyReflection, TextureHandle envCube, bool envOn, bool frameLinear,
                                           float envTopLevel) {
    m_passes = 0;
    if (!m_dev || !frame.Valid() || !m_motion.Valid() || !m_surface.Valid() || !m_weight.Valid()) return {};
    if (!EnsureFrameTarget(*m_dev, m_ssrOut, m_sw, m_sh, m_sf, w, h, format)) { m_error = "ssr target: " + m_dev->LastError(); return {}; }
    // The blurred copies for rough surfaces: half size, then quarter size.
    if (!BlurChain(view, frame, w, h, format, RenderTargetHandle{}, 0)) return {};
    SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
    SamplerDesc linearS; linearS.clamp = true;
    m_ssr.Texture("blurHalf", m_dev->RenderTargetColor(m_blur[0]), linearS);
    m_ssr.Texture("blurQuarter", m_dev->RenderTargetColor(m_blur[1]), linearS);
    const Mat4 inv = vp.Inverse();
    m_ssr.Uniform("u_ssrViewProj", vp.m);
    m_ssr.Uniform("u_ssrInvViewProj", inv.m);
    m_ssr.Uniform4("u_ssrEye", eye.x, eye.y, eye.z, s.maxDistance);
    const int steps = s.steps < 1 ? 1 : (s.steps > 48 ? 48 : s.steps);
    m_ssr.Uniform4("u_ssrParams", s.thickness, s.strength, startOffset, (float)steps);
    m_ssr.Uniform4("u_ssrSkyTop", skyTop[0], skyTop[1], skyTop[2], frameLinear ? 1.0f : 0.0f);
    m_ssr.Uniform4("u_ssrSkyHorizon", skyHorizon[0], skyHorizon[1], skyHorizon[2], 1.0f);
    m_ssr.Uniform4("u_ssrSkyBottom", skyBottom[0], skyBottom[1], skyBottom[2], envTopLevel);
    if (envCube.Valid()) m_ssr.Texture("env", envCube, linearS);
    m_ssr.Texture("frame", frame, nearest);
    m_ssr.Texture("motion", m_dev->RenderTargetColor(m_motion), nearest);
    m_ssr.Texture("surface", m_dev->RenderTargetColor(m_surface), nearest);
    m_ssr.Texture("weight", m_dev->RenderTargetColor(m_weight), nearest);
    const float focalHalf = 0.5f * std::sqrt(vp.m[1] * vp.m[1] + vp.m[5] * vp.m[5] + vp.m[9] * vp.m[9]);
    m_ssr.Uniform4("u_ssrMode", litSkyReflection ? 1.0f : 0.0f, focalHalf, (float)h, envOn ? 1.0f : 0.0f);
    Pass(view++, m_ssrOut, w, h, m_ssr);
    // Where the march hit (ssr.okayshader MASK): ray tracing's reflection pass skips those pixels next frame.
    m_maskReady = false;
    if (m_maskWanted && m_ssrMask.Valid()) {
        TextureFormat mf = m_mf;
        if (EnsureFrameTarget(*m_dev, m_maskOut, m_mw2, m_mh2, mf, w, h, TextureFormat::RGBA8)) {
            m_mf = mf;
            m_ssrMask.Texture("blurHalf", m_dev->RenderTargetColor(m_blur[0]), linearS);
            m_ssrMask.Texture("blurQuarter", m_dev->RenderTargetColor(m_blur[1]), linearS);
            if (envCube.Valid()) m_ssrMask.Texture("env", envCube, linearS);
            m_ssrMask.Texture("frame", frame, nearest);
            m_ssrMask.Texture("motion", m_dev->RenderTargetColor(m_motion), nearest);
            m_ssrMask.Texture("surface", m_dev->RenderTargetColor(m_surface), nearest);
            m_ssrMask.Texture("weight", m_dev->RenderTargetColor(m_weight), nearest);
            Pass(view++, m_maskOut, w, h, m_ssrMask);
            m_maskReady = true;
        }
    }
    return m_ssrOut;
}

RenderTargetHandle ScreenEffects::ApplyTaa(std::uint16_t& view, TextureHandle frame, int w, int h, const TaaSettings& s, int slot,
                                           int outW, int outH, float jitterX, float jitterY) {
    m_passes = 0;
    if (!m_dev || !frame.Valid() || !m_motion.Valid() || slot < 0 || slot >= kViews) return {};
    if (outW <= 0 || outH <= 0) { outW = w; outH = h; }
    const bool up = outW != w || outH != h;
    History& H = m_hist[slot];
    if (!H.t[0].Valid() || H.w != outW || H.h != outH) {
        for (RenderTargetHandle& t : H.t) if (t.Valid()) { m_dev->Destroy(t); t = RenderTargetHandle{}; }
        RenderTargetDesc d;
        d.width = outW; d.height = outH; d.depth = false; d.readBack = true;
        H.t[0] = m_dev->CreateRenderTarget(d);
        H.t[1] = m_dev->CreateRenderTarget(d);
        H.w = outW; H.h = outH;
        H.valid = false;
        if (!H.t[0].Valid() || !H.t[1].Valid()) { m_error = "taa history: " + m_dev->LastError(); return {}; }
    }
    const int prev = H.cur;
    H.cur ^= 1;
    SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
    SamplerDesc linear; linear.clamp = true;
    m_taa.Uniform4("u_taa", 1.0f / (float)outW, 1.0f / (float)outH, H.valid ? s.historyWeight : 0.0f, up ? 1.0f : 0.0f);
    m_taa.Uniform4("u_taa2", s.sharpen, std::max(s.subTexel, 0.0f), 0.0f, 0.0f);
    const bool undo = up || UndoJitter();
    m_taa.Uniform4("u_taa3", 1.0f / (float)w, 1.0f / (float)h, undo ? jitterX : 0.0f, undo ? jitterY : 0.0f);
    // Upscaling reads the frame at its texel centres (exact with either filter) and bilinearly where there is no history;
    // at full scale it is read bilinearly where each pixel's own point fell (the jitter undone; taa.okayshader).
    m_taa.Texture("cur", frame, undo ? linear : nearest);
    m_taa.Texture("hist", m_dev->RenderTargetColor(H.t[prev]), linear);
    m_taa.Texture("motion", m_dev->RenderTargetColor(m_motion), nearest);
    Pass(view++, H.t[H.cur], outW, outH, m_taa);
    H.valid = true;
    return H.t[H.cur];
}

RenderTargetHandle ScreenEffects::ApplySharpen(std::uint16_t& view, TextureHandle frame, int w, int h, int outW, int outH, float strength) {
    m_passes = 0;
    if (!m_dev || !frame.Valid() || !m_sharpen.Valid() || outW < 1 || outH < 1) return {};
    TextureFormat f = m_shf;
    if (!EnsureFrameTarget(*m_dev, m_sharpOut, m_shw, m_shh, f, outW, outH, TextureFormat::RGBA8)) { m_error = "sharpen target: " + m_dev->LastError(); return {}; }
    m_shf = f;
    SamplerDesc sd; sd.clamp = true; sd.linear = w != outW || h != outH;   // the same size: texel centres, exact
    m_sharpen.Uniform4("u_sharpen", std::min(std::max(strength, 0.0f), 1.0f), 1.0f / (float)outW, 1.0f / (float)outH, 0.0f);
    m_sharpen.Texture("src", frame, sd);
    Pass(view++, m_sharpOut, outW, outH, m_sharpen);
    m_passes = 1;
    return m_sharpOut;
}

} // namespace okr
} // namespace okay
