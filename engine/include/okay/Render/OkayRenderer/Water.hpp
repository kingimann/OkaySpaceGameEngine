#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's water (docs/rendering/okay_renderer.md, "Water"): the passes around the Water component's surface, which
// lit.okayshader's WATER variant draws after the frame copy (as the see-through items are).
//
//  * The FFT ocean (ocean.okayshader, compute): the Spectrum style's two cascades of waves on a kGpuGrid x kGpuGrid grid,
//    evolved and summed by an inverse FFT every frame (16 dispatches), into a buffer lit reads per pixel. The waves at
//    rest come from the CPU's spectrum (Environment/WaterWaves.hpp OceanCascade, the same modes as the CPU's grid plus
//    shorter ones), uploaded when the spectrum changes. Where compute is missing, lit sums Gerstner waves instead.
//    Up to kMaxOceans oceans a frame, one per distinct spectrum and time (waters with the same share one), each in its
//    own slot (waves at rest and finished records; the ping-pong pair is shared, the slots run one after the other).
//  * Caustics (caustics.okayshader): a square picture lying on the water around the camera, the brightness of the
//    sunlight on a bottom under the waves (area ratio of the refracted beam; WaterShading.hpp CausticIntensity). One
//    tile of a 2 x 2 atlas per water (up to kMaxCaustics a frame), all drawn in one view.
//  * Underwater (underwater.okayshader): absorption and the water's colour along the view ray's first stretch under the
//    surface, split exactly at the surface (WaterShading.hpp UnderwaterLength), with the caustics on the scene below.
// Written only against Device.hpp. Our own code; the sources are named in each shader and in WaterWaves.hpp.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Render/OkayRenderer/FramePasses.hpp"
#include "okay/Environment/WaterWaves.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"

#include <cstdint>
#include <string>

namespace okay {
namespace okr {

/// Which water pieces this renderer draws (DisplaySettings' water switches; SceneRenderer::ScreenSettings::water).
struct WaterSettings {
    bool fftWaves = true;      ///< the Spectrum style's waves by the FFT in compute (else Gerstner waves per pixel)
    bool refraction = true;    ///< the scene under the surface bent by it (else straight through; absorption stays)
    bool reflections = true;   ///< screen-space reflections on the water (else the sky or a probe only)
    bool foam = true;          ///< crest and shore foam
    bool caustics = true;      ///< light patterns on the bottom
    bool underwater = true;    ///< absorption and colour when the camera is below the surface
    bool patternMotion = true; ///< the motion picture carries the waves' pattern (waves::PatternFlow), not only the mesh's heave;
                               ///< round 9: the foam's break-up pattern rides it too (OKAY_WATER_PATTERN_MOTION=0: neither)
};

/// Up to 8 Gerstner waves as lit (u_waterWave) and the caustics pass read them: per wave (dir x, dir z, k, amplitude),
/// (omega, phase, Q, 0). Returns how many were written.
int PackGerstnerWaves(const waves::Field::Wave* w, int count, float out[64]);

/// The caustics pass's input.
struct CausticsInput {
    bool fft = false;          ///< the slopes from the FFT ocean's buffer (else from `waves`)
    Mat4 worldToLocal;         ///< world -> the water's own space
    float rect[3] = {0, 0, 32};   ///< the square's corner (world x, z) and side (metres)
    float surfaceY = 0.0f;     ///< the surface's world height
    Vec3 toSunLocal{0, 1, 0};  ///< toward the sun in the water's space
    float depth = 3.0f;        ///< the bottom's depth for the focus (metres)
    float time = 0.0f;
    int waveCount = 0;
    float waves[64] = {};
};

/// The underwater pass's input.
struct UnderwaterInput {
    Mat4 invViewProj;          ///< OpenGL clip -> world
    Vec3 eye{0, 0, 0};
    float farDist = 150.0f;        ///< the distance picture's depth 1.0
    float plane[4] = {0, 0, 0, 0};   ///< the surface's height at the camera, dh/dx, dh/dz, the water's level far away
    float color[3] = {0, 0, 0};      ///< the water's scattered colour, in the frame's light
    float sigma[3] = {0, 0, 0};      ///< absorption per metre
    float causticRect[3] = {0, 0, 0};
    float causticStrength = 0.0f;    ///< 0: none
    int causticTile = 0;             ///< the camera's water's tile in the caustics atlas
    float clarity = 6.0f;
    TextureHandle distance;          ///< the opaque scene's distances (lineardepth)
    TextureHandle caustics;          ///< caustics.okayshader's picture (or a white one)
};

class WaterPasses {
public:
    static constexpr int kGpuGrid = 128;       ///< the GPU's waves per side and cascade
    static constexpr int kCausticSize = 256;   ///< one water's caustics picture: texels per side (one atlas tile)
    static constexpr int kMaxOceans = 4;       ///< FFT oceans a frame (distinct spectra and times)
    static constexpr int kMaxCaustics = 4;     ///< caustics tiles a frame (2 x 2 in the atlas)

    WaterPasses() = default;
    ~WaterPasses() { Destroy(); }
    WaterPasses(const WaterPasses&) = delete;
    WaterPasses& operator=(const WaterPasses&) = delete;

    /// Build the programs (the ocean only where the device has compute). False when the caustics or underwater program
    /// could not be made (Error()); the ocean's failure leaves OceanReady() false.
    bool Init(Device& dev);
    void Destroy();
    bool Ready() const { return m_dev != nullptr; }
    bool OceanReady() const { return m_ocean[0].Valid() && m_ocean[1].Valid() && m_ocean[2].Valid() && m_slots[0].init.Valid(); }
    const std::string& Error() const { return m_error; }

    /// A new frame: every ocean slot and caustics tile is free to be used again (the slots keep their waves at rest).
    void BeginFrame();
    /// The FFT ocean of spectrum `p` at water time `t`, dispatched in `view`: the slot already computed this frame for the
    /// same `p` and `t`, else a free slot (preferring the one that last held `p`, so a still spectrum is not uploaded
    /// again), its waves at rest built and uploaded when `p` changed. Returns the slot, or -1 when the ocean cannot run or
    /// every slot is taken this frame.
    int UpdateOcean(std::uint16_t view, const waves::SpectrumParams& p, float t);
    /// Slot `slot`'s finished ocean: two records per grid point (ocean.okayshader MODE 2), cascade 0's grid then cascade 1's.
    ComputeBufferHandle OceanBuffer(int slot) const;
    /// Oceans computed this frame (distinct spectra and times).
    int OceansThisFrame() const { return m_oceansThisFrame; }
    /// Uploads of the waves at rest so far (a still spectrum uploads once).
    std::uint32_t OceanUploads() const { return m_uploads; }

    /// The caustics picture into the next free tile of the atlas in `view`. Returns the tile (0 .. kMaxCaustics - 1), or -1
    /// when it could not be drawn (no tile left, no program).
    int DrawCaustics(std::uint16_t view, const CausticsInput& in, ComputeBufferHandle ocean, const waves::SpectrumParams& p,
                     const ScreenQuad& quad);
    /// The atlas (kMaxCaustics tiles of kCausticSize, 2 x 2). Tile t's texture rectangle: origin CausticTileOrigin(t),
    /// size 0.5 x 0.5 (lit and the underwater pass read tile t + 1 in their caustics uniforms' last value).
    TextureHandle Caustics() const;
    static void CausticTileOrigin(int tile, float& u, float& v) { u = (float)(tile % 2) * 0.5f; v = (float)(tile / 2) * 0.5f; }

    /// The underwater look of `frame` (w x h, `format`) into a target of the same size and format in `view`; returns it
    /// (invalid on failure).
    RenderTargetHandle ApplyUnderwater(std::uint16_t view, TextureHandle frame, int w, int h, TextureFormat format,
                                       const UnderwaterInput& in, const ScreenQuad& quad);

private:
    Device* m_dev = nullptr;
    std::string m_error;
    ProgramHandle m_ocean[3];         // ocean.okayshader MODE 0, 1, 2
    int m_oceanStage[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}};   // per mode: the src and dst buffers' stages
    struct OceanSlot {
        ComputeBufferHandle init;     // the waves at rest: (a(k), conj(a(-k))) per grid point, both cascades
        ComputeBufferHandle out;      // the finished records
        waves::SpectrumParams params;
        bool paramsSet = false;
        bool usedThisFrame = false;
        float time = 0.0f;
    };
    OceanSlot m_slots[kMaxOceans];
    ComputeBufferHandle m_buf[2];     // the ping-pong pair (shared: the slots' dispatches run one after the other)
    int m_oceansThisFrame = 0;
    std::uint32_t m_uploads = 0;
    PassProgram m_caustics[2];        // caustics.okayshader MODE 0 (Gerstner), 1 (FFT)
    RenderTargetHandle m_causticRt;   // the atlas: 2 x 2 tiles of kCausticSize
    int m_causticTiles = 0;           // tiles drawn this frame
    PassProgram m_underwater;
    RenderTargetHandle m_uwOut;
    int m_uw = 0, m_uh = 0;
    TextureFormat m_uf = TextureFormat::RGBA8;
};

} // namespace okr
} // namespace okay
