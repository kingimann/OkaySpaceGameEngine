// OkayRenderer's water passes: the FFT ocean, the caustics picture and the underwater look (Water.hpp;
// docs/rendering/okay_renderer.md, "Water"). Our own code.
#include "okay/Render/OkayRenderer/Water.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Render/OkayRenderer/ScreenEffects.hpp"
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace okay {
namespace okr {

int PackGerstnerWaves(const waves::Field::Wave* w, int count, float out[64]) {
    const int n = std::min(std::max(count, 0), 8);
    for (int i = 0; i < 64; ++i) out[i] = 0.0f;
    for (int i = 0; i < n; ++i) {
        float* a = out + i * 8;
        a[0] = w[i].dx; a[1] = w[i].dz; a[2] = w[i].k; a[3] = w[i].A;
        a[4] = w[i].omega; a[5] = w[i].phase; a[6] = w[i].Q; a[7] = 0.0f;
    }
    return n;
}

bool WaterPasses::Init(Device& dev) {
    Destroy();
    m_dev = &dev;
    m_error.clear();
    // The ocean: three compute programs (compute only).
    ShaderTarget target;
    std::string src, path;
    if (dev.GetComputeCaps().compute && ShaderTargetFor(dev.GetCaps().backend, target) && EngineShaderSource("ocean", src, &path)) {
        static const char* const kNames[2] = {"src", "dst"};
        bool ok = true;
        for (int mode = 0; mode < 3 && ok; ++mode) {
            oshader::ProgramOptions o;
            o.defines = {{"MODE", (float)mode}};
            o.spirv = target == ShaderTarget::Spirv;
            const ProgramBinaries b = BuildProgram(src, o, target, path.empty() ? "ocean.okayshader (built in)" : path);
            if (!b.ok) { Log::Warning("[OkayRenderer] FFT ocean: ", b.error, " (Gerstner waves per pixel instead)"); ok = false; break; }
            m_ocean[mode] = dev.CreateComputeProgram(ToComputeProgramDesc(b));
            for (const oshader::ProgramBuffer& pb : b.info.buffers)
                for (int k = 0; k < 2; ++k) if (pb.name == kNames[k]) m_oceanStage[mode][k] = pb.stage;
            ok = m_ocean[mode].Valid();
        }
        const std::uint32_t records = (std::uint32_t)(2 * kGpuGrid * kGpuGrid);
        if (ok) {
            for (ComputeBufferHandle& b : m_buf) b = dev.CreateComputeBuffer(records * 2u);
            ok = m_buf[0].Valid() && m_buf[1].Valid();
            for (OceanSlot& sl : m_slots) {
                if (!ok) break;
                sl.init = dev.CreateComputeBuffer(records);
                sl.out = dev.CreateComputeBuffer(records * 2u);
                ok = sl.init.Valid() && sl.out.Valid();
            }
        }
        if (!ok) {
            Log::Warning("[OkayRenderer] FFT ocean: ", dev.LastError(), " (Gerstner waves per pixel instead)");
            for (ProgramHandle& p : m_ocean) { if (p.Valid()) dev.Destroy(p); p = ProgramHandle{}; }
        }
    }
    bool ok = m_caustics[0].Build(dev, "caustics", std::string(), {{"MODE", 0.0f}});
    if (!ok) m_error = "caustics: " + m_caustics[0].Error();
    if (ok && OceanReady() && !m_caustics[1].Build(dev, "caustics", std::string(), {{"MODE", 1.0f}}))
        Log::Warning("[OkayRenderer] caustics from the FFT ocean: ", m_caustics[1].Error(), " (from Gerstner waves)");
    if (ok && !m_underwater.Build(dev, "underwater")) { m_error = "underwater: " + m_underwater.Error(); ok = false; }
    if (ok) {
        RenderTargetDesc d;
        d.width = d.height = kCausticSize * 2;   // the atlas: 2 x 2 tiles
        d.colorFormat = TextureFormat::RGBA8;
        d.depth = false;
        m_causticRt = dev.CreateRenderTarget(d);
        if (!m_causticRt.Valid()) { m_error = "caustics target: " + dev.LastError(); ok = false; }
    }
    return ok;
}

void WaterPasses::Destroy() {
    if (!m_dev) return;
    for (ProgramHandle& p : m_ocean) { if (p.Valid()) m_dev->Destroy(p); p = ProgramHandle{}; }
    for (OceanSlot& sl : m_slots) {
        if (sl.init.Valid()) m_dev->Destroy(sl.init);
        if (sl.out.Valid()) m_dev->Destroy(sl.out);
        sl = OceanSlot{};
    }
    for (ComputeBufferHandle& b : m_buf) { if (b.Valid()) m_dev->Destroy(b); b = ComputeBufferHandle{}; }
    for (PassProgram& p : m_caustics) p.Destroy();
    m_underwater.Destroy();
    m_dev->Destroy(m_causticRt);
    m_causticRt = RenderTargetHandle{};
    m_dev->Destroy(m_uwOut);
    m_uwOut = RenderTargetHandle{};
    m_uw = m_uh = 0;
    m_oceansThisFrame = 0;
    m_causticTiles = 0;
    for (auto& s : m_oceanStage) s[0] = s[1] = -1;
    m_dev = nullptr;
}

void WaterPasses::BeginFrame() {
    for (OceanSlot& sl : m_slots) sl.usedThisFrame = false;
    m_oceansThisFrame = 0;
    m_causticTiles = 0;
}

ComputeBufferHandle WaterPasses::OceanBuffer(int slot) const {
    return slot >= 0 && slot < kMaxOceans ? m_slots[slot].out : ComputeBufferHandle{};
}

int WaterPasses::UpdateOcean(std::uint16_t view, const waves::SpectrumParams& p, float t) {
    if (!m_dev || !OceanReady()) return -1;
    Device& dev = *m_dev;
    const int N = kGpuGrid;
    // Already computed this frame for the same waves and time: shared.
    for (int i = 0; i < kMaxOceans; ++i)
        if (m_slots[i].usedThisFrame && m_slots[i].paramsSet && !(m_slots[i].params != p) && m_slots[i].time == t) return i;
    // A free slot: the one that last held these waves (no upload), else one never used, else any free one.
    int pickSlot = -1;
    for (int i = 0; i < kMaxOceans && pickSlot < 0; ++i)
        if (!m_slots[i].usedThisFrame && m_slots[i].paramsSet && !(m_slots[i].params != p)) pickSlot = i;
    for (int i = 0; i < kMaxOceans && pickSlot < 0; ++i) if (!m_slots[i].usedThisFrame && !m_slots[i].paramsSet) pickSlot = i;
    for (int i = 0; i < kMaxOceans && pickSlot < 0; ++i) if (!m_slots[i].usedThisFrame) pickSlot = i;
    if (pickSlot < 0) return -1;
    OceanSlot& slot = m_slots[pickSlot];
    slot.usedThisFrame = true;
    slot.time = t;
    ++m_oceansThisFrame;
    if (!slot.paramsSet || slot.params != p) {
        // The waves at rest, from the same code (and the same modes) as the CPU's grid: a(k) and conj(a(-k)) per point.
        std::vector<float> rec((std::size_t)2 * N * N * 4, 0.0f);
        for (int c = 0; c < 2; ++c) {
            waves::OceanCascade oc;
            oc.Build(p, c, N);
            for (int m = 0; m < N; ++m)
                for (int n = 0; n < N; ++n) {
                    const std::complex<float> a = oc.Amplitude(n, m);
                    const std::complex<float> b = std::conj(oc.Amplitude(n == 0 ? 0 : N - n, m == 0 ? 0 : N - m));
                    float* r = &rec[((std::size_t)c * N * N + (std::size_t)m * N + n) * 4];
                    r[0] = a.real(); r[1] = a.imag(); r[2] = b.real(); r[3] = b.imag();
                }
        }
        dev.UpdateComputeBuffer(slot.init, 0, rec.data(), (std::uint32_t)(2 * N * N));
        slot.params = p;
        slot.paramsSet = true;
        ++m_uploads;
    }
    const float lambda = std::max(0.0f, p.choppiness);
    int logN = 0;
    while ((1 << logN) < N) ++logN;
    const float oceanU[4] = {(float)N, (float)logN, t, lambda};
    const float sizeU[4] = {std::max(p.patch, 0.1f), std::max(p.detailPatch, 0.1f), 2.0f, 0.0f};
    const std::uint32_t groups = (std::uint32_t)((2 * N * N + 63) / 64);
    auto dispatch = [&](int mode, ComputeBufferHandle src, ComputeBufferHandle dst, float round, float dir) {
        const ProgramHandle prog = m_ocean[mode];
        auto set = [&](const char* name, const float* v) { const UniformHandle u = dev.FindUniform(prog, name); if (u.Valid()) dev.SetUniform(u, v); };
        set("u_ocean", oceanU);
        set("u_oceanSize", sizeU);
        const float passU[4] = {round, dir, 0.0f, 0.0f};
        set("u_oceanPass", passU);
        if (m_oceanStage[mode][0] >= 0) dev.SetComputeBuffer((std::uint8_t)m_oceanStage[mode][0], src, BufferAccess::Read);
        if (m_oceanStage[mode][1] >= 0) dev.SetComputeBuffer((std::uint8_t)m_oceanStage[mode][1], dst, BufferAccess::Write);
        dev.Dispatch(view, prog, groups);
    };
    // The spectra at t, then log2 N rounds along the rows and as many along the columns (ping-pong), then the records.
    int cur = 0;
    dispatch(0, slot.init, m_buf[0], 0.0f, 0.0f);
    for (int dir = 0; dir < 2; ++dir)
        for (int r = 0; r < logN; ++r) {
            dispatch(1, m_buf[cur], m_buf[cur ^ 1], (float)r, (float)dir);
            cur ^= 1;
        }
    dispatch(2, m_buf[cur], slot.out, 0.0f, 0.0f);
    return pickSlot;
}

int WaterPasses::DrawCaustics(std::uint16_t view, const CausticsInput& in, ComputeBufferHandle ocean,
                              const waves::SpectrumParams& p, const ScreenQuad& quad) {
    if (!m_dev || !m_causticRt.Valid() || m_causticTiles >= kMaxCaustics) return -1;
    const bool fft = in.fft && ocean.Valid() && m_caustics[1].Valid();
    PassProgram& prog = m_caustics[fft ? 1 : 0];
    if (!prog.Valid()) return -1;
    const int tile = m_causticTiles++;
    ViewDesc v;
    v.target = m_causticRt;
    v.width = v.height = kCausticSize * 2;
    m_dev->SetView(view, v);
    const bool bottomLeft = m_dev->GetCaps().originBottomLeft;
    prog.Uniform4("u_uvFlip", bottomLeft ? 0.0f : 1.0f);
    // The tile's place: the quad at half size, centred on the tile (texture rows run up on a bottom-left device, down
    // otherwise, so the tile at texture v0 sits at clip y 2 v0 - 0.5 or 0.5 - 2 v0).
    float tu = 0.0f, tv = 0.0f;
    CausticTileOrigin(tile, tu, tv);
    prog.Uniform4("u_cauTile", 2.0f * tu - 0.5f, bottomLeft ? 2.0f * tv - 0.5f : 0.5f - 2.0f * tv, 0.5f, 0.0f);
    prog.Uniform("u_cauLocal", in.worldToLocal.m);
    prog.Uniform4("u_cauRect", in.rect[0], in.rect[1], in.rect[2], in.surfaceY);
    prog.Uniform4("u_cauSun", in.toSunLocal.x, in.toSunLocal.y, in.toSunLocal.z, std::max(in.depth, 0.05f));
    // The derivative step: about a texel (finer steps alias the shortest waves into noise).
    prog.Uniform4("u_cauInfo", in.time, (float)in.waveCount, std::max(in.rect[2] / (float)kCausticSize, 0.02f), (float)kGpuGrid);
    // Cascade 0 only: the short waves of cascade 1 are finer than the picture's texels and would only add noise.
    prog.Uniform4("u_cauSize", std::max(p.patch, 0.1f), std::max(p.detailPatch, 0.1f), 1.0f, 0.0f);
    prog.Uniform("u_cauWave", in.waves, 16);
    if (fft) prog.Buffer("ocean", ocean);
    quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    prog.Submit(view, st);
    return tile;
}

TextureHandle WaterPasses::Caustics() const {
    return m_dev && m_causticRt.Valid() ? m_dev->RenderTargetColor(m_causticRt) : TextureHandle{};
}

RenderTargetHandle WaterPasses::ApplyUnderwater(std::uint16_t view, TextureHandle frame, int w, int h, TextureFormat format,
                                                const UnderwaterInput& in, const ScreenQuad& quad) {
    if (!m_dev || !m_underwater.Valid()) return RenderTargetHandle{};
    if (!EnsureFrameTarget(*m_dev, m_uwOut, m_uw, m_uh, m_uf, w, h, format)) { m_error = "underwater target: " + m_dev->LastError(); return RenderTargetHandle{}; }
    ViewDesc v;
    v.target = m_uwOut;
    v.width = w; v.height = h;
    m_dev->SetView(view, v);
    PassProgram& p = m_underwater;
    p.Uniform4("u_uvFlip", m_dev->GetCaps().originBottomLeft ? 0.0f : 1.0f);
    p.Uniform("u_uwInvVP", in.invViewProj.m);
    p.Uniform4("u_uwEye", in.eye.x, in.eye.y, in.eye.z, in.farDist);
    p.Uniform("u_uwPlane", in.plane);
    p.Uniform4("u_uwColor", in.color[0], in.color[1], in.color[2], 1.0f);
    p.Uniform4("u_uwSigma", in.sigma[0], in.sigma[1], in.sigma[2], 0.0f);
    p.Uniform4("u_uwCaustic", in.causticRect[0], in.causticRect[1], std::max(in.causticRect[2], 0.001f), in.causticStrength);
    float tu = 0.0f, tv = 0.0f;
    CausticTileOrigin(std::max(in.causticTile, 0), tu, tv);
    p.Uniform4("u_uwCaustic2", 0.0f, in.clarity, tu, tv);
    SamplerDesc lin;
    lin.clamp = true; lin.linear = true;
    SamplerDesc pt;
    pt.clamp = true; pt.linear = false;
    p.Texture("src", frame, lin);
    p.Texture("dist", in.distance, pt);
    p.Texture("caustic", in.caustics, lin);
    quad.Bind();
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    p.Submit(view, st);
    return m_uwOut;
}

} // namespace okr
} // namespace okay
