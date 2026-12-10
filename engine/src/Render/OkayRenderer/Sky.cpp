// OkayRenderer's physically based sky: the atmosphere's maths on the CPU, its lookup tables and the volumetric clouds on
// the GPU (Sky.hpp; the sources are named there). Our own code.
#include "okay/Render/OkayRenderer/Sky.hpp"

#include "okay/Math/Noise.hpp"
#include "okay/Render/OkayRenderer/ScreenEffects.hpp"   // EnsureFrameTarget

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>

namespace okay {
namespace okr {

namespace {
constexpr float kPi = 3.14159265358979f;

bool EnvOff(const char* name) {
    const char* v = std::getenv(name);
    return v && (v[0] == '0' || v[0] == 'o' || v[0] == 'O');
}

RenderState FullScreenState() {
    RenderState st;
    st.depth = RenderState::Depth::Off;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    return st;
}

float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
Vec3 ExpV(const Vec3& v) { return Vec3{std::exp(v.x), std::exp(v.y), std::exp(v.z)}; }
} // namespace

SkySettings::SkySettings() {
    if (EnvOff("OKAY_ATMOSPHERE")) atmosphere = false;
    if (EnvOff("OKAY_CLOUDS")) clouds = false;
}

// ---- the atmosphere on the CPU -----------------------------------------------------------------------------------------

namespace atmosphere {

Vec3 RayleighAt(const AtmosphereModel& m, float h) { return m.rayleighScattering * std::exp(-h / m.rayleighHeight); }
float MieAt(const AtmosphereModel& m, float h) { return m.mieScattering * std::exp(-h / m.mieHeight); }

Vec3 Extinction(const AtmosphereModel& m, float h) {
    const float mie = (m.mieScattering + m.mieAbsorption) * std::exp(-h / m.mieHeight);
    const float ozone = std::max(1.0f - std::fabs(h - m.ozoneCentre) / m.ozoneHalfWidth, 0.0f);
    return RayleighAt(m, h) + Vec3{mie, mie, mie} + m.ozoneAbsorption * ozone;
}

float DistanceToTop(const AtmosphereModel& m, float r, float mu) {
    const float disc = r * r * (mu * mu - 1.0f) + m.topRadius * m.topRadius;
    return std::max(-r * mu + std::sqrt(std::max(disc, 0.0f)), 0.0f);
}

float DistanceToGround(const AtmosphereModel& m, float r, float mu) {
    const float disc = r * r * (mu * mu - 1.0f) + m.groundRadius * m.groundRadius;
    if (mu >= 0.0f || disc < 0.0f) return -1.0f;
    return -r * mu - std::sqrt(disc);
}

Vec3 Transmittance(const AtmosphereModel& m, float r, float mu, int steps) {
    const float d = DistanceToTop(m, r, mu);
    steps = std::max(steps, 1);
    Vec3 depth{0, 0, 0};
    for (int i = 0; i < steps; ++i) {
        const float t = d * ((float)i + 0.5f) / (float)steps;
        const float h = std::sqrt(t * t + 2.0f * r * mu * t + r * r) - m.groundRadius;
        depth = depth + Extinction(m, h) * (d / (float)steps);
    }
    return ExpV(depth * -1.0f);
}

void TransmittanceUv(const AtmosphereModel& m, float r, float mu, float& u, float& v) {
    const float H = std::sqrt(m.topRadius * m.topRadius - m.groundRadius * m.groundRadius);
    const float rho = std::sqrt(std::max(r * r - m.groundRadius * m.groundRadius, 0.0f));
    const float d = DistanceToTop(m, r, mu);
    const float dmin = m.topRadius - r, dmax = rho + H;
    u = (dmax - dmin) > 0.0f ? Saturate((d - dmin) / (dmax - dmin)) : 0.0f;
    v = Saturate(rho / H);
}

void TransmittanceRMu(const AtmosphereModel& m, float u, float v, float& r, float& mu) {
    const float H = std::sqrt(m.topRadius * m.topRadius - m.groundRadius * m.groundRadius);
    const float rho = H * v;
    r = std::sqrt(rho * rho + m.groundRadius * m.groundRadius);
    const float dmin = m.topRadius - r, dmax = rho + H;
    const float d = dmin + u * (dmax - dmin);
    mu = d < 1e-4f ? 1.0f : std::max(-1.0f, std::min(1.0f, (H * H - rho * rho - d * d) / (2.0f * r * d)));
}

namespace {
// The sun's transmittance at radius r for sun zenith cosine mu: none behind the planet.
Vec3 SunThrough(const AtmosphereModel& m, float r, float mu, int steps) {
    const float horizon = -std::sqrt(std::max(1.0f - (m.groundRadius / r) * (m.groundRadius / r), 0.0f));
    if (mu <= horizon) return Vec3{0, 0, 0};
    return Transmittance(m, r, mu, steps);
}
} // namespace

Vec3 SingleScatteringRadiance(const AtmosphereModel& m, float altitudeKm, const Vec3& dir, const Vec3& toSun, int steps) {
    const float r0 = m.groundRadius + std::max(altitudeKm, 0.002f);
    const float mu = dir.y;
    const float dg = DistanceToGround(m, r0, mu);
    const float len = dg > 0.0f ? dg : DistanceToTop(m, r0, mu);
    const float c = Vec3::Dot(dir, toSun);
    const float phR = 3.0f / (16.0f * kPi) * (1.0f + c * c);
    const float g = m.mieG;
    const float phM = (1.0f - g * g) / (4.0f * kPi * std::pow(std::max(1.0f + g * g - 2.0f * g * c, 1e-4f), 1.5f));
    steps = std::max(steps, 1);
    Vec3 depth{0, 0, 0}, L{0, 0, 0};
    const float dt = len / (float)steps;
    for (int i = 0; i < steps; ++i) {
        const float t = dt * ((float)i + 0.5f);
        const Vec3 p = Vec3{0, r0, 0} + dir * t;
        const float pr = p.Magnitude();
        const float h = pr - m.groundRadius;
        const Vec3 ext = Extinction(m, h);
        const Vec3 Tv = ExpV((depth + ext * (0.5f * dt)) * -1.0f);
        const Vec3 Ts = SunThrough(m, pr, Vec3::Dot(p, toSun) / pr, 24);
        const Vec3 sc = RayleighAt(m, h) * phR + Vec3{1, 1, 1} * (MieAt(m, h) * phM);
        L = L + Tv * Ts * sc * dt;
        depth = depth + ext * dt;
    }
    return L;
}

Vec3 SunTransmittance(const AtmosphereModel& m, float altitudeKm, const Vec3& toSun) {
    const float r = m.groundRadius + std::max(altitudeKm, 0.002f);
    return SunThrough(m, r, toSun.y, 64);
}

Vec3 SkyAmbient(const AtmosphereModel& m, float altitudeKm, const Vec3& toSun) {
    // Cosine-weighted directions over the upper half: rings at elevations 10, 35 and 65 degrees (6 azimuths) and the zenith.
    Vec3 sum{0, 0, 0};
    float wsum = 0.0f;
    const float elev[3] = {10.0f, 35.0f, 65.0f};
    for (int e = 0; e < 3; ++e) {
        const float el = elev[e] * kPi / 180.0f;
        for (int a = 0; a < 6; ++a) {
            const float az = (float)a * kPi / 3.0f;
            const Vec3 d{std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az)};
            const float w = std::sin(el) * std::cos(el);   // cosine x the ring's share of the sphere
            sum = sum + SingleScatteringRadiance(m, altitudeKm, d, toSun, 16) * w;
            wsum += w;
        }
    }
    const float wz = 0.25f;
    sum = sum + SingleScatteringRadiance(m, altitudeKm, Vec3{0, 1, 0}, toSun, 16) * wz;
    wsum += wz;
    return sum * (2.0f / wsum);
}

} // namespace atmosphere

// ---- the clouds' noise ------------------------------------------------------------------------------------------------

std::vector<std::uint8_t> CloudNoise::WeatherMap(int size, std::uint32_t seed) {
    size = std::max(size, 4);
    const std::size_t n = (std::size_t)size * (std::size_t)size;
    std::vector<float> v(n, 0.0f);
    // Four octaves of periodic Perlin noise (4, 8, 16, 32 cells across the map), each its own seed.
    for (int o = 0; o < 4; ++o) {
        const NoiseField f(seed + (std::uint32_t)o * 7919u);
        const int period = 4 << o;
        const float amp = 1.0f / (float)(1 << o);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                v[(std::size_t)y * size + x] += amp * f.Perlin2((float)x * period / size, (float)y * period / size, period);
    }
    // Equalise: each texel's rank among all of them, so the values are spread evenly over 0..1.
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), (std::size_t)0);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return v[a] < v[b]; });
    std::vector<std::uint8_t> out(n * 4u);
    for (std::size_t i = 0; i < n; ++i) {
        // 1 .. 255 by rank: a cover of 1 (everything above 0) takes every texel, a cover of 0 none.
        const std::uint8_t b = (std::uint8_t)(1 + std::lround(254.0 * (double)i / (double)std::max<std::size_t>(n - 1, 1)));
        for (int c = 0; c < 4; ++c) out[order[i] * 4u + (std::size_t)c] = b;
    }
    return out;
}

float CloudNoise::CoveredFraction(const std::vector<std::uint8_t>& weather, float c) {
    const std::size_t n = weather.size() / 4u;
    if (n == 0) return 0.0f;
    std::size_t covered = 0;
    for (std::size_t i = 0; i < n; ++i) covered += weather[i * 4u] / 255.0f > 1.0f - c;
    return (float)covered / (float)n;
}

std::vector<std::uint8_t> CloudNoise::ShapeAtlas(int size, int tilesX, std::uint32_t seed) {
    size = std::max(size, 4);
    tilesX = std::max(tilesX, 1);
    const int tile = size + 2, tilesY = (size + tilesX - 1) / tilesX;
    const int W = tile * tilesX, H = tile * tilesY;
    std::vector<std::uint8_t> out((std::size_t)W * (std::size_t)H * 4u, 0);
    const NoiseField perlin(seed), worley(seed ^ 0x5bd1e995u);
    std::vector<float> r((std::size_t)size * size * size), g(r.size());
    for (int z = 0; z < size; ++z)
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                // Perlin fBm (periods 4, 8, 16) to 0..1, Worley (1 - nearest distance) at 4, 8, 16 cells, combined as
                // Perlin remapped from (Worley - 1)..1 (cloud-like puffs with a billowy inside); finer Worley for erosion.
                float p = 0.0f, w = 0.0f, wf = 0.0f, amp = 1.0f, norm = 0.0f;
                for (int o = 0; o < 3; ++o) {
                    const int per = 4 << o;
                    const float s = (float)per / (float)size;
                    p += amp * perlin.Perlin3(x * s, y * s, z * s, per);
                    w += amp * (1.0f - std::min(worley.Worley3(x * s, y * s, z * s, 1.0f, per).f1, 1.0f));
                    const int perF = 8 << o;
                    const float sf = (float)perF / (float)size;
                    wf += amp * (1.0f - std::min(worley.Worley3(x * sf + 0.37f, y * sf, z * sf, 1.0f, perF).f1, 1.0f));
                    norm += amp;
                    amp *= 0.5f;
                }
                p = Saturate(p / norm * 0.5f + 0.5f);
                w /= norm;
                wf /= norm;
                const std::size_t i = ((std::size_t)z * size + y) * size + x;
                r[i] = Saturate((p - (w - 1.0f)) / std::max(2.0f - w, 1e-3f));
                g[i] = Saturate(wf);
            }
    // Stretched to the whole 0..1 range (the remap leaves them in about 0.4..0.85).
    auto stretch = [](std::vector<float>& v) {
        const auto mm = std::minmax_element(v.begin(), v.end());
        const float lo = *mm.first, span = std::max(*mm.second - *mm.first, 1e-6f);
        for (float& x : v) x = (x - lo) / span;
    };
    stretch(r);
    stretch(g);
    for (int s = 0; s < size; ++s) {
        const int ox = (s % tilesX) * tile, oy = (s / tilesX) * tile;
        for (int ty = 0; ty < tile; ++ty)
            for (int tx = 0; tx < tile; ++tx) {
                const int x = (tx - 1 + size) % size, y = (ty - 1 + size) % size;   // the border wraps
                const std::size_t i = ((std::size_t)s * size + y) * size + x;
                std::uint8_t* px = &out[((std::size_t)(oy + ty) * W + (std::size_t)(ox + tx)) * 4u];
                px[0] = (std::uint8_t)std::lround(r[i] * 255.0f);
                px[1] = (std::uint8_t)std::lround(g[i] * 255.0f);
                px[2] = 0;
                px[3] = 255;
            }
    }
    return out;
}

// ---- AtmosphereLuts -----------------------------------------------------------------------------------------------------

bool AtmosphereLuts::Init(Device& dev) {
    Destroy();
    m_dev = &dev;
    for (int i = 0; i < 3; ++i)
        if (!m_prog[i].Build(dev, "atmosphere", std::string(), {{"MODE", (float)i}})) {
            m_error = "atmosphere program " + std::to_string(i) + ": " + m_prog[i].Error();
            Destroy();
            return false;
        }
    const int ws[3] = {kTransW, kMultiSize, kViewW}, hs[3] = {kTransH, kMultiSize, kViewH};
    for (int i = 0; i < 3; ++i) {
        RenderTargetDesc d;
        d.width = ws[i]; d.height = hs[i]; d.colorFormat = TextureFormat::RGBA16F; d.depth = false;
        m_rt[i] = dev.CreateRenderTarget(d);
        if (!m_rt[i].Valid()) { m_error = "no RGBA16F render target for the atmosphere's tables: " + dev.LastError(); Destroy(); return false; }
    }
    return true;
}

void AtmosphereLuts::Destroy() {
    for (auto& p : m_prog) p.Destroy();
    m_copy.Destroy();
    m_copyQuad.Destroy();
    if (m_dev) for (auto& t : m_rt) if (t.Valid()) m_dev->Destroy(t);
    for (auto& t : m_rt) t = RenderTargetHandle{};
    m_modelKey.clear();
    m_viewKey.clear();
    m_ready = false;
}

TextureHandle AtmosphereLuts::Transmittance() const { return m_dev && m_rt[0].Valid() ? m_dev->RenderTargetColor(m_rt[0]) : TextureHandle{}; }
TextureHandle AtmosphereLuts::MultipleScattering() const { return m_dev && m_rt[1].Valid() ? m_dev->RenderTargetColor(m_rt[1]) : TextureHandle{}; }
TextureHandle AtmosphereLuts::SkyView() const { return m_dev && m_rt[2].Valid() ? m_dev->RenderTargetColor(m_rt[2]) : TextureHandle{}; }

const char* const AtmosphereLuts::kUniformNames[AtmosphereLuts::kUniforms] = {
    "u_atmRadii", "u_atmRayleigh", "u_atmMie", "u_atmOzone", "u_atmGround", "u_atmLut", "u_atmFlip"};

void AtmosphereLuts::UniformValues(const AtmosphereModel& m, float v[kUniforms][4]) const {
    const float H = std::sqrt(m.topRadius * m.topRadius - m.groundRadius * m.groundRadius);
    const float flip = m_dev && !m_dev->GetCaps().originBottomLeft ? 1.0f : 0.0f;
    const float vals[kUniforms][4] = {
        {m.groundRadius, m.topRadius, H, m.ozoneHalfWidth},
        {m.rayleighScattering.x, m.rayleighScattering.y, m.rayleighScattering.z, m.rayleighHeight},
        {m.mieScattering, m.mieAbsorption, m.mieHeight, m.mieG},
        {m.ozoneAbsorption.x, m.ozoneAbsorption.y, m.ozoneAbsorption.z, m.ozoneCentre},
        {m.groundAlbedo.x, m.groundAlbedo.y, m.groundAlbedo.z, 0.0f},
        {(float)kTransW, (float)kTransH, (float)kMultiSize, (float)kViewW},
        {flip, 0.0f, 0.0f, 0.0f}};
    for (int i = 0; i < kUniforms; ++i) for (int k = 0; k < 4; ++k) v[i][k] = vals[i][k];
}

void AtmosphereLuts::Bind(PassProgram& p, const AtmosphereModel& m) const {
    float v[kUniforms][4];
    UniformValues(m, v);
    for (int i = 0; i < kUniforms; ++i) p.Uniform(kUniformNames[i], v[i]);
    SamplerDesc lin; lin.linear = true; lin.clamp = true;
    if (m_rt[0].Valid()) p.Texture("transLut", m_dev->RenderTargetColor(m_rt[0]), lin);
    if (m_rt[1].Valid()) p.Texture("multiLut", m_dev->RenderTargetColor(m_rt[1]), lin);
    if (m_rt[2].Valid()) p.Texture("skyLut", m_dev->RenderTargetColor(m_rt[2]), lin);
}

bool AtmosphereLuts::Update(const AtmosphereModel& m, const Vec3& toSun, float eyeAltitudeKm, const ScreenQuad& quad) {
    if (!m_dev || !m_rt[2].Valid() || !quad.Valid()) return false;
    Device& dev = *m_dev;
    const std::vector<float> modelKey = {
        m.groundRadius, m.topRadius, m.rayleighScattering.x, m.rayleighScattering.y, m.rayleighScattering.z, m.rayleighHeight,
        m.mieScattering, m.mieAbsorption, m.mieHeight, m.mieG, m.ozoneAbsorption.x, m.ozoneAbsorption.y, m.ozoneAbsorption.z,
        m.ozoneCentre, m.ozoneHalfWidth, m.groundAlbedo.x, m.groundAlbedo.y, m.groundAlbedo.z};
    const float alt = std::max(0.002f, std::min(eyeAltitudeKm, m.topRadius - m.groundRadius - 0.01f));
    const float sunY = std::max(-1.0f, std::min(1.0f, toSun.y));
    const std::vector<float> viewKey = {std::round(sunY * 1000.0f), std::round(alt * 100.0f)};
    const bool model = !m_ready || modelKey != m_modelKey;
    if (!model && viewKey == m_viewKey) return true;

    const int ws[3] = {kTransW, kMultiSize, kViewW}, hs[3] = {kTransH, kMultiSize, kViewH};
    std::uint16_t view = 0;
    for (int i = model ? 0 : 2; i < 3; ++i) {
        ViewDesc v;
        v.target = m_rt[i];
        v.width = ws[i]; v.height = hs[i];
        dev.SetView(view, v);
        PassProgram& p = m_prog[i];
        Bind(p, m);
        p.Uniform4("u_atmView", alt, sunY, (float)kViewH, 0.0f);
        quad.Bind();
        p.Submit(view, FullScreenState());
        ++view;
    }
    dev.Frame();
    if (dev.Failed()) { m_error = "the device failed while drawing the atmosphere's tables"; m_ready = false; return false; }
    m_modelKey = modelKey;
    m_viewKey = viewKey;
    m_eyeAlt = alt;
    m_ready = true;
    ++m_generation;
    m_sunColor = atmosphere::SunTransmittance(m, alt, toSun);
    m_ambient = atmosphere::SkyAmbient(m, alt, toSun);
    return true;
}

bool AtmosphereLuts::DebugRead(int which, std::vector<std::uint8_t>& rgba, int& w, int& h) {
    if (!m_dev || which < 0 || which > 2 || !m_rt[which].Valid()) return false;
    const int ws[3] = {kTransW, kMultiSize, kViewW}, hs[3] = {kTransH, kMultiSize, kViewH};
    w = ws[which]; h = hs[which];
    return ReadTextureBack(*m_dev, m_copy, m_copyQuad, m_dev->RenderTargetColor(m_rt[which]), w, h, rgba);
}

// ---- CloudLayer ---------------------------------------------------------------------------------------------------------

bool CloudLayer::Init(Device& dev) {
    Destroy();
    m_dev = &dev;
    for (int i = 0; i < kModes; ++i)
        if (!m_prog[i].Build(dev, "clouds", std::string(), {{"MODE", (float)i}})) {
            m_error = "clouds program " + std::to_string(i) + ": " + m_prog[i].Error();
            Destroy();
            return false;
        }
    // The dome of MODE 4: a grid of (azimuth, elevation) in 0..1, the vertex program places it on the layer's base.
    {
        const int na = 64, ne = 16;
        std::vector<float> v;
        for (int j = 0; j <= ne; ++j)
            for (int i = 0; i <= na; ++i) { v.push_back((float)i / na); v.push_back((float)j / ne); }
        std::vector<std::uint32_t> idx;
        for (int j = 0; j < ne; ++j)
            for (int i = 0; i < na; ++i) {
                const std::uint32_t a = (std::uint32_t)(j * (na + 1) + i), b = a + 1, c = a + (std::uint32_t)(na + 1), d = c + 1;
                idx.insert(idx.end(), {a, b, d, a, d, c});
            }
        VertexLayout L;
        L.Add(Attrib::Position, 2);
        m_dome = dev.CreateVertexBuffer(L, v.data(), (std::uint32_t)(v.size() / 2));
        m_domeIdx = dev.CreateIndexBuffer(idx.data(), (std::uint32_t)idx.size());
    }
    m_weather = CloudNoise::WeatherMap(kWeatherSize, 0x0c10d5u);
    TextureDesc wd;
    wd.width = wd.height = kWeatherSize;
    wd.sampler.linear = true; wd.sampler.clamp = false;
    m_weatherTex = dev.CreateTexture(wd, m_weather.data());
    const std::vector<std::uint8_t> shape = CloudNoise::ShapeAtlas(kShapeSize, kShapeTiles, 0x5a4e7u);
    TextureDesc sd;
    sd.width = (kShapeSize + 2) * kShapeTiles;
    sd.height = (kShapeSize + 2) * ((kShapeSize + kShapeTiles - 1) / kShapeTiles);
    sd.sampler.linear = true; sd.sampler.clamp = true;
    m_shapeTex = dev.CreateTexture(sd, shape.data());
    if (!m_weatherTex.Valid() || !m_shapeTex.Valid() || !m_dome.Valid() || !m_domeIdx.Valid()) {
        m_error = "the clouds' textures could not be made: " + dev.LastError();
        Destroy();
        return false;
    }
    m_ready = true;
    return true;
}

void CloudLayer::Destroy() {
    for (auto& p : m_prog) p.Destroy();
    m_copy.Destroy();
    m_copyQuad.Destroy();
    if (m_dev) {
        if (m_weatherTex.Valid()) m_dev->Destroy(m_weatherTex);
        if (m_shapeTex.Valid()) m_dev->Destroy(m_shapeTex);
        if (m_march.Valid()) m_dev->Destroy(m_march);
        if (m_shadow.Valid()) m_dev->Destroy(m_shadow);
        if (m_dome.Valid()) m_dev->Destroy(m_dome);
        if (m_domeIdx.Valid()) m_dev->Destroy(m_domeIdx);
        for (auto& h : m_hist) for (auto& t : h.rt) if (t.Valid()) m_dev->Destroy(t);
    }
    m_weatherTex = m_shapeTex = TextureHandle{};
    m_march = m_shadow = m_shadowAt = RenderTargetHandle{};
    m_dome = VertexBufferHandle{};
    m_domeIdx = IndexBufferHandle{};
    for (auto& h : m_hist) h = History{};
    m_mw = m_mh = 0;
    m_ready = m_drawn = false;
}

TextureHandle CloudLayer::Clouds() const {
    if (!m_dev || !m_drawn) return {};
    const History& h = m_hist[m_lastSlot];
    return h.rt[h.cur].Valid() ? m_dev->RenderTargetColor(h.rt[h.cur]) : TextureHandle{};
}


bool CloudLayer::Draw(std::uint16_t view, const CloudFrame& f, const SkySettings& s, const AtmosphereLuts& luts,
                      const ScreenQuad& quad) {
    m_drawn = false;
    if (!m_ready || !quad.Valid() || f.width <= 0 || f.height <= 0 || f.cover <= 0.0f) return false;
    Device& dev = *m_dev;
    const int qw = std::max(f.width / 2, 1), qh = std::max(f.height / 2, 1);
    if (!EnsureFrameTarget(dev, m_march, m_mw, m_mh, m_mf, qw, qh, TextureFormat::RGBA16F)) { m_error = "clouds: no march target"; return false; }
    const int slot = std::max(0, std::min(f.slot, kViews - 1));
    History& h = m_hist[slot];
    if (h.w != qw || h.h != qh) {   // a new size drops the history
        for (auto& t : h.rt) if (t.Valid()) dev.Destroy(t);
        h = History{};
        h.w = qw; h.h = qh;
    }
    for (auto& t : h.rt)
        if (!t.Valid()) {
            RenderTargetDesc d;
            d.width = qw; d.height = qh; d.colorFormat = TextureFormat::RGBA16F; d.depth = false;
            t = dev.CreateRenderTarget(d);
            if (!t.Valid()) { m_error = "clouds: no history target"; return false; }
        }
    const int next = 1 - h.cur;
    const bool prevOk = h.valid && f.historyOk;
    const float jitter = f.historyOk ? std::fmod((float)(f.frame % 64u) * 0.618034f, 1.0f) : 0.5f;
    // The shadow map's square: centred on the camera, snapped to its texels so it does not shimmer as the camera moves.
    const float kmPerUnit = std::max(s.metresPerUnit, 1e-6f) * 0.001f;
    const float side = s.cloudShadowSize / kmPerUnit;
    const float texel = side / (float)kShadowSize;
    m_shadowRect[0] = std::floor((f.eye.x - side * 0.5f) / texel) * texel;
    m_shadowRect[1] = std::floor((f.eye.z - side * 0.5f) / texel) * texel;
    m_shadowRect[2] = side;
    m_shadowRect[3] = s.cloudShadowStrength;
    SamplerDesc clampLin; clampLin.linear = true; clampLin.clamp = true;
    auto common = [&](PassProgram& p, float steps, float sunSteps) {
        SetCommon(p, f, s, luts, qw, qh, prevOk, jitter);
        p.Uniform4("u_clSteps", steps, sunSteps, s.cloudShadowShape ? 1.0f : 0.0f);
    };
    // The shadow map: into the caller's region (lit reads it there) or our own target.
    {
        ViewDesc v;
        if (f.shadowTarget.Valid() && f.shadowRegion[2] > 0 && f.shadowRegion[3] > 0) {
            m_shadowAt = f.shadowTarget;
            for (int k = 0; k < 4; ++k) m_shadowRegion[k] = f.shadowRegion[k];
            m_shadowTarget[0] = f.shadowTargetSize[0];
            m_shadowTarget[1] = f.shadowTargetSize[1];
        } else {
            if (!m_shadow.Valid()) {   // our own target, only where the caller gives none (frame buffers are few)
                RenderTargetDesc d;
                d.width = d.height = kShadowSize; d.depth = false;
                m_shadow = dev.CreateRenderTarget(d);
                if (!m_shadow.Valid()) { m_error = "clouds: no shadow target"; return false; }
            }
            m_shadowAt = m_shadow;
            m_shadowRegion[0] = m_shadowRegion[1] = 0;
            m_shadowRegion[2] = m_shadowRegion[3] = kShadowSize;
        }
        v.target = m_shadowAt;
        v.x = m_shadowRegion[0]; v.y = m_shadowRegion[1]; v.width = m_shadowRegion[2]; v.height = m_shadowRegion[3];
        dev.SetView(view, v);
        common(m_prog[2], 16.0f, 0.0f);   // 16 steps (with the shape noise unless cloudShadowShape is off)
        quad.Bind();
        m_prog[2].Submit(view, FullScreenState());
    }
    // The march.
    {
        ViewDesc v; v.target = m_march; v.width = qw; v.height = qh;
        dev.SetView((std::uint16_t)(view + 1), v);
        common(m_prog[0], 48.0f, 5.0f);
        quad.Bind();
        m_prog[0].Submit((std::uint16_t)(view + 1), FullScreenState());
    }
    // The resolve with the history.
    {
        ViewDesc v; v.target = h.rt[next]; v.width = qw; v.height = qh;
        dev.SetView((std::uint16_t)(view + 2), v);
        common(m_prog[1], 0.0f, 0.0f);
        m_prog[1].Texture("marched", dev.RenderTargetColor(m_march), clampLin);
        m_prog[1].Texture("history", dev.RenderTargetColor(h.rt[h.cur]), clampLin);
        quad.Bind();
        m_prog[1].Submit((std::uint16_t)(view + 2), FullScreenState());
    }
    h.cur = next;
    h.valid = true;
    m_lastSlot = slot;
    // (the drift one Draw ago: the cloud motion's other end; the first Draw has no motion of its own)
    m_prevOffset[0] = m_drawn ? m_last.offset[0] : f.offset[0];
    m_prevOffset[1] = m_drawn ? m_last.offset[1] : f.offset[1];
    m_drawn = true;
    m_last = f;
    m_lastSize[0] = qw; m_lastSize[1] = qh;
    return true;
}

void CloudLayer::SetCommon(PassProgram& p, const CloudFrame& f, const SkySettings& s, const AtmosphereLuts& luts, int qw, int qh,
                           bool prevOk, float jitter) const {
    const AtmosphereModel& m = s.model;
    const float kmPerUnit = std::max(s.metresPerUnit, 1e-6f) * 0.001f;
    const float eyeAlt = std::max(f.eye.y * kmPerUnit, 0.002f);
    const float scale = std::max(f.scale, 0.05f);
    const Vec3 sunT = s.atmosphere ? atmosphere::SunTransmittance(m, 0.5f * (s.cloudBottom + s.cloudTop), f.toSun)
                                   : Vec3{1, 1, 1} * Saturate(f.toSun.y * 4.0f);
    const Vec3 amb = (luts.Valid() ? luts.Ambient() : Vec3{0.03f, 0.04f, 0.06f}) * s.sunIlluminance;
    const bool fromTop = !m_dev->GetCaps().originBottomLeft;
    const Mat4 inv = f.vp.Inverse();
    SamplerDesc rep; rep.linear = true; rep.clamp = false;
    SamplerDesc clampLin; clampLin.linear = true; clampLin.clamp = true;
    p.Uniform("u_clInvVP", inv.m);
    p.Uniform("u_clPrevVP", f.prevVp.m);
    p.Uniform4("u_clEye", f.eye.x, f.eye.y, f.eye.z, eyeAlt);
    p.Uniform4("u_clLayer", s.cloudBottom, s.cloudTop, s.cloudExtinction, kmPerUnit);
    p.Uniform4("u_clCover", f.cover, f.density, s.cloudTile * scale, 4.0f * scale);
    p.Uniform4("u_clOffset", f.offset[0], f.offset[1], jitter, 0.0f);
    p.Uniform4("u_clSun", f.toSun.x, f.toSun.y, f.toSun.z, f.night ? 0.0f : s.sunIlluminance);
    p.Uniform4("u_clSunColor", sunT.x, sunT.y, sunT.z, 0.0f);
    p.Uniform4("u_clAmbient", amb.x, amb.y, amb.z, 0.0f);
    p.Uniform4("u_clSize", (float)qw, (float)qh, (float)((kShapeSize + 2) * kShapeTiles),
               (float)((kShapeSize + 2) * ((kShapeSize + kShapeTiles - 1) / kShapeTiles)));
    p.Uniform4("u_clFlip", fromTop ? 1.0f : 0.0f, m.groundRadius);
    p.Uniform4("u_clShadow", m_shadowRect[0], m_shadowRect[1], m_shadowRect[2], m_shadowRect[3]);
    p.Uniform4("u_clHist", s.cloudHistory, prevOk ? 1.0f : 0.0f);
    p.Texture("weather", m_weatherTex, rep);
    p.Texture("shape", m_shapeTex, clampLin);
}

bool CloudLayer::DrawCube(std::uint16_t view, int face, bool rowsFromTop, const CloudFrame& f, const SkySettings& s,
                          const AtmosphereLuts& luts, const ScreenQuad& quad) {
    if (!m_ready || !quad.Valid() || f.cover <= 0.0f) return false;
    PassProgram& p = m_prog[3];
    SetCommon(p, f, s, luts, 1, 1, false, 0.5f);
    p.Uniform4("u_clSteps", 16.0f, 2.0f);   // the environment is blurred and redrawn with the sun: few steps
    p.Uniform4("u_clCube", (float)face, rowsFromTop ? 1.0f : 0.0f);
    quad.Bind();
    RenderState st = FullScreenState();
    st.blend = RenderState::Blend::Alpha;
    p.Submit(view, st);
    return true;
}

bool CloudLayer::DrawInFrame(std::uint16_t view, const Mat4& deviceVp, const SkySettings& s, const AtmosphereLuts& luts,
                             bool linearOut) {
    if (!m_ready || !m_drawn || !m_dome.Valid() || !m_domeIdx.Valid()) return false;
    const TextureHandle clouds = Clouds();
    if (!clouds.Valid()) return false;
    PassProgram& p = m_prog[4];
    SetCommon(p, m_last, s, luts, m_lastSize[0], m_lastSize[1], false, 0.5f);
    p.Uniform("u_clPrevVP", deviceVp.m);
    p.Uniform4("u_clHist", 0.0f, 0.0f, linearOut ? 1.0f : 0.0f);
    SamplerDesc clampLin; clampLin.linear = true; clampLin.clamp = true;
    p.Texture("marched", clouds, clampLin);
    p.Texture("history", clouds, clampLin);
    m_dev->SetVertexBuffer(m_dome);
    m_dev->SetIndexBuffer(m_domeIdx);
    RenderState st;
    st.depth = RenderState::Depth::LessEqual;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    st.blend = RenderState::Blend::Alpha;
    p.Submit(view, st);
    return true;
}

bool CloudLayer::DrawMotion(std::uint16_t view, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp, const SkySettings& s,
                            const AtmosphereLuts& luts) {
    if (!m_ready || !m_drawn || !m_dome.Valid() || !m_domeIdx.Valid() || !m_prog[5].Valid()) return false;
    const TextureHandle clouds = Clouds();
    if (!clouds.Valid()) return false;
    PassProgram& p = m_prog[5];
    SetCommon(p, m_last, s, luts, m_lastSize[0], m_lastSize[1], false, 0.5f);
    p.Uniform("u_clPrevVP", jitDevice.m);
    p.Uniform("u_clMotionVP", vp.m);
    p.Uniform("u_clMotionPrevVP", prevVp.m);
    // A feature of the pattern now at world point P was at P + (this drift - the last) / km per world unit (the density
    // is read at P + drift).
    const float kmPerUnit = std::max(s.metresPerUnit, 1e-6f) * 0.001f;
    p.Uniform4("u_clDrift", (m_last.offset[0] - m_prevOffset[0]) / kmPerUnit, (m_last.offset[1] - m_prevOffset[1]) / kmPerUnit);
    SamplerDesc clampLin; clampLin.linear = true; clampLin.clamp = true;
    p.Texture("marched", clouds, clampLin);
    p.Texture("history", clouds, clampLin);
    m_dev->SetVertexBuffer(m_dome);
    m_dev->SetIndexBuffer(m_domeIdx);
    RenderState st;
    st.depth = RenderState::Depth::LessEqual;
    st.depthWrite = false;
    st.cull = RenderState::Cull::None;
    p.Submit(view, st);
    return true;
}

bool CloudLayer::DebugReadShadow(std::vector<std::uint8_t>& rgba, int& size) {
    if (!m_dev || !m_shadowAt.Valid()) return false;
    // The whole target, then the region (view coordinates: rows from the top, as the read-back's).
    const TextureHandle tex = m_dev->RenderTargetColor(m_shadowAt);
    int W = 0, H = 0;
    if (m_shadowAt.id == m_shadow.id) { W = H = kShadowSize; }
    else { W = m_shadowTarget[0]; H = m_shadowTarget[1]; }
    std::vector<std::uint8_t> all;
    if (W <= 0 || H <= 0 || !ReadTextureBack(*m_dev, m_copy, m_copyQuad, tex, W, H, all)) return false;
    size = m_shadowRegion[2];
    rgba.assign((std::size_t)size * (std::size_t)size * 4u, 0);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
            for (int c = 0; c < 4; ++c)
                rgba[((std::size_t)y * size + x) * 4u + c] =
                    all[((std::size_t)(m_shadowRegion[1] + y) * W + (std::size_t)(m_shadowRegion[0] + x)) * 4u + c];
    return true;
}

} // namespace okr
} // namespace okay
