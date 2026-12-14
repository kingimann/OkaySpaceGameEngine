#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer textures (docs/rendering/okay_renderer.md, "Textures"): block-compressed pictures and texture streaming,
// on okr::Device only (no graphics API here).
//
//  * DDS pictures (a .dds file, or the compressed copy a picture's import settings ask for: gputex::Source, the same
//    data the old OpenGL renderer uploads) go to the device as BC1-BC5 where it samples the format natively, else decoded
//    on the CPU to RGBA8 by our own decoder: gputex::PlanUpload decides, as for the OpenGL renderer. A file whose chain
//    stops early (some tools stop at 4 x 4) gets the missing small levels made here (our mip filter, our BC encoder),
//    because a bgfx texture has one level or all of them.
//  * Partial mip residency: TextureStreamer keeps each picture on the device from a base level down, chosen per frame by
//    the texture streaming planner (Texture/Stream.hpp, tex::StreamPlanner) from the on-screen size of what uses it, within
//    a memory budget and an upload cap per frame. A picture is made again from its kept CPU levels when its base level
//    changes (bgfx textures cannot start sampling at a later level, and the API's own minimum-level controls are not on
//    every backend): finer levels stream in as the camera comes closer, unneeded fine levels are dropped when it goes.
// Our own code, written from the DDS and BCn block layouts (Texture/Dds.hpp, Texture/Bc.hpp) and the planner's rules.
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/Device.hpp"
#include "okay/Core/ImportSidecar.hpp"   // TextureSampling
#include "okay/Math/Bounds.hpp"
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec3.hpp"
#include "okay/Texture/Dds.hpp"
#include "okay/Texture/Stream.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace okay {

class Image;
struct Mesh;

namespace okr {

/// The device format of a DDS format.
TextureFormat FormatOfDds(tex::DdsFormat f);

/// A texture ready for Device::CreateTextureLevels.
struct TextureUpload {
    TextureFormat format = TextureFormat::RGBA8;
    int width = 0, height = 0;                       ///< the top level
    std::vector<std::vector<std::uint8_t>> levels;   ///< largest first: one level or the complete chain
    bool compressed = false;                         ///< block-compressed on the device
    int madeLevels = 0;                              ///< small levels made here because the file's chain stopped early
    std::string note;                                ///< why it was decoded on the CPU ("" when it was not)
};

/// A DDS picture's levels from `baseMip` on (clamped to its last level) as the device takes them: compressed where the
/// device samples the format natively and the top level is a multiple of 4 on both sides, else decoded to RGBA8; a chain
/// that stops early completed down to 1 x 1. False (and `error`) for an empty or inconsistent picture.
bool PlanDdsUpload(const tex::DdsImage& img, const Caps& caps, int baseMip, TextureUpload* out, std::string* error = nullptr);
/// A .dds cube map (DdsImage::faces 6) as a cube texture: the blocks as they are where the device takes them as a cube,
/// else BC1-BC5 decoded to RGBA8; BC6H / BC7 refused where the device cannot take them (no CPU decoder). One level or the
/// whole chain (a chain that stops early: its top level). For the image-based lighting's environment maps.
TextureHandle CreateDdsCube(Device& dev, const tex::DdsImage& img, const SamplerDesc& s, std::string* error = nullptr);
/// Make it. Invalid with dev.LastError() when the device refuses.
TextureHandle CreateUploadTexture(Device& dev, const TextureUpload& up, const SamplerDesc& s);

/// The pictures a SceneRenderer draws with, made on its device and streamed by mip level.
/// The size in bytes an environment variable gives in megabytes ("64", "0.5"), or `fallback` when it is not set or not
/// a number. The streaming budgets and upload caps of pictures and meshes read theirs through it.
float EnvMegabytes(const char* name, float fallback);

class TextureStreamer {
public:
    struct Settings {
        /// Off: every picture whole (all its levels), as before streaming. OKAY_TEXTURE_STREAMING=0 turns it off.
        bool on = true;
        /// The planner's options. Defaults here: a 512 MB budget for the streamed pictures (OKAY_TEXTURE_STREAM_MB), at
        /// most 32 MB of finer levels uploaded per frame (OKAY_TEXTURE_STREAM_UPLOAD_MB; a picture with nothing on the
        /// device is never held back), and one level sharper than the estimate (mipBias -1) as a safety margin: the
        /// estimate uses the object's bounding box and its UV extent, not the exact texel density.
        tex::StreamOptions plan;
        /// A picture no visible object used for this many frames is planned as unseen: it keeps only its smallest levels.
        int forgetFrames = 300;
        Settings();
    };
    struct Stats {
        std::uint32_t textures = 0;     ///< pictures on the device
        std::uint32_t partial = 0;      ///< of them: resident from a level below the top (streamed)
        std::uint32_t compressed = 0;   ///< of them: block-compressed on the device
        std::uint32_t remade = 0;       ///< made (again) this frame at a new base level
        std::uint32_t deferred = 0;     ///< finer levels held back by the upload cap this frame
        float residentBytes = 0.0f;     ///< the planned pictures' bytes on the device (the planner's count)
        float uploadedBytes = 0.0f;     ///< bytes made this frame
        bool overBudget = false;
    };

    explicit TextureStreamer(Device& dev);
    ~TextureStreamer();
    TextureStreamer(const TextureStreamer&) = delete;
    TextureStreamer& operator=(const TextureStreamer&) = delete;

    Settings& GetSettings() { return m_settings; }

    /// A frame starts: the camera (`vp` column-major, OpenGL clip space; perspective, else nothing is planned this frame),
    /// its position and the picture's height in pixels.
    void BeginFrame(const Mat4& vp, const Vec3& eye, int screenHeight);
    /// A visible surface uses picture `name` this frame: its world box and how often the picture repeats across the box's
    /// longest side (UvScale).
    void Use(const std::string& name, const Bounds& box, float uvScale);
    /// Plan the frame's base levels (after every Use, before the first Get).
    void Plan();
    /// The device texture of a picture at its planned level (made or made again as needed); invalid when it has none.
    /// A picture asked for without a Use (particles, a custom surface's own pictures) stays whole.
    TextureHandle Get(const std::string& name);
    /// The sampler of a texture Get gave: its import Filter, Wrap and anisotropy; `pixel` makes it crisp.
    SamplerDesc SamplerFor(TextureHandle t, bool pixel) const;
    /// The base level of a picture on the device (-1: none).
    int ResidentMip(const std::string& name) const;
    /// How compressed it went up ("BC1", "RGBA8 (decoded: ...)" ...); empty for none.
    std::string Describe(const std::string& name) const;
    /// This frame's counts (the textures on the device counted now).
    const Stats& LastStats();
    /// Free every texture (the device stays).
    void Clear();

    /// How often a picture repeats across the longest side of an object's box: the mesh's UV extent (or 1 without UVs;
    /// world size for triplanar mapping) times the larger tiling. Cached per mesh.
    float UvScale(const Mesh* mesh, float tilingX, float tilingY, bool triplanar, float boxLongest);

private:
    struct Entry {
        std::uint64_t serial = 0;
        int id = 0;
        TextureHandle tex;
        int mip = -1;                  ///< base level on the device (-1: none)
        int levels = 1, width = 0, height = 0;
        float bytesPerPixel = 4.0f;
        bool dds = false;
        tex::DdsImage ddsImage;                              ///< kept to make the texture again at another level
        std::shared_ptr<const std::vector<Image>> chain;     ///< the picture's RGBA8 levels (not DDS)
        TextureSampling sampling;
        bool compressed = false;
        std::string note;
        std::uint64_t lastUse = 0;     ///< the frame a visible object last used it
        bool scene = false;            ///< ever used by a visible object (else only asked for: kept whole)
        std::uint64_t lastGet = 0;
        bool gpuOnly = false;          ///< a BC6H / BC7 .dds with no picture asset (no CPU decoder): read once, no hot reload
    };
    Entry* Load(const std::string& name);
    bool Make(Entry& e, int mip);

    Device& m_dev;
    Settings m_settings;
    Stats m_stats;
    tex::StreamPlanner m_planner;
    tex::StreamCamera m_cam;
    bool m_camOk = false;
    std::uint64_t m_frame = 0;
    int m_nextId = 1;
    std::unordered_map<std::string, Entry> m_entries;
    std::unordered_map<std::uint16_t, TextureSampling> m_sampling;   // texture id -> its import settings
    std::unordered_map<std::string, int> m_want;                     // planned base level, this frame
    std::vector<std::string> m_usedNames;
    std::vector<tex::StreamInstance> m_instances;
    struct UvSpan { const void* data = nullptr; std::size_t count = 0; float span = 1.0f; };
    std::unordered_map<const Mesh*, UvSpan> m_uvSpans;
};

} // namespace okr
} // namespace okay
