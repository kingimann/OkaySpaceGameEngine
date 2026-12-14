// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's volumetric fog and light shafts (VolumetricFog.hpp). The far distance for exponential fog is where
// exp(-density x d) = 2 % (d = 3.912 / density), the linear fog's density is chosen to leave 2 % at its end. Our own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/VolumetricFog.hpp"

#include "okay/Render/MeshHash.hpp"
#include "okay/Render/OkayRenderer/EngineShaders.hpp"
#include "okay/Render/OkayRenderer/ScreenEffects.hpp"   // EnsureFrameTarget
#include "okay/Render/OkayRenderer/ShaderCompile.hpp"
#include "okay/Render/ShadowSetup.hpp"   // ChooseLights

#include <algorithm>
#include <cmath>
#include <vector>

namespace okay {
namespace okr {

std::vector<int> VolumetricFog::ChooseLights(const std::vector<LightSample>& lights, const Mat4& vp, const Vec3& eye,
                                             std::vector<std::uint8_t>& kept, std::size_t cap) {
    std::vector<LightSample> local;
    std::vector<int> place;
    for (std::size_t i = 0; i < lights.size(); ++i)
        if (lights[i].type == 1 || lights[i].type == 2) { local.push_back(lights[i]); place.push_back((int)i); }
    std::vector<int> order;
    okay::ChooseLights(local, vp, eye, cap, kept, order);
    for (int& o : order) o = place[(std::size_t)o];
    return order;
}

bool VolumetricFog::Init(Device& dev) {
    Destroy();
    m_error.clear();
    if (!dev.GetComputeCaps().compute) { m_error = "no compute on this device"; return false; }
    ShaderTarget target;
    std::string src, path;
    if (!ShaderTargetFor(dev.GetCaps().backend, target) || !EngineShaderSource("volfog", src, &path)) {
        m_error = "no volfog program for this backend";
        return false;
    }
    for (int mode = 0; mode < 2; ++mode) {
        oshader::ProgramOptions o;
        o.defines = {{"MODE", (float)mode}};
        o.spirv = target == ShaderTarget::Spirv;   // the same options as the exporter's precompile (its cache key)
        const ProgramBinaries b = BuildProgram(src, o, target, path.empty() ? "volfog.okayshader (built in)" : path);
        if (!b.ok) { m_error = b.error; Destroy(); return false; }
        ProgramHandle& p = mode == 0 ? m_scatter : m_integrate;
        p = dev.CreateComputeProgram(ToComputeProgramDesc(b));
        if (!p.Valid()) { m_error = "volfog: " + dev.LastError(); if (m_scatter.Valid()) dev.Destroy(m_scatter); m_scatter = {}; return false; }
        for (const oshader::ProgramBuffer& pb : b.info.buffers) {
            if (pb.name == (mode == 0 ? "cellsOut" : "cellsIn")) m_stage[mode][0] = pb.stage;
            if (pb.name == "result") m_stage[mode][1] = pb.stage;
            if (mode == 0 && pb.name == "probes") m_probesStage = pb.stage;
        }
    }
    m_dev = &dev;   // (the PassPrograms below take the device themselves)
    if (!m_atlasProg.Build(dev, "volfog_atlas") || !m_apply.Build(dev, "volfog_apply") || !m_quad.Make(dev)) {
        m_error = !m_atlasProg.Valid() ? m_atlasProg.Error() : !m_apply.Valid() ? m_apply.Error() : dev.LastError();
        Destroy();
        return false;
    }
    return true;
}

void VolumetricFog::Destroy() {
    if (m_dev) {
        if (m_scatter.Valid()) m_dev->Destroy(m_scatter);
        if (m_integrate.Valid()) m_dev->Destroy(m_integrate);
        if (m_cells.Valid()) m_dev->Destroy(m_cells);
        if (m_result.Valid()) m_dev->Destroy(m_result);
        if (m_atlas.Valid()) m_dev->Destroy(m_atlas);
        if (m_out.Valid()) m_dev->Destroy(m_out);
    }
    m_scatter = m_integrate = ProgramHandle{};
    m_cells = m_result = ComputeBufferHandle{};
    m_atlas = m_out = RenderTargetHandle{};
    m_cellCount = 0;
    m_aw = m_ah = m_ow = m_oh = 0;
    m_atlasProg.Destroy();
    m_apply.Destroy();
    m_debugCopy.Destroy();
    m_quad.Destroy();
    m_dev = nullptr;
}

float VolumetricFog::FarDistance(const VolumetricFogSettings& s, const VolumetricFogInput& in) {
    if (s.farDistance > 0.0f) return s.farDistance;
    float farDist = 200.0f;   // not "far": a macro in <windows.h>
    if (in.fogMode == 0) farDist = in.fogEnd;
    else if (in.fogDensity > 0.0f) farDist = 3.912f / in.fogDensity;   // 2 % left
    return std::min(std::max(farDist, s.nearDistance * 2.0f + 1.0f), 200.0f);
}

bool VolumetricFog::EnsureResources(const VolumetricFogSettings& s, int w, int h, TextureFormat format) {
    const int cols = std::max(s.columns, 1), rows = std::max(s.rows, 1), slices = std::min(std::max(s.slices, 1), 64);
    const std::uint32_t cells = (std::uint32_t)(cols * rows * slices);
    if (cells != m_cellCount || !m_cells.Valid()) {
        if (m_cells.Valid()) m_dev->Destroy(m_cells);
        if (m_result.Valid()) m_dev->Destroy(m_result);
        m_cells = m_dev->CreateComputeBuffer(cells);
        m_result = m_dev->CreateComputeBuffer(cells * 2u, nullptr, 2);
        m_cellCount = cells;
        ++m_made;
        if (!m_cells.Valid() || !m_result.Valid()) { m_error = "volfog buffers: " + m_dev->LastError(); m_cellCount = 0; return false; }
    }
    m_tiles = std::max(1, (int)std::ceil(std::sqrt((double)slices * rows / cols)));   // a roughly square atlas
    const int aw = m_tiles * cols, ah = ((slices + m_tiles - 1) / m_tiles) * rows;
    if (!m_atlas.Valid() || aw != m_aw || ah != m_ah) {
        if (m_atlas.Valid()) m_dev->Destroy(m_atlas);
        RenderTargetDesc d;
        d.width = aw; d.height = ah; d.colorFormat = TextureFormat::RGBA16F; d.depth = false;
        m_atlas = m_dev->CreateRenderTarget(d);
        m_aw = aw; m_ah = ah;
        ++m_made;
        if (!m_atlas.Valid()) { m_error = "volfog atlas: " + m_dev->LastError(); return false; }
    }
    if (!EnsureFrameTarget(*m_dev, m_out, m_ow, m_oh, m_of, w, h, format)) { m_error = "volfog target: " + m_dev->LastError(); return false; }
    return true;
}

bool VolumetricFog::DebugReadAtlas(std::vector<std::uint8_t>& rgba) {
    if (!m_dev || !m_atlas.Valid() || m_aw <= 0 || m_ah <= 0) return false;
    return ReadTextureBack(*m_dev, m_debugCopy, m_quad, m_dev->RenderTargetColor(m_atlas), m_aw, m_ah, rgba);
}

RenderTargetHandle VolumetricFog::Apply(std::uint16_t& view, const VolumetricFogSettings& s, const VolumetricFogInput& in,
                                        TextureHandle frame, TextureHandle depth, int w, int h, TextureFormat format) {
    m_passes = 0;
    m_reused = false;
    if (!m_dev || !frame.Valid() || !depth.Valid() || w <= 0 || h <= 0) { m_error = "volfog: nothing to work on"; return {}; }
    if (!EnsureResources(s, w, h, format)) return {};
    Device& dev = *m_dev;
    const int cols = std::max(s.columns, 1), rows = std::max(s.rows, 1), slices = std::min(std::max(s.slices, 1), 64);
    const float nearD = std::max(s.nearDistance, 0.01f), farD = std::max(FarDistance(s, in), nearD * 1.01f);
    const float grid[4] = {(float)cols, (float)rows, (float)slices, (float)m_tiles};
    const float range[4] = {nearD, farD, std::log(farD / nearD), 0.0f};
    const Mat4 inv = in.vp.Inverse();
    const float eye[4] = {in.eye.x, in.eye.y, in.eye.z, 0.0f};
    const float fog[4] = {in.fogColor[0], in.fogColor[1], in.fogColor[2], (float)in.fogMode};
    const float fogP[4] = {in.fogStart, in.fogEnd, in.fogDensity, s.lightStrength};
    const float fogH[4] = {in.fogHeight, in.fogFalloff, 0.0f, 0.0f};
    const float sun[4] = {in.toSun.x, in.toSun.y, in.toSun.z, in.sun ? 1.0f : 0.0f};
    const float sunC[4] = {in.sunColor[0], in.sunColor[1], in.sunColor[2], std::min(std::max(s.sunPhase, -0.95f), 0.95f)};
    const int casc = std::min(std::max(in.cascades, 0), 4);
    const bool shadow = casc > 0 && in.cascadeMatrices && in.cascadeSpheres && in.shadowMap.Valid();
    const float shadowU[4] = {shadow ? 1.0f : 0.0f, (float)std::max(casc, 1), 0.0f, 0.0f};
    float casM[16 * 4] = {}, casS[4 * 4] = {};
    if (shadow) { std::copy(in.cascadeMatrices, in.cascadeMatrices + 16 * casc, casM); std::copy(in.cascadeSpheres, in.cascadeSpheres + 4 * casc, casS); }
    const float lightCount[4] = {(float)std::min(std::max(in.lights, 0), 8), 0.0f, 0.0f, 0.0f};
    const bool local = in.localShadowMap.Valid() && in.localMatrices;
    float localM[16 * 16] = {};
    if (local) std::copy(in.localMatrices, in.localMatrices + 16 * 16, localM);
    const float localAtlas[4] = {local ? 1.0f : 0.0f, in.localRowsFromBottom ? 1.0f : 0.0f, (float)std::max(in.localGrid, 1), 0.0f};
    const bool gi = in.giProbes.Valid() && in.giStride > 0.0f;
    const float giU[4] = {gi ? 1.0f : 0.0f, in.giStride, std::max(in.giAmbient, 0.01f), in.giGrid[3]};
    // The aerial perspective: the atmosphere's air in each cell (coefficients per km to per world unit, stretched by the
    // sky's aerialScale), lit through its tables.
    const bool atm = in.atmosphere && in.sky && in.atmosphere->Valid();
    const float kmPerUnit = atm ? std::max(in.sky->metresPerUnit, 1e-6f) * 0.001f : 0.0f;
    const float atmU[4] = {atm ? 1.0f : 0.0f, atm ? kmPerUnit * std::max(in.sky->aerialScale, 0.0f) : 0.0f, kmPerUnit,
                           atm ? in.sky->sunIlluminance : 0.0f};
    float av[AtmosphereLuts::kUniforms][4] = {};
    if (atm) in.atmosphere->UniformValues(in.sky->model, av);
    const bool cloud = in.cloudShadow.Valid();
    const float cloudRect[4] = {cloud ? 1.0f : 0.0f, in.cloudRect[0], in.cloudRect[1], std::max(in.cloudRect[2], 1e-3f)};

    // Last frame's cells again when nothing they are made from changed: every value the two compute programs read, the
    // pictures they sample (their handles; the shadow pictures' contents by shadowsKept), the buffers and the atlas. GI
    // probes and the clouds' shadow change on their own, so with either the cells are made every frame. The atlas keeps
    // its texels between frames, so the apply pass alone gives the same picture.
    std::uint64_t key = 0;
    if (in.shadowsKept && !gi && !cloud) {
        auto add = [&key](const void* p, std::size_t n) { key = meshhash::Bytes(p, n, key); };
        key = meshhash::Bytes(&m_made, sizeof m_made);
        add(grid, sizeof grid); add(range, sizeof range); add(inv.m, sizeof inv.m); add(eye, sizeof eye); add(fog, sizeof fog);
        add(fogP, sizeof fogP); add(fogH, sizeof fogH); add(sun, sizeof sun); add(sunC, sizeof sunC); add(shadowU, sizeof shadowU);
        add(casM, sizeof casM); add(casS, sizeof casS); add(lightCount, sizeof lightCount);
        add(in.lightPos, sizeof in.lightPos); add(in.lightDir, sizeof in.lightDir); add(in.lightColor, sizeof in.lightColor);
        add(in.lightCone, sizeof in.lightCone); add(in.lightShadow, sizeof in.lightShadow); add(localM, sizeof localM);
        add(localAtlas, sizeof localAtlas); add(atmU, sizeof atmU); add(av, sizeof av);
        const std::uint32_t pics[4] = {shadow ? in.shadowMap.id : 0u, local ? in.localShadowMap.id : 0u,
                                       atm ? in.atmosphere->Transmittance().id : 0u, atm ? in.atmosphere->MultipleScattering().id : 0u};
        add(pics, sizeof pics);
        key |= 1u;   // never 0 (0: nothing kept)
    }
    const bool reuse = key != 0 && key == m_key;
    m_key = key;
    m_reused = reuse;
    auto set = [&](ProgramHandle p, const char* name, const float* v, std::uint16_t n = 1) { dev.SetUniform(dev.FindUniform(p, name), v, n); };
    for (int mode = 0; mode < 2 && !reuse; ++mode) {
        const ProgramHandle p = mode == 0 ? m_scatter : m_integrate;
        set(p, "u_vfGrid", grid);
        set(p, "u_vfRange", range);
        if (mode == 0) {
            set(p, "u_vfInvViewProj", inv.m);
            set(p, "u_vfEye", eye);
            set(p, "u_vfFog", fog);
            set(p, "u_vfFogParams", fogP);
            set(p, "u_vfFogHeight", fogH);
            set(p, "u_vfSun", sun);
            set(p, "u_vfSunColor", sunC);
            set(p, "u_vfShadow", shadowU);
            set(p, "u_vfCascade", casM, 4);
            set(p, "u_vfCascadeSphere", casS, 4);
            set(p, "u_vfLightCount", lightCount);
            set(p, "u_vfLightPos", in.lightPos, 8);
            set(p, "u_vfLightDir", in.lightDir, 8);
            set(p, "u_vfLightColor", in.lightColor, 8);
            set(p, "u_vfLightCone", in.lightCone, 8);
            set(p, "u_vfLocalShadow", in.lightShadow, 8);
            set(p, "u_vfLocalMatrix", localM, 16);
            set(p, "u_vfLocalAtlas", localAtlas);
            SamplerDesc cmp; cmp.clamp = true; cmp.compareLessEqual = true;
            if (shadow) dev.SetTexture(0, dev.FindUniform(p, "s_shadowMap"), in.shadowMap, cmp);
            if (local) dev.SetTexture(1, dev.FindUniform(p, "s_localShadowMap"), in.localShadowMap, cmp);
            set(p, "u_vfGi", giU);
            set(p, "u_vfGiGrid", in.giGrid);
            set(p, "u_vfGiOrigin", in.giOrigin);
            if (m_probesStage >= 0) dev.SetComputeBuffer((std::uint8_t)m_probesStage, gi ? in.giProbes : m_result, BufferAccess::Read);
            set(p, "u_vfAtm", atmU);
            set(p, "u_vfCloudRect", cloudRect);
            set(p, "u_vfCloudUv", in.cloudUv);
            if (cloud) {
                SamplerDesc lin; lin.clamp = true; lin.linear = true;
                dev.SetTexture(4, dev.FindUniform(p, "s_cloudShadow"), in.cloudShadow, lin);
            }
            if (atm) {
                for (int k = 0; k < AtmosphereLuts::kUniforms; ++k) set(p, AtmosphereLuts::kUniformNames[k], av[k]);
                SamplerDesc lin; lin.clamp = true; lin.linear = true;
                dev.SetTexture(2, dev.FindUniform(p, "s_transLut"), in.atmosphere->Transmittance(), lin);
                dev.SetTexture(3, dev.FindUniform(p, "s_multiLut"), in.atmosphere->MultipleScattering(), lin);
            }
            dev.SetComputeBuffer((std::uint8_t)m_stage[0][0], m_cells, BufferAccess::Write);
            dev.Dispatch(view, p, (m_cellCount + 63) / 64);
        } else {
            dev.SetComputeBuffer((std::uint8_t)m_stage[1][0], m_cells, BufferAccess::Read);
            dev.SetComputeBuffer((std::uint8_t)m_stage[1][1], m_result, BufferAccess::Write);
            dev.Dispatch(view, p, ((std::uint32_t)(cols * rows) + 63) / 64);
        }
        ++m_passes;
    }
    // The cells into the atlas: one instanced one-texel quad per cell (in the same view, after the dispatches).
    if (!reuse) {
        ViewDesc v;
        v.target = m_atlas;
        v.width = m_aw; v.height = m_ah;
        v.clearColor = true; v.clear[3] = 1.0f;   // T = 1 where no cell writes
        dev.SetView(view, v);
        m_atlasProg.Uniform4("u_vfAtlas", (float)m_aw, (float)m_ah);
        m_quad.Bind();
        dev.SetInstanceBuffer(m_result, 0, m_cellCount);
        RenderState st;
        st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
        m_atlasProg.Submit(view, st);
        ++view;
        ++m_passes;
    }
    // Applied to the frame by distance.
    {
        ViewDesc v;
        v.target = m_out;
        v.width = w; v.height = h;
        dev.SetView(view, v);
        m_apply.Uniform4("u_uvFlip", dev.GetCaps().originBottomLeft ? 0.0f : 1.0f);
        m_apply.Uniform("u_vfGrid", grid);
        m_apply.Uniform("u_vfRange", range);
        m_apply.Uniform4("u_vfAtlas", (float)m_aw, (float)m_ah);
        m_apply.Uniform4("u_vfDepth", in.depthFar);
        SamplerDesc nearest; nearest.linear = false; nearest.clamp = true;
        SamplerDesc linear; linear.clamp = true;
        m_apply.Texture("frame", frame, nearest);
        m_apply.Texture("depth", depth, nearest);
        m_apply.Texture("atlas", dev.RenderTargetColor(m_atlas), linear);
        m_quad.Bind();
        RenderState st;
        st.depth = RenderState::Depth::Off; st.depthWrite = false; st.cull = RenderState::Cull::None;
        m_apply.Submit(view, st);
        ++view;
        ++m_passes;
    }
    return m_out;
}

} // namespace okr
} // namespace okay
