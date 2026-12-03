#pragma once
// ---------------------------------------------------------------------------
// GPU (OpenGL) scene renderer: the GPU's hardware rasterizer
// with a real depth buffer and multisample (MSAA) anti-aliasing. Crisp,
// perspective-correct, and the GPU does the work instead of the CPU.
//
// This is a DROP-IN alternative to the software rasterizer: RenderToPixels()
// returns a w*h RGBA8 buffer (same shape as RenderMeshesSS), so the host can feed
// it into the exact same texture-upload path it already uses. The renderer lives
// on its own OpenGL context (created by the host on a hidden window), so it never
// interferes with the editor's 2D painter (okay::pb).
//
// Loading: gl.h / opengl32 only guarantee GL 1.1, so every modern entry point is
// resolved at runtime through the host's GetProcAddress (okay::platform's Backend::GLProcAddress).
// Because EVERY GL call goes through a loaded pointer, the engine library has no
// link-time GL dependency — headless unit tests never touch GL.
//
// Stage 1 scope: solid lit meshes (per-pixel directional Lambert + ambient +
// Blinn-Phong specular + emissive). Textures / normal maps / toon / rim / fog come
// in later stages; the shader is structured to grow.
// ---------------------------------------------------------------------------
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/ImportSidecar.hpp"   // TextureSampling
#include "okay/Render/GpuTexture.hpp"     // gputex::Caps: block-compressed (.dds) uploads
#include "okay/Math/Mat4.hpp"
#include "okay/Math/Vec2.hpp"
#include "okay/Math/Vec3.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>
#include <string>
#include <array>
#include <unordered_map>

namespace okay {

class SkinnedMesh;
class GpuTimer;
class RenderFrameMarks;
namespace rhi { class Device; class BloomPass; class ParticlePass; }

class GLRenderer {
public:
    using GLGetProc = void* (*)(const char*);

    /// Resolve modern GL entry points via the host loader (idempotent). Returns
    /// false if a required function is missing — then fall back to software.
    /// A current GL context must already exist.
    static bool LoadGL(GLGetProc getProc);
    /// True once LoadGL() has succeeded.
    static bool Available();
    /// True once the program is built with GPU skinning (bone rows in the vertex
    /// shader). The host then sets SkinnedMesh::GpuSkinning() so characters only
    /// build their bone palette on the CPU. GpuSkinJoints: the shader's joint limit.
    bool SupportsGpuSkinning() const;
    int  GpuSkinJoints() const;

    GLRenderer();   // out of line: the RHI members are only declared here
    ~GLRenderer();

    /// Render the scene's active solid meshes on the GPU at w*h with `samples`
    /// (1 = no MSAA) into an offscreen depth-tested framebuffer, resolve MSAA, and
    /// read the result back as a w*h RGBA8 (ABGR8888-compatible) buffer — a drop-in
    /// for RenderMeshesSS. `clear*` is the background (alpha 0 = transparent so a
    /// grid/sky shows through). A GL context must be current. Returns nullptr on
    /// failure. The buffer is owned by this renderer (valid until the next call).
    const std::uint32_t* RenderToPixels(const Scene& scene, const Mat4& vp, const Vec3& eye,
                                        int w, int h, int samples,
                                        float clearR, float clearG, float clearB, float clearA,
                                        const GameObject* ignore = nullptr);

    /// Render like RenderToPixels, but into `dstTex` (a w*h RGBA8 GL texture of a context that shares objects with this
    /// one: the GL painter's view texture, Painter::GLTextureName) with no read-back: one GPU blit, rows flipped so the
    /// texture holds the same picture an upload of RenderToPixels' buffer would. `waitFirst` (a GLsync from the painter's
    /// context, Painter::GLFence, or null) is waited on by the GPU first and deleted. When `doneFence` is given and this
    /// context has fences, it receives a GLsync after the frame for the painter to wait on (Painter::GLTextureWritten);
    /// otherwise the frame is finished here with glFinish. A GL context must be current. False on failure (nothing usable
    /// was written: fall back to RenderToPixels or software). See docs/rendering/rhi.md, "Presentation".
    bool RenderToGLTexture(const Scene& scene, const Mat4& vp, const Vec3& eye,
                           int w, int h, int samples,
                           float clearR, float clearG, float clearB, float clearA,
                           unsigned int dstTex, void* waitFirst = nullptr, void** doneFence = nullptr,
                           const GameObject* ignore = nullptr);
    /// How many frames were read back to the CPU (RenderToPixels' glReadPixels) and how many went straight into a shared
    /// texture (RenderToGLTexture), since the renderer was made. Tests and the frame report use them to show the normal
    /// frame makes no read-back.
    std::uint64_t PixelReadbacks() const { return m_pixelReadbacks; }
    std::uint64_t SharedTextureFrames() const { return m_sharedFrames; }
    /// Free all GL objects (call with the context current).
    void Destroy();

    /// How one texture name went to the GPU (for tools, tests and the log).
    struct TextureUploadInfo {
        bool fromDds = false;      ///< a .dds file, or the compressed import copy of a picture set to `compress`
        bool compressed = false;   ///< kept block-compressed on the GPU (glCompressedTexImage2D)
        unsigned glFormat = 0;     ///< the GL internal format
        int levels = 0;            ///< mip levels uploaded from the file (0: the ordinary RGBA8 path)
        std::string note;          ///< why a compressed file was decoded on the CPU, when it was
        int uploadedLevels = 0;    ///< mip levels on the GPU (our own gamma-correct chain for an ordinary picture)
        std::size_t gpuBytes = 0;  ///< bytes of all uploaded levels (counted in MemoryTracker "Textures (GPU)")
        std::uint64_t serial = 0;  ///< the TextureAsset serial uploaded; a new serial uploads again
        int anisotropy = 1;        ///< anisotropic filtering level asked for (1 = off)
    };
    /// The GL texture for a material texture name, uploaded on first use like a draw does (0 when it cannot be
    /// loaded). A GL context must be current.
    unsigned int TextureId(const std::string& name) { return TextureFor(name); }
    /// How that texture was uploaded; null until TextureId or a draw used it.
    const TextureUploadInfo* UploadInfo(const std::string& name) const;
    /// The current context's compressed texture support, from GL_VERSION and the extension list. Needs LoadGL.
    /// The environment variable OKAY_GL_NO_COMPRESSED=1 makes the renderer ignore it (every .dds decoded on the CPU).
    static gputex::Caps QueryTextureCaps();

    /// A GPU timer on this renderer's context (Debug/GpuTimer.hpp) that reads GL timestamp queries
    /// (GL 3.3 or GL_ARB_timer_query): RenderToPixels stamps the frame and its passes, and the results are
    /// read a frame or more later, never waiting for the GPU. Null when the context has no timer queries.
    /// The host makes it active with SetActiveGpuTimer(); the renderer owns it (freed by Destroy()).
    /// A GL context must be current.
    GpuTimer* HardwareTimer();
    /// Draw the scene's Particle Systems INSIDE the 3D frame (rhi::ParticlePass on this renderer's RHI device):
    /// camera-facing quads, one instanced draw per system, depth-tested against the frame's real depth buffer (no
    /// software occlusion pass), blended before the post chain. Off by default: the player and the editor draw
    /// particles themselves until they switch to this (docs/rendering/rhi.md "Particles"); a host that turns it on
    /// must stop drawing them itself.
    void SetDrawParticles(bool on) { m_drawParticles = on; }
    bool DrawsParticles() const { return m_drawParticles; }
    /// Particles the last frame drew (0 when the switch is off or there were none), and their draw calls.
    std::size_t LastParticleCount() const { return m_lastParticles; }
    std::size_t LastParticleDraws() const { return m_lastParticleBatches; }

private:
    // The whole frame (shadows, meshes, sky, post) into the renderer's own targets; the framebuffer that holds the finished
    // RGBA picture (bottom row first, as GL stores it), or 0 on failure. RenderToPixels reads it back; RenderToGLTexture blits it.
    unsigned int RenderFrame(const Scene& scene, const Mat4& vp, const Vec3& eye, int w, int h, int samples,
                             float clearR, float clearG, float clearB, float clearA, const GameObject* ignore,
                             const RenderFrameMarks& frameMarks);
    unsigned int m_presentFbo = 0;          // RenderToGLTexture's draw framebuffer (the shared texture is attached per frame)
    std::uint64_t m_pixelReadbacks = 0, m_sharedFrames = 0;
    bool EnsureProgram();
    // Per-object uniform sets in the mesh passes, counted into the frame's RenderStats (uniformSets). While
    // m_objCacheOn (the main program is bound, inside the colour pass) a value equal to the one the location already
    // holds is not sent again: objects drawn next to each other with the same material (the draw order groups them)
    // then set only their matrices. Matrices are always sent.
    bool m_objCacheOn = false;
    std::vector<std::array<float, 3>> m_objVal;   // by uniform location of m_prog
    std::vector<unsigned char> m_objHas;
    bool ObjSame(int loc, float x, float y, float z);
    void ObjU1f(int loc, float x);
    void ObjU2f(int loc, float x, float y);
    void ObjU3f(int loc, float x, float y, float z);
    void ObjU1i(int loc, int v);
    void ObjMat4(int loc, const float* m);
    std::unique_ptr<GpuTimer> m_hwTimer;
    bool m_hwTimerTried = false;
    void FreeHardwareTimer(bool contextCurrent);   // Destroy(): delete the queries; the destructor: forget them
    bool EnsureDepthProgram();      // depth-only program for the shadow-map pass
    // (Re)create a depth-only FBO + compare-mode depth texture of w x h.
    bool EnsureDepthTarget(unsigned int& fbo, unsigned int& tex, int& curW, int& curH, int w, int h);
    void DrawShadowCasters(const Scene& scene, const Mat4& lightVP, const GameObject* ignore,
                           const struct LightSample* local);
    bool EnsureTargets(int w, int h, int samples, bool hdr);
    void DestroyTargets();   // free ONLY the size-dependent FBO/renderbuffers/resolve
    // Procedural sky (a fullscreen pass behind the meshes) and the scene's post
    // chain (HDR resolve -> SSAO -> bloom -> exposure/tonemap/grading/vignette ->
    // depth of field -> edge smoothing -> an RGBA8 output), see Atmosphere.hpp.
    bool EnsureQuad();
    void DrawQuad();                      // the fullscreen quad with attribute 0 bound
    bool EnsureSkyProgram();
    bool EnsurePostChain();               // uber / edge smoothing / DoF / downsample programs
    bool EnsurePostTargets(int w, int h, bool hdr);
    void DestroyPostTargets();
    void DrawLinearDepth(const Scene& scene, const Mat4& vp, const Vec3& eye, const GameObject* ignore,
                         const struct Frustum& viewFr);   // the half-res packed-depth pass (SSAO, DoF)
    void DestroyShadow();
    bool EnsurePostProgs();               // the fullscreen blur program (SSAO, post chain) + the quad
    void DestroyBloom();
    // Bloom without the post chain runs on the RHI (docs/rendering/rhi.md): an RHI OpenGL device on this
    // context and the RHI bloom pass, made on first use. Declared in this order so the pass goes first.
    bool EnsureRhiBloom();
    std::unique_ptr<rhi::Device> m_rhi;
    std::unique_ptr<rhi::BloomPass> m_rhiBloom;
    bool m_rhiFailed = false;
    // Particles inside the frame (SetDrawParticles): rhi::ParticlePass on m_rhi, made on first use.
    std::unique_ptr<rhi::ParticlePass> m_rhiParticles;
    bool m_drawParticles = false, m_particlesFailed = false;
    std::size_t m_lastParticles = 0, m_lastParticleBatches = 0;
    void DrawSceneParticles(const Scene& scene, const Mat4& vp, const Vec3& eye, const GameObject* ignore, int w, int h, bool linear);
    bool EnsureSsaoProgs();               // linear-depth + AO + multiply programs
    bool EnsureSsaoTargets(int w, int h);
    void DestroySsao();

    unsigned int m_prog = 0;
    unsigned int m_depthProg = 0;                             // shadow-map depth pass
    unsigned int m_vao = 0, m_vbo = 0, m_ibo = 0;
    unsigned int m_fbo = 0, m_colorRb = 0, m_depthRb = 0;     // MSAA target
    unsigned int m_resolveFbo = 0, m_resolveTex = 0;          // single-sample resolve
    unsigned int m_shadowFbo = 0, m_shadowTex = 0;            // sun cascade atlas (cascades side by side)
    int m_shadowW = 0, m_shadowH = 0;
    unsigned int m_cookieTex = 0; std::size_t m_cookieCount = 0;   // light mask atlas (texture unit 8)
    int m_uLRect = -1, m_uLRight = -1, m_uLUp = -1, m_uCookieTex = -1, m_uCookieRows = -1, m_uSunSoft = -1, m_uFadeDist = -1;
    unsigned int m_localFbo = 0, m_localTex = 0;              // spot/point light tile atlas (4x4)
    int m_localW = 0, m_localH = 0;
    // The post chain's bloom: half-res ping-pong pair (A/B) and the separable gaussian blur.
    unsigned int m_quadVbo = 0;                               // fullscreen quad (2 tris)
    unsigned int m_blurProg = 0;
    unsigned int m_bloomFboA = 0, m_bloomTexA = 0;
    unsigned int m_bloomFboB = 0, m_bloomTexB = 0;
    int m_bloomW = 0, m_bloomH = 0;
    int m_ublSrc = -1, m_ublDir = -1;                         // blur uniforms
    // SSAO: geometry re-rendered at half res as packed linear depth, a spiral
    // depth-difference AO pass, one blur round, multiplicative composite.
    unsigned int m_ssaoDepthProg = 0, m_ssaoProg = 0, m_mulProg = 0;
    unsigned int m_ssaoDepthFbo = 0, m_ssaoDepthTex = 0, m_ssaoDepthRb = 0;
    unsigned int m_ssaoFboA = 0, m_ssaoTexA = 0;
    unsigned int m_ssaoFboB = 0, m_ssaoTexB = 0;
    int m_ssaoW = 0, m_ssaoH = 0;
    int m_usdMVP = -1, m_usdModel = -1, m_usdEye = -1, m_usdFar = -1;   // depth pass
    int m_usDepth = -1, m_usTexel = -1, m_usRadius = -1, m_usFar = -1;  // AO pass
    int m_umSrc = -1, m_umStrength = -1, m_umPower = -1;                                // multiply
    int m_w = 0, m_h = 0, m_samples = 0;
    bool m_hdr = false;               // the live target set is RGBA16F (post chain active)
    bool m_hdrUnsupported = false;    // float targets failed to build once: stay on RGBA8
    unsigned int m_skyProg = 0;
    int m_uskInvVP = -1, m_uskEye = -1, m_uskSun = -1, m_uskZenith = -1, m_uskHorizon = -1, m_uskGround = -1,
        m_uskSunColor = -1, m_uskSunSize = -1, m_uskSunHalo = -1, m_uskSunDisc = -1, m_uskHaze = -1, m_uskNight = -1,
        m_uskStarDensity = -1, m_uskStarBright = -1, m_uskCloudCover = -1, m_uskCloudDensity = -1,
        m_uskCloudScale = -1, m_uskCloudOffset = -1, m_uskTime = -1, m_uskLin = -1,
        m_uskMode = -1, m_uskTop = -1, m_uskHor = -1, m_uskBot = -1, m_uskHorizonPos = -1,
        m_uskSunOn = -1, m_uskSunPos = -1, m_uskSunRad = -1, m_uskStarsOn = -1, m_uskViewSize = -1;
    unsigned int m_uberProg = 0, m_edgeSmoothProg = 0, m_dofProg = 0, m_downProg = 0;
    int m_uuSrc = -1, m_uuBloomA = -1, m_uuBloomC = -1, m_uuExposure = -1, m_uuLinearIn = -1, m_uuTonemap = -1,
        m_uuBloomOn = -1, m_uuBloomIntensity = -1, m_uuGradeOn = -1, m_uuTemperature = -1, m_uuTint = -1,
        m_uuSaturation = -1, m_uuContrast = -1, m_uuLift = -1, m_uuGamma = -1, m_uuGain = -1,
        m_uuVignette = -1, m_uuVignetteSmooth = -1, m_uuAspect = -1;
    int m_ufSrc = -1, m_ufTexel = -1;                                   // edge smoothing
    int m_udfSrc = -1, m_udfBlur = -1, m_udfDepth = -1, m_udfFocus = -1, m_udfRange = -1, m_udfFar = -1;   // DoF
    unsigned int m_dofCopyProg = 0, m_dofBlurProg = 0;                 // DoF: premultiplied copy + blur (alpha kept)
    int m_udcSrc = -1, m_udbSrc = -1, m_udbDir = -1;
    int m_udnSrc = -1, m_udnTexel = -1, m_udnThresh = -1, m_udnRadius = -1, m_udnSoft = -1;                                 // downsample
    unsigned int m_outFbo = 0, m_outTex = 0;                            // RGBA8 result of the chain
    unsigned int m_pingFbo[2] = {0, 0}, m_pingTex[2] = {0, 0};          // full-res RGBA8 pair (DoF / FXAA)
    unsigned int m_bloomFboC = 0, m_bloomTexC = 0, m_bloomFboD = 0, m_bloomTexD = 0;   // quarter-res bloom pair
    int m_postW = 0, m_postH = 0; bool m_postHdr = false;
    std::chrono::steady_clock::time_point m_clock0;                     // cloud drift clock
    bool m_clockSet = false;
    float m_skyTime = 0.0f;
    Vec2  m_cloudOffset{0.0f, 0.0f};                                    // accumulated cloud drift
    // Render targets for the OTHER view sizes in use (Scene view, Game view, Camera
    // Preview, Animation preview all differ): parked and swapped back in instead of
    // deleting + re-creating the MSAA / resolve / bloom / SSAO targets every view.
    struct SizeSet {
        int w = 0, h = 0, samples = 0, bloomW = 0, bloomH = 0, ssaoW = 0, ssaoH = 0, postW = 0, postH = 0;
        bool hdr = false, postHdr = false;
        unsigned int ids[26] = {};
        unsigned lastUse = 0;
    };
    std::vector<SizeSet> m_parkedSets;
    unsigned m_targetUse = 0;
    void SwapSizeSet(SizeSet& s);     // exchange the live targets with `s`
    void DeleteSizeSet(SizeSet& s);
    int m_uMVP = -1, m_uModel = -1, m_uColor = -1, m_uLightDir = -1,
        m_uLightColor = -1, m_uAmbient = -1, m_uEmissive = -1, m_uEye = -1,
        m_uSpecular = -1, m_uShininess = -1, m_uUnlit = -1,
        m_uTex = -1, m_uUseTex = -1, m_uTiling = -1,
        m_uShaderMode = -1, m_uToonBands = -1, m_uRimStr = -1,
        m_uRimColor = -1, m_uGradTop = -1, m_uGradBot = -1, m_uShadowAlpha = -1, m_uAlpha = -1,
        m_uLightCount = -1, m_uLType = -1, m_uLPos = -1, m_uLDir = -1,
        m_uLCol = -1, m_uLRange = -1, m_uLCosOut = -1, m_uLCosIn = -1, m_uLFalloff = -1,
        m_uNormalTex = -1, m_uHasNormal = -1, m_uNormalStrength = -1,
        m_uTexOffset = -1, m_uSpecTex = -1, m_uHasSpecMap = -1,
        m_uAoTex = -1, m_uHasAo = -1, m_uAoStrength = -1,
        m_uMrTex = -1, m_uHasMR = -1, m_uEmisTex = -1, m_uHasEmis = -1,
        m_uMetallic = -1, m_uReflectivity = -1,
        m_uSkyTop = -1, m_uSkyHor = -1, m_uSkyBot = -1, m_uEnvOn = -1,
        m_uFogOn = -1, m_uFogColor = -1, m_uFogStart = -1, m_uFogEnd = -1, m_uTonemap = -1,
        m_uFogMode = -1, m_uFogDensity = -1, m_uFogHeight = -1, m_uFogFalloff = -1, m_uHdrOut = -1,
        m_uShadowTex = -1, m_uShadowOn = -1, m_uDepthMVP = -1,
        m_uCasVP = -1, m_uCasSphere = -1, m_uCasTexel = -1, m_uCasCount = -1, m_uCasSize = -1,
        m_uShadowSoft = -1, m_uSunIndex = -1, m_uSunStrength = -1, m_uSunBias = -1,
        m_uLocalTex = -1, m_uLocalVP = -1, m_uLShadow = -1, m_uLocalSize = -1, m_uReceive = -1,
        m_uAmbSky = -1, m_uAmbGround = -1,
        m_uSkin = -1, m_uBones = -1, m_udSkin = -1, m_udBones = -1, m_usdSkin = -1, m_usdBones = -1;
    std::vector<float> m_boneRows;          // GPU skinning: 3 rows per joint, scratch
    std::vector<float> m_verts;             // interleaved pos(3)+normal(3)+uv(2) scratch
    std::vector<unsigned int> m_indices;    // scratch index buffer
    std::vector<std::uint32_t> m_pixels;    // read-back result

    // GPU texture cache: texture name -> GL texture object, made from the shared TextureAsset (TextureAsset.hpp) and
    // uploaded again only when that asset's serial changes. Names the texture library lets go of are freed here too.
    std::unordered_map<std::string, unsigned int> m_texCache;
    std::unordered_map<unsigned int, TextureSampling> m_texInfo;   // GL texture -> its import Filter / Wrap / Mipmaps
    unsigned m_texGen = 0;      // TextureCacheGeneration() the cache above was checked against
    unsigned m_texLibGen = 0;   // textures::Generation() likewise
    void FreeTexture(const std::string& name);
    unsigned int TextureFor(const std::string& name);   // upload-on-first-use
    unsigned int UploadDdsTexture(const std::string& name, TextureSampling& ts, TextureUploadInfo& info);   // .dds / compressed copy; 0 = not one
    std::unordered_map<std::string, TextureUploadInfo> m_uploadInfo;   // texture name -> how it was uploaded
    gputex::Caps m_texCaps;
    bool m_texCapsKnown = false;

    // Per-mesh vertex-buffer cache: static geometry (imported OBJ/glTF models,
    // primitives) is expanded + uploaded ONCE and redrawn from GPU memory, instead
    // of being rebuilt on the CPU and re-uploaded every frame — which made large
    // imports crawl at a few FPS. Entries revalidate per frame via an allocation
    // fingerprint (data pointers + sizes) and a sampled content hash, plus an exact
    // full hash about once a second, so in-place edits still show up. Meshes that
    // deform every frame (SkinnedMesh / Character) bypass this cache entirely.
    struct MeshVB {
        unsigned int vbo = 0;
        unsigned int ibo = 0;                             // static meshes: an index buffer over the shared vertices (0: draw the vbo in order)
        int vertCount = 0;                                // corners to draw (3 per triangle); the vertices in the vbo when ibo is 0
        int uniqueVerts = 0;                              // vertices in the vbo
        const void* vp = nullptr;  std::size_t vn = 0;    // vertices identity
        const void* tp = nullptr;  std::size_t tn = 0;    // triangles identity
        const void* np = nullptr;  std::size_t nn = 0;    // normals identity
        const void* uvp = nullptr; std::size_t uvn = 0;   // uvs identity
        const void* fcp = nullptr; std::size_t fcn = 0;   // face-colors identity
        std::uint64_t sampleHash = 0;                     // cheap, checked every frame
        std::uint64_t fullHash = 0;                       // exact, refreshed periodically
        unsigned lastUse = 0, lastFullHash = 0;           // frame stamps
        std::uint64_t version = 0;                        // SkinnedMesh::version when skinned
        unsigned buildSerial = 0;                         // bumped on every re-expansion
        std::vector<std::array<int, 3>> slotRanges;       // {material slot, first vertex, vertex count} per slot when the mesh has slots (drawn one range per slot)
        unsigned int skinVbo = 0;                         // GPU skinning: joints+weights, expanded alike
        unsigned int skinFor = 0; unsigned skinVer = 0;   // the vbo / build it was made for
    };
    std::unordered_map<const void*, MeshVB> m_meshVB;     // key: &MeshRenderer::mesh
    unsigned m_frame = 0;
    // version != 0: a CPU-skinned mesh — rebuilt when the version changes (no hashing).
    MeshVB* EnsureMeshVB(const Mesh& mesh, std::uint64_t version = 0);
    void BindSkin(const SkinnedMesh* skin, const Mesh& mesh, MeshVB* mv, int uSkin, int uBones);
    std::vector<std::array<int, 3>> m_slotRanges;         // filled by BuildExpandedVerts when it grouped the triangles by material slot
    void BuildExpandedVerts(const Mesh& mesh, bool groupBySlot = false);   // fill m_verts (14 floats/vertex) and m_cornerSrc
    std::vector<int> m_cornerSrc;                         // the mesh vertex each expanded corner came from
    std::vector<unsigned int> m_index;                    // scratch: the index buffer EnsureMeshVB builds
    // Draw `count` corners of a cached mesh from corner `first`: through its index buffer, or in order.
    void DrawMeshVB(const MeshVB& mv, int first, int count);

    // ---- Custom (.okayshader) surfaces: one program per shader file -----------------------------
    // The program is the main mesh shader with the generated okaySurface() spliced in (OKAY_SURFACE).
    // While a custom object draws, its per-object uniform locations are swapped into the m_u* members
    // (so the draw code above sets them unchanged), and the frame's uniforms are copied over from
    // m_prog once per frame.
    struct CustomGL {
        unsigned int prog = 0;
        std::uint64_t generation = 0;
        bool failed = false, unlit = false, writesAlpha = false;
        std::vector<int> locs;                     // per-object uniforms (kObjUniforms order)
        int uTime = -1;
        std::vector<int> uProps;                   // one per property
        std::vector<std::string> texNames;         // unused (kept for the slot count)
        int texCount = 0;
        struct Copy { int from = -1, to = -1; unsigned type = 0; };
        std::vector<Copy> frameCopies;             // m_prog -> prog, everything not per-object
        unsigned syncedFrame = ~0u;
    };
    std::unordered_map<std::string, CustomGL> m_custom;   // key: shader path
    unsigned int m_whiteTex = 0;                          // 1x1 white: an unbound custom texture
    CustomGL* EnsureCustomProgram(const std::string& path);
    void BeginCustom(CustomGL& cp, const MeshRenderer& mr);
    void EndCustom(CustomGL& cp);
    void SwapObjectLocations(CustomGL& cp);
};

} // namespace okay
