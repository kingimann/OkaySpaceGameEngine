#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's physically based sky (docs/rendering/okay_renderer.md, "Sky: atmosphere and clouds"): what SkyPass draws
// in the Procedural sky mode when the atmosphere is on.
//   * The atmosphere: Rayleigh and Mie scattering and an ozone layer over a round planet, as lookup tables drawn on the
//     GPU (atmosphere.okayshader): the transmittance table (light left after a straight path to the top of the atmosphere,
//     by height and angle), the multiple scattering table (the light scattered more than once, by height and sun angle)
//     and the sky-view table (the sky's colour in every direction seen from the camera, for the sun as it is now). The
//     first two change only with the atmosphere's make-up, the third with the sun and the camera's height.
//   * The clouds: one layer of volumetric cloud, ray-marched at a quarter of the pixels (clouds.okayshader), its density
//     from noise textures made with the engine's NoiseField, lit by the sun with a Henyey-Greenstein phase and an
//     approximation of multiple scattering, steadied over frames by reprojection, and a top-down cloud shadow map that
//     darkens the ground in lit.okayshader.
// Written from E. Bruneton and F. Neyret, "Precomputed Atmospheric Scattering" (EGSR 2008: the transmittance table and
// its parameterisation by height and angle, single scattering), S. Hillaire, "A Scalable and Production Ready Sky and
// Atmosphere Rendering Technique" (EGSR 2020: the multiple scattering table as an isotropic second order integral
// divided by 1 - f_ms, the sky-view table and its horizon-weighted latitude mapping, the Earth-like coefficients),
// A. Schneider, "The Real-time Volumetric Cloudscapes of Horizon Zero Dawn" (SIGGRAPH 2015 course: a weather map for
// coverage, a height profile, the "powder" darkening of cloud edges facing the sun, temporal reprojection) and
// M. Wrenninge et al., "Oz: The Great and Volumetric" (SIGGRAPH 2013 talk: multiple scattering as a sum of octaves with
// smaller extinction and a flatter phase). The physical coefficients are measured numbers quoted in those papers. Our
// own code.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/FramePasses.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace okay {
namespace okr {

// ---- the atmosphere's make-up and its maths on the CPU (the tests' reference; the fog's and clouds' sun colour) -------

/// An Earth-like atmosphere. Lengths in kilometres, coefficients per kilometre.
struct AtmosphereModel {
    float groundRadius = 6360.0f;
    float topRadius = 6460.0f;
    Vec3 rayleighScattering{5.802e-3f, 13.558e-3f, 33.1e-3f};
    float rayleighHeight = 8.0f;           ///< the density falls by e every this many km
    float mieScattering = 3.996e-3f;
    float mieAbsorption = 4.40e-3f;
    float mieHeight = 1.2f;
    float mieG = 0.8f;                     ///< the Mie phase's Henyey-Greenstein g
    Vec3 ozoneAbsorption{0.650e-3f, 1.881e-3f, 0.085e-3f};
    float ozoneCentre = 25.0f;             ///< the ozone layer: a tent, 1 at this height
    float ozoneHalfWidth = 15.0f;          ///< falling to 0 this far above and below it
    Vec3 groundAlbedo{0.3f, 0.3f, 0.3f};
};

/// The settings of the sky's physical parts (SceneRenderer::ScreenSettings::sky). On by default (rule 17); switches back:
/// OKAY_ATMOSPHERE=0 (the analytic gradient sky), OKAY_CLOUDS=0 (the flat value-noise cloud layer).
struct SkySettings {
    bool atmosphere = true;
    bool clouds = true;
    AtmosphereModel model;
    float sunIlluminance = 16.0f;          ///< the sun's brightness above the atmosphere (the sky's linear light scale);
                                           ///< the scene renderer sets it, and the ground albedo, from the scene each frame
    float metresPerUnit = 1.0f;            ///< world units to the atmosphere's metres (the camera's height, the clouds)
    float aerialScale = 1.0f;              ///< stretches distances for the aerial perspective in the volumetric fog
    float cloudBottom = 1.5f, cloudTop = 4.0f;   ///< the cloud layer, km above the ground
    float cloudExtinction = 30.0f;         ///< per km at full density
    float cloudTile = 24.0f;               ///< km one weather map tile covers (times RenderSettings::cloudScale)
    float cloudHistory = 0.88f;            ///< how much of the reprojected last frames each frame keeps (0: none)
    float cloudShadowSize = 8.0f;          ///< km across the cloud shadow map
    float cloudShadowStrength = 0.85f;     ///< 1: a fully dense cloud leaves no sunlight on the ground
    /// >= 0: the sky's clock in seconds (the clouds' drift, the stars' twinkle) instead of real time, so a frame depends
    /// on nothing but its inputs (tests pin it); < 0: real time.
    double clockSeconds = -1.0;
    bool cloudShadowShape = true;          ///< the shadow follows the clouds' shapes (false: their coverage only, cheaper)
    bool cloudShadows = true;              ///< the clouds' shadow on the sun's light and in the fog at all (DisplaySettings' "Cloud shadows")
    bool cloudsInFrame = true;             ///< depth-tested against the meshes (false: always behind them, as the sky)
    bool cloudsInEnvironment = true;       ///< in the environment light and reflections (false: the flat layer there)
    SkySettings();                         ///< reads OKAY_ATMOSPHERE and OKAY_CLOUDS
};

namespace atmosphere {
/// Extinction (scattering + absorption) per km at `altitudeKm` above the ground.
Vec3 Extinction(const AtmosphereModel& m, float altitudeKm);
/// Rayleigh scattering per km, and Mie scattering per km, at `altitudeKm`.
Vec3 RayleighAt(const AtmosphereModel& m, float altitudeKm);
float MieAt(const AtmosphereModel& m, float altitudeKm);
/// Distance from radius `r` along a ray of zenith cosine `mu` to the top of the atmosphere, and to the ground (< 0: none).
float DistanceToTop(const AtmosphereModel& m, float r, float mu);
float DistanceToGround(const AtmosphereModel& m, float r, float mu);
/// Transmittance from radius `r` to the top of the atmosphere along zenith cosine `mu`, integrated numerically with
/// `steps` midpoint steps (the transmittance table's texels hold this). A ray that hits the ground counts as reaching
/// the top through it (the table is only read for rays that do not).
Vec3 Transmittance(const AtmosphereModel& m, float r, float mu, int steps = 256);
/// The transmittance table's coordinates (0..1, before the half-texel inset) of (r, mu), and back (Bruneton & Neyret's
/// mapping: x_mu by the distance to the top between its least and greatest at r, x_r by the distance to the horizon).
void TransmittanceUv(const AtmosphereModel& m, float r, float mu, float& u, float& v);
void TransmittanceRMu(const AtmosphereModel& m, float u, float v, float& r, float& mu);
/// The sky's radiance by single scattering only (Rayleigh + Mie, sun of illuminance 1 above the atmosphere) seen from
/// `altitudeKm` towards unit `dir`, the sun towards unit `toSun`: the tests' reference for the sky-view table's shape.
Vec3 SingleScatteringRadiance(const AtmosphereModel& m, float altitudeKm, const Vec3& dir, const Vec3& toSun,
                              int steps = 48);
/// The sun's colour seen from `altitudeKm`: its transmittance through the atmosphere (0 below the horizon).
Vec3 SunTransmittance(const AtmosphereModel& m, float altitudeKm, const Vec3& toSun);
/// The light the sky gives a level surface's worth of ambient: the cosine-weighted mean sky radiance over the upper
/// half (single scattering doubled for the light scattered more than once, an approximation), sun illuminance 1.
Vec3 SkyAmbient(const AtmosphereModel& m, float altitudeKm, const Vec3& toSun);
} // namespace atmosphere

// ---- the clouds' noise (CPU, from NoiseField) --------------------------------------------------------------------------

/// The cloud noise textures: made once on the CPU with okay::NoiseField (periodic, so they tile).
struct CloudNoise {
    /// The weather map: `size` x `size` coverage values, equalised so that exactly a fraction c of its texels lie above
    /// 1 - c (so RenderSettings::cloudCover c covers about c of the sky). R8 values in an RGBA8 picture (r = g = b = a).
    static std::vector<std::uint8_t> WeatherMap(int size, std::uint32_t seed);
    /// The shape noise: a `size`^3 volume (Perlin-Worley in r, finer Worley in g) packed as `size` slices in tiles of
    /// (size + 2)^2 texels (one texel of wrap-around border so filtering never reads the next slice), `tilesX` tiles
    /// across. RGBA8, (size + 2) * tilesX wide and (size + 2) * ceil(size / tilesX) high.
    static std::vector<std::uint8_t> ShapeAtlas(int size, int tilesX, std::uint32_t seed);
    /// The fraction of weather map texels a coverage `c` covers (their value above 1 - c).
    static float CoveredFraction(const std::vector<std::uint8_t>& weather, float c);
};

// ---- the GPU side ------------------------------------------------------------------------------------------------------

/// The atmosphere's three lookup tables (atmosphere.okayshader MODE 0, 1, 2), RGBA16F render targets.
class AtmosphereLuts {
public:
    static constexpr int kTransW = 256, kTransH = 64;
    static constexpr int kMultiSize = 32;
    static constexpr int kViewW = 192, kViewH = 108;

    ~AtmosphereLuts() { Destroy(); }
    /// Build the three programs. False (Error()) where a program does not build or the device has no RGBA16F targets.
    bool Init(Device& dev);
    void Destroy();
    bool Valid() const { return m_ready; }
    /// Draw what changed: the transmittance and multiple scattering tables when the model changed, the sky-view table when
    /// the sun moved (about 0.06 degree) or the camera's height changed by 10 m. Uses views 0..2 and its own Frame() (as the
    /// environment bake: before the frame's views). True when the tables are ready.
    bool Update(const AtmosphereModel& m, const Vec3& toSun, float eyeAltitudeKm, const ScreenQuad& quad);
    TextureHandle Transmittance() const;
    TextureHandle MultipleScattering() const;
    TextureHandle SkyView() const;
    /// Counts each sky-view redraw (the environment bake keys on it: a new sky is a new environment).
    std::uint32_t Generation() const { return m_generation; }
    float EyeAltitude() const { return m_eyeAlt; }
    /// The CPU's colours for this sun (sun illuminance 1): its transmittance at the camera and the sky's ambient.
    const Vec3& SunColor() const { return m_sunColor; }
    const Vec3& Ambient() const { return m_ambient; }
    /// Read a table back (tests): RGBA8 top-down of the table's (linear) values, clamped to 0..1. `which` 0..2.
    bool DebugRead(int which, std::vector<std::uint8_t>& rgba, int& w, int& h);
    /// The atmosphere's uniforms every program that reads the tables shares (u_atmRadii, u_atmRayleigh, u_atmMie,
    /// u_atmOzone, u_atmLut) and the tables bound as transLut / multiLut / skyLut where the program has them.
    void Bind(PassProgram& p, const AtmosphereModel& m) const;
    /// Those uniforms' names and values (for programs set through the device directly: the volumetric fog).
    static constexpr int kUniforms = 7;
    static const char* const kUniformNames[kUniforms];
    void UniformValues(const AtmosphereModel& m, float v[kUniforms][4]) const;
    const std::string& Error() const { return m_error; }

private:
    Device* m_dev = nullptr;
    PassProgram m_prog[3];
    RenderTargetHandle m_rt[3];
    PassProgram m_copy;
    ScreenQuad m_copyQuad;
    std::vector<float> m_modelKey, m_viewKey;
    bool m_ready = false;
    std::uint32_t m_generation = 0;
    float m_eyeAlt = 0.0f;
    Vec3 m_sunColor{1, 1, 1}, m_ambient{0, 0, 0};
    std::string m_error;
};

/// What the clouds need from the frame.
struct CloudFrame {
    Mat4 vp;               ///< the camera without the jitter, OpenGL clip space
    Mat4 prevVp;           ///< last frame's (reprojection)
    Vec3 eye;
    Vec3 toSun{0, 1, 0};
    int width = 0, height = 0;   ///< the frame
    int slot = 0;          ///< the view slot (one history per slot, as TAA's)
    std::uint64_t frame = 0;
    bool historyOk = true; ///< prevVp is this camera's: the last frames are blended in (else a fixed start, no history)
    float cover = 0, density = 0.6f, scale = 1.0f;   ///< RenderSettings::cloudCover / cloudDensity / cloudScale
    float offset[2] = {0, 0};                        ///< the drift (km)
    bool night = false;
    /// Where the shadow map goes: a region of this target (view coordinates, LightDataTarget region 4, which lit reads);
    /// invalid: the layer's own kShadowSize target.
    RenderTargetHandle shadowTarget;
    int shadowTargetSize[2] = {0, 0};
    int shadowRegion[4] = {0, 0, 0, 0};
};

/// The volumetric cloud layer (clouds.okayshader MODE 0 march, 1 temporal resolve, 2 shadow map, 3 a cube face of the
/// environment, 4 the dome that puts the clouds inside the frame, 5 the clouds' own motion in the motion picture).
class CloudLayer {
public:
    static constexpr int kViews = 4;
    static constexpr int kModes = 6;
    static constexpr int kWeatherSize = 128, kShapeSize = 32, kShapeTiles = 8, kShadowSize = 128;
    ~CloudLayer() { Destroy(); }
    bool Init(Device& dev);
    void Destroy();
    bool Valid() const { return m_ready; }
    /// Submit the shadow map, the march and the resolve into views `view`, `view + 1`, `view + 2` (before the colour view).
    /// False when nothing was drawn (no cover, or a target could not be made).
    bool Draw(std::uint16_t view, const CloudFrame& f, const SkySettings& s, const AtmosphereLuts& luts,
              const ScreenQuad& quad);
    /// The clouds into cube face `face` of the environment (alpha-blended over the sky the caller drew in `view`), seen
    /// from the camera's height with `f`'s cover, sun and drift; few steps (16, 2 towards the sun), no history.
    bool DrawCube(std::uint16_t view, int face, bool rowsFromTop, const CloudFrame& f, const SkySettings& s,
                  const AtmosphereLuts& luts, const ScreenQuad& quad);
    /// The last Draw's clouds inside the frame (`view`, after the meshes): the dome at the layer's base, depth-tested
    /// against the meshes with `deviceVp` (the colour pass's view-projection, jitter and the device's clip space included),
    /// blended over them. False when no clouds were drawn this frame.
    bool DrawInFrame(std::uint16_t view, const Mat4& deviceVp, const SkySettings& s, const AtmosphereLuts& luts, bool linearOut);
    /// Round 13: the clouds' own motion into the motion picture (`view`, its target bound by the caller, after the sky's
    /// motion): where the last Draw's clouds cover more than half the light, the motion of the cloud point at the layer's
    /// base between last frame and this one, the drift of the pattern (CloudFrame::offset) included. `jitDevice`: the
    /// frame's jittered view-projection in the device's clip space (what rasterizes); `vp` / `prevVp` without the jitter,
    /// OpenGL clip space. Written with alpha 0.25, as the sky's (no surface). False when no clouds were drawn.
    bool DrawMotion(std::uint16_t view, const Mat4& jitDevice, const Mat4& vp, const Mat4& prevVp, const SkySettings& s,
                    const AtmosphereLuts& luts);
    /// The resolved clouds of the last Draw: (light rgb, transmittance), a quarter of the frame's pixels.
    TextureHandle Clouds() const;
    /// Where the last Draw's shadow map (r: the sunlight left, 1 clear) lies on the ground: x, z of its corner and its side,
    /// in world units.
    const float* ShadowRect() const { return m_shadowRect; }
    /// Read the last shadow map back (tests): RGBA8 top-down, `size` x `size`.
    bool DebugReadShadow(std::vector<std::uint8_t>& rgba, int& size);
    const std::vector<std::uint8_t>& WeatherMap() const { return m_weather; }
    const std::string& Error() const { return m_error; }

private:
    void SetCommon(PassProgram& p, const CloudFrame& f, const SkySettings& s, const AtmosphereLuts& luts, int qw, int qh,
                   bool prevOk, float jitter) const;
    Device* m_dev = nullptr;
    PassProgram m_prog[kModes];
    PassProgram m_copy;
    ScreenQuad m_copyQuad;
    VertexBufferHandle m_dome;
    IndexBufferHandle m_domeIdx;
    CloudFrame m_last;
    float m_prevOffset[2] = {0, 0};
    void SubmitDome(PassProgram& p, std::uint16_t view, TextureHandle clouds, RenderState::Blend blend);   // round 13: the drift of the Draw before the last (the motion's other end)
    int m_lastSize[2] = {1, 1};
    TextureHandle m_weatherTex, m_shapeTex;
    std::vector<std::uint8_t> m_weather;
    RenderTargetHandle m_march;
    int m_mw = 0, m_mh = 0;
    TextureFormat m_mf = TextureFormat::RGBA16F;
    struct History { RenderTargetHandle rt[2]; int w = 0, h = 0; int cur = 0; bool valid = false; };
    History m_hist[kViews];
    int m_lastSlot = 0;
    RenderTargetHandle m_shadow;
    RenderTargetHandle m_shadowAt;    // where the last shadow map went, and its region there
    int m_shadowRegion[4] = {0, 0, 0, 0};
    int m_shadowTarget[2] = {0, 0};
    float m_shadowRect[4] = {0, 0, 1, 0};
    bool m_ready = false;
    bool m_drawn = false;
    std::string m_error;
};

/// SkyPass's physical parts (FramePasses.hpp SkyPass::Parts).
struct SkyPhysical {
    AtmosphereLuts luts;
    CloudLayer clouds;
    TextureHandle black;        ///< bound where a table or the clouds are missing
    SkySettings settings;       ///< the last UpdatePhysical's
    bool lutsTried = false, lutsOk = false, cloudsTried = false, cloudsOk = false;
};

} // namespace okr
} // namespace okay
