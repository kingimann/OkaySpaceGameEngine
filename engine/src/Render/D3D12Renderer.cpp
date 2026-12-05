// Direct3D 12 scene renderer (Windows only). Guarded so the Linux build / headless
// tests never reference Direct3D. Mirrors D3D11Renderer: an isolated device renders
// the scene's meshes into an OFFSCREEN target and reads it back as RGBA8. It REUSES
// the exact D3D11 HLSL + constant-buffer layout + per-mesh vertex/light packing, so
// shading matches; only the device/command/descriptor plumbing is D3D12-specific.
//
// This is an OPT-IN alternative to the default D3D11 backend. Feature parity with
// D3D11: up-to-4x MSAA (resolved before read-back), the planar ground-shadow pass,
// and real directional cast-shadow maps (depth pre-pass + PCF). Compile/link verified
// via MinGW; intended to be runtime-tested on Windows.
#if defined(_WIN32)

#include "okay/Render/D3D12Renderer.hpp"
#include "okay/Render/Lighting.hpp"
#include "okay/Render/Atmosphere.hpp"   // fog modes, sky colours
#include "okay/Render/SoftwareRenderer.hpp"   // the shared texture library (TextureAsset.hpp), EnvSky, SceneLights
#include "okay/Debug/MemoryTracker.hpp"       // "Textures (GPU)"
#include "okay/Render/Visibility.hpp"
#include "okay/Components/LODGroup.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Core/Log.hpp"
#include "okay/Debug/GpuTimer.hpp"      // HardwareTimer: timestamp queries
#include "okay/Debug/RenderStats.hpp"   // RenderFrameMarks: the frame's statistics and timer scopes

#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <cmath>
#include <vector>
#include <string>
#include <unordered_map>

namespace okay {
namespace {

// The SAME shader the D3D11 backend uses (so shading is identical). t0..t3 textures,
// one sampler, the big shared constant buffer.
const char* kHLSL12 =
    "cbuffer CB : register(b0) {\n"
    "  float4x4 uMVP; float4x4 uModel;\n"
    "  float3 uColor;     float uSpecular;\n"
    "  float3 uEmissive;  float uShininess;\n"
    "  float3 uLightDir;  float uUnlit;\n"
    "  float3 uLightColor; float uUseTex;\n"
    "  float3 uAmbient;   float uHasNormal;\n"
    "  float3 uEye;       float uNormalStrength;\n"
    "  float2 uTiling;    float uShadowAlpha; float uAlpha;\n"
    "  float3 uRimColor;  float uShaderMode;\n"
    "  float3 uGradTop;   float uToonBands;\n"
    "  float3 uGradBot;   float uRimStr;\n"
    "  float4 uPbr;\n"
    "  float4 uPbr2;\n"
    "  float4 uSky[3];\n"
    "  float4 uLightCount;\n"
    "  float4 uLights[64];\n"
    "  float4 uFog;\n"                        // x=on y=start z=end w=mode (0 linear, 1 exponential, 2 height)
    "  float4 uFogCol;\n"                     // xyz=colour w=density
    "  float4x4 uLightVP;\n"                  // directional shadow-map view-projection
    "  float4 uShadow;\n"                     // x=on y=texelWorld z=mapSize w=unused
    "  float4 uFog2;\n"                       // x=height y=falloff (height fog)
    "};\n"
    "Texture2D uTex : register(t0);\n"
    "Texture2D uNormalTex : register(t1);\n"
    "Texture2D uSpecTex : register(t2);\n"
    "Texture2D uAoTex : register(t3);\n"
    "Texture2D uShadowTex : register(t4);\n"        // directional shadow map (depth)
    "Texture2D uMrTex : register(t5);\n"            // glTF metallic-roughness (G rough, B metal)
    "Texture2D uEmisTex : register(t6);\n"          // glTF emissive
    "SamplerState uSamp : register(s0);\n"
    "SamplerState uShadowSamp : register(s1);\n"    // clamp sampler for the shadow map
    "float shadowFactor(float3 wpos, float3 n){\n"  // 0=shadowed .. 1=lit (4-tap PCF)
    "  if (uShadow.x < 0.5) return 1.0;\n"
    "  float3 wp = wpos + n * uShadow.y * 2.0;\n"
    "  float4 sc = mul(uLightVP, float4(wp,1.0));\n"
    "  if (sc.w <= 0.0) return 1.0;\n"
    "  float3 q = sc.xyz / sc.w;\n"
    "  float2 uv = float2(q.x*0.5+0.5, -q.y*0.5+0.5);\n"
    "  float pz = q.z*0.5+0.5;\n"
    "  if (uv.x<0.0||uv.x>1.0||uv.y<0.0||uv.y>1.0||pz>1.0) return 1.0;\n"
    "  float bias=0.0015; float t=1.0/max(uShadow.z,1.0); float s=0.0;\n"
    "  s += (pz-bias <= uShadowTex.Sample(uShadowSamp, uv+float2(-0.5,-0.5)*t).r)?1.0:0.0;\n"
    "  s += (pz-bias <= uShadowTex.Sample(uShadowSamp, uv+float2( 0.5,-0.5)*t).r)?1.0:0.0;\n"
    "  s += (pz-bias <= uShadowTex.Sample(uShadowSamp, uv+float2(-0.5, 0.5)*t).r)?1.0:0.0;\n"
    "  s += (pz-bias <= uShadowTex.Sample(uShadowSamp, uv+float2( 0.5, 0.5)*t).r)?1.0:0.0;\n"
    "  return s*0.25;\n"
    "}\n"
    "float4 VSDepth(float3 pos:POSITION):SV_POSITION {\n"          // depth-only shadow pass
    "  float4 cp = mul(uMVP, float4(pos,1.0)); cp.z = (cp.z + cp.w) * 0.5; return cp;\n"
    "}\n"
    "struct VSIn { float3 pos:POSITION; float3 nrm:NORMAL; float2 uv:TEXCOORD; float3 col:COLOR; float3 tan:TANGENT; };\n"
    "struct PSIn { float4 pos:SV_POSITION; float3 nrm:NORMAL; float3 world:TEXCOORD1; float2 uv:TEXCOORD0; float3 col:COLOR; float3 tan:TEXCOORD2; };\n"
    "PSIn VSMain(VSIn i){\n"
    "  PSIn o;\n"
    "  float4 cp = mul(uMVP, float4(i.pos,1.0));\n"
    "  cp.z = (cp.z + cp.w) * 0.5;\n"
    "  o.pos = cp;\n"
    "  o.nrm = mul((float3x3)uModel, i.nrm);\n"
    "  o.tan = mul((float3x3)uModel, i.tan);\n"
    "  o.world = mul(uModel, float4(i.pos,1.0)).xyz;\n"
    "  o.uv = i.uv * uTiling + uPbr2.zw;\n"
    "  o.col = i.col;\n"
    "  return o;\n"
    "}\n"
    "float4 PSMain(PSIn i):SV_TARGET {\n"
    "  if (uShadowAlpha >= 0.0) return float4(0,0,0,uShadowAlpha);\n"
    "  float3 N = normalize(i.nrm);\n"
    "  if (uHasNormal > 0.5) {\n"
    "    float3 tn = uNormalTex.Sample(uSamp, i.uv).rgb * 2.0 - 1.0;\n"
    "    tn.xy *= uNormalStrength;\n"
    "    float3 Tn = i.tan - N * dot(N, i.tan);\n"
    "    if (length(Tn) > 1e-5) {\n"
    "      Tn = normalize(Tn); float3 Bn = cross(N, Tn);\n"
    "      float3 pn = Tn * tn.x + Bn * tn.y + N * tn.z;\n"
    "      if (length(pn) > 1e-5) N = normalize(pn);\n"
    "    }\n"
    "  }\n"
    "  float3 base = uColor * i.col;\n"
    "  if (uUseTex > 0.5) base *= uTex.Sample(uSamp, i.uv).rgb;\n"
    "  float3 Vv = normalize(uEye - i.world);\n"
    "  float fz = 1.0 - max(dot(N, Vv), 0.0);\n"
    "  if (uShaderMode > 2.5 && uShaderMode < 3.5)\n"
    "    base = lerp(uGradBot, uGradTop, saturate(N.y * 0.5 + 0.5));\n"
    "  bool fres = uShaderMode > 3.5 && uShaderMode < 4.5;\n"
    "  if (fres) base *= 0.10;\n"
    "  if (uShaderMode > 4.5 && uShaderMode < 5.5) {\n"
    "    float ph = fz * 6.2831853;\n"
    "    base *= float3(0.5+0.5*cos(ph), 0.5+0.5*cos(ph+2.0944), 0.5+0.5*cos(ph+4.1888));\n"
    "  }\n"
    "  bool holo = uShaderMode > 5.5 && uShaderMode < 6.5;\n"
    "  if (holo) base *= 0.18 * (0.55 + 0.45 * sin(i.world.y * 40.0));\n"
    "  if (uShaderMode > 6.5) base = floor(base * 5.0) / 5.0;\n"
    "  float3 emis = uEmissive;\n"
    "  if (uLightCount.z > 0.5) emis *= uEmisTex.Sample(uSamp, i.uv).rgb;\n"
    "  float shiny = uShininess; float metalK = uPbr.x; float specK = uSpecular;\n"
    "  if (uLightCount.y > 0.5) {\n"
    "    float4 mr = uMrTex.Sample(uSamp, i.uv);\n"
    "    metalK *= mr.b;\n"
    "    float rough0 = saturate(1.0 - (uShininess - 4.0) / 124.0);\n"
    "    float rough = saturate(rough0 * mr.g);\n"
    "    shiny = 4.0 + (1.0 - rough) * 124.0;\n"
    "    specK *= clamp(1.0 - rough, 0.04, 1.0);\n"
    "  }\n"
    "  if (uUnlit > 0.5) return float4(base + emis, uAlpha);\n"
    "  bool toon = uShaderMode > 1.5 && uShaderMode < 2.5 && uToonBands > 0.5;\n"
    "  float3 amb = uAmbient * lerp(0.55, 1.15, saturate(N.y * 0.5 + 0.5));\n"
    "  float3 lit = amb; float spec = 0.0;\n"
    "  float sh = shadowFactor(i.world, N);\n"                   // sun occlusion (real cast shadows)
    "  int lc = (int)uLightCount.x;\n"
    "  if (lc < 1) {\n"
    "    float ndl = max(dot(N, uLightDir), 0.0); if (toon) ndl = ceil(ndl*uToonBands)/uToonBands;\n"
    "    lit += uLightColor * ndl * sh;\n"
    "    if (uSpecular > 0.0) { float3 H = normalize(uLightDir + Vv);\n"
    "      spec = pow(max(dot(N,H),0.0), max(shiny,1.0)) * specK * sh; }\n"
    "  } else {\n"
    "    for (int li = 0; li < 16; li++) { if (li >= lc) break;\n"
    "      float4 d0 = uLights[li*4+0]; float4 d1 = uLights[li*4+1];\n"
    "      float4 d2 = uLights[li*4+2]; float4 d3 = uLights[li*4+3];\n"
    "      float3 ld; float at = 1.0;\n"
    "      if (d0.w < 0.5) { ld = normalize(-d0.xyz); }\n"
    "      else { float3 toL = d1.xyz - i.world; float dist = length(toL); ld = toL / max(dist, 1e-4);\n"
    "        at = max(1.0 - dist / max(d1.w, 1e-4), 0.0); at *= at;\n"
    "        if (d0.w > 1.5) { float cs = dot(normalize(d0.xyz), -ld);\n"
    "          float dn = d3.x - d2.w; float sp = dn > 1e-4 ? saturate((cs - d2.w) / dn) : (cs >= d2.w ? 1.0 : 0.0);\n"
    "          at *= sp * sp; } }\n"
    "      float lsh = (d0.w < 0.5) ? sh : 1.0;\n"               // cast shadows apply to the sun only
    "      float ndl = max(dot(N, ld), 0.0); if (toon) ndl = ceil(ndl*uToonBands)/uToonBands;\n"
    "      lit += d2.xyz * ndl * at * lsh;\n"
    "      if (uSpecular > 0.0) { float3 H = normalize(ld + Vv);\n"
    "        spec += pow(max(dot(N,H),0.0), max(shiny,1.0)) * specK * at * lsh; }\n"
    "    }\n"
    "  }\n"
    "  if (uShaderMode > 7.5) lit += fz * fz * lit * 0.6;\n"
    "  float gloss = 1.0;\n"
    "  if (uPbr.z > 0.5) gloss = dot(uSpecTex.Sample(uSamp, i.uv).rgb, float3(0.2126, 0.7152, 0.0722));\n"
    "  if (uPbr.w > 0.5) {\n"
    "    float ao = dot(uAoTex.Sample(uSamp, i.uv).rgb, float3(0.2126, 0.7152, 0.0722));\n"
    "    lit *= (1.0 - uPbr2.x * (1.0 - ao));\n"
    "  }\n"
    "  float metal = saturate(metalK);\n"
    "  float diffK = 1.0 - 0.9 * metal;\n"
    "  float3 f0 = lerp(float3(1,1,1), base, metal);\n"
    "  float3 diff = base * lit * diffK;\n"
    "  float3 rim = float3(0,0,0);\n"
    "  float rs = uRimStr; if ((fres || holo) && rs < 0.8) rs = 1.6;\n"
    "  if (rs > 0.0) rim = uRimColor * (fz*fz*fz * rs);\n"
    "  float3 col = diff + (spec * gloss) * f0 + rim + emis;\n"
    "  float reflAmt = max(uPbr.y, metal);\n"
    "  float reflK = reflAmt * gloss;\n"
    "  if (reflK > 0.0 && uPbr2.y > 0.5) {\n"
    "    float ndv = max(dot(N, Vv), 0.0);\n"
    "    float3 R = reflect(-Vv, N); float ry = clamp(R.y, -1.0, 1.0);\n"
    "    float3 env = lerp(uSky[1].xyz, ry >= 0.0 ? uSky[0].xyz : uSky[2].xyz, abs(ry));\n"
    "    float fr2 = 1.0 - ndv; fr2 = fr2*fr2*fr2*fr2*fr2;\n"
    "    float kk = reflK + (1.0 - reflK) * fr2;\n"
    "    col = col * (1.0 - kk) + env * f0 * kk;\n"
    "  }\n"
    "  if (uFog.x > 0.5) {\n"                                     // fog (Atmosphere.hpp FogFactor, same maths)
    "    float fd = length(uEye - i.world);\n"
    "    float ff;\n"
    "    if (uFog.w < 0.5) ff = saturate((fd - uFog.y) / max(uFog.z - uFog.y, 1e-3));\n"
    "    else if (uFog.w < 1.5) ff = 1.0 - exp(-uFogCol.w * fd);\n"
    "    else { float te = exp(-max(uEye.y - uFog2.x, 0.0) * uFog2.y);\n"
    "           float tw = exp(-max(i.world.y - uFog2.x, 0.0) * uFog2.y);\n"
    "           ff = 1.0 - exp(-uFogCol.w * fd * 0.5 * (te + tw)); }\n"
    "    col = lerp(col, uFogCol.xyz, ff);\n"
    "  }\n"
    "  return float4(col, uAlpha);\n"
    "}\n";

// Exact mirror of the D3D11 constant buffer.
struct CB {
    float mvp[16];
    float model[16];
    float color[3];     float specular;
    float emissive[3];  float shininess;
    float lightDir[3];  float unlit;
    float lightColor[3]; float useTex;
    float ambient[3];   float hasNormal;
    float eye[3];       float normalStrength;
    float tiling[2];    float shadowAlpha; float alpha;
    float rimColor[3];  float shaderMode;
    float gradTop[3];   float toonBands;
    float gradBot[3];   float rimStr;
    float pbr[4];
    float pbr2[4];
    float sky[12];
    float lightCount[4];
    float lights[256];
    float fog[4];
    float fogCol[4];
    float lightVP[16];         // directional shadow-map view-projection
    float shadowP[4];          // x=on y=texelWorld z=mapSize w=unused
    float fog2[4];             // x=height y=falloff (height fog)
};

inline UINT Align(UINT v, UINT a) { return (v + a - 1) & ~(a - 1); }

// One draw, counted into the frame's render statistics.
void DrawCounted12(ID3D12GraphicsCommandList* list, UINT count, UINT first) {
    list->DrawInstanced(count, 1, first, 0);
    RenderStatsCollector::Global().DrawCall(count / 3, count);
}

template <typename T> void Release(T*& p) { if (p) { p->Release(); p = nullptr; } }

} // namespace

// ---- GPU timer: Direct3D 12 timestamp queries ----------------------------------------------------------------------
// Written from Microsoft's public Direct3D 12 documentation (query heaps of D3D12_QUERY_HEAP_TYPE_TIMESTAMP, EndQuery,
// ResolveQueryData into a read-back buffer, ID3D12CommandQueue::GetTimestampFrequency). Each ring slot of TimestampGpuTimer
// owns kMaxStamps queries and the same number of 8-byte places in one read-back buffer; a frame's stamps are resolved at its
// end, on its own command list, and read only once the fence value of that frame is reached: the CPU never waits for them.
// COMPILE-CHECKED ONLY (MinGW): never run on a Direct3D 12 device here.
class D3D12GpuTimer final : public TimestampGpuTimer {
public:
    D3D12GpuTimer(ID3D12Device* dev, ID3D12CommandQueue* queue, ID3D12Fence* fence, ID3D12GraphicsCommandList* const* list,
                  const bool* recording, const UINT64* frameFence)
        : m_fence(fence), m_list(list), m_recording(recording), m_frameFence(frameFence) {
        D3D12_QUERY_HEAP_DESC qd{}; qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP; qd.Count = (UINT)(kSlots * kMaxStamps);
        if (FAILED(dev->CreateQueryHeap(&qd, IID_ID3D12QueryHeap, (void**)&m_heap))) m_heap = nullptr;
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC bd{}; bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = (UINT64)kSlots * kMaxStamps * 8;
        bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.Format = DXGI_FORMAT_UNKNOWN; bd.SampleDesc.Count = 1;
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                               IID_ID3D12Resource, (void**)&m_readback))) m_readback = nullptr;
        UINT64 f = 0;
        if (queue && SUCCEEDED(queue->GetTimestampFrequency(&f))) m_frequency = (double)f;
    }
    ~D3D12GpuTimer() override { if (m_heap) m_heap->Release(); if (m_readback) m_readback->Release(); }
    const char* Name() const override { return "d3d12-timestamp"; }

protected:
    bool Stamp(int slot, int index) override {
        if (!m_heap || !m_readback || !*m_recording || m_frequency <= 0.0) return false;
        (*m_list)->EndQuery(m_heap, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)(slot * kMaxStamps + index));
        if (index + 1 > m_used[slot]) m_used[slot] = index + 1;
        return true;
    }
    void FrameBegun(int slot) override { m_used[slot] = 0; m_ready[slot] = 0; }
    void FrameEnded(int slot) override {
        if (!m_used[slot] || !*m_recording) return;
        (*m_list)->ResolveQueryData(m_heap, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)(slot * kMaxStamps), (UINT)m_used[slot], m_readback,
                                    (UINT64)slot * kMaxStamps * 8);
        m_ready[slot] = *m_frameFence;   // the frame's fence value: its stamps are readable once the GPU reaches it
    }
    bool Read(int slot, int count, std::vector<std::uint64_t>& ticks, double& perSecond, bool& invalid) override {
        if (!m_ready[slot] || count > m_used[slot]) { invalid = true; return true; }
        if (m_fence->GetCompletedValue() < m_ready[slot]) return false;   // not finished yet: never waited for
        D3D12_RANGE rr{(SIZE_T)slot * kMaxStamps * 8, (SIZE_T)(slot * kMaxStamps + count) * 8};
        void* mapped = nullptr;
        if (FAILED(m_readback->Map(0, &rr, &mapped)) || !mapped) { invalid = true; return true; }
        ticks.assign((std::size_t)count, 0);
        std::memcpy(ticks.data(), (const unsigned char*)mapped + rr.Begin, (std::size_t)count * 8);
        D3D12_RANGE none{0, 0};
        m_readback->Unmap(0, &none);
        perSecond = m_frequency;
        invalid = false;
        return true;
    }

private:
    ID3D12Fence* m_fence;
    ID3D12GraphicsCommandList* const* m_list;
    const bool* m_recording;
    const UINT64* m_frameFence;
    ID3D12QueryHeap* m_heap = nullptr;
    ID3D12Resource* m_readback = nullptr;
    double m_frequency = 0.0;
    int m_used[kSlots] = {};
    UINT64 m_ready[kSlots] = {};
};

struct D3D12Renderer::Impl {
    static constexpr int kFrames = 3;                  // frames in flight (the frame ring)
    ID3D12Device*              dev   = nullptr;
    ID3D12CommandQueue*        queue = nullptr;
    ID3D12GraphicsCommandList* list  = nullptr;
    ID3D12Fence*               fence = nullptr;
    HANDLE                     fenceEvent = nullptr;
    UINT64                     fenceValue = 0;        // the last value signalled
    UINT64                     frameFence = 0;        // the value this frame signals when it is sent
    bool                       recording = false;     // the list is open for this frame
    ID3D12RootSignature*       rootSig = nullptr;
    ID3D12PipelineState*       psoOpaque = nullptr;
    ID3D12PipelineState*       psoBlend  = nullptr;
    ID3D12PipelineState*       psoDepth  = nullptr;   // depth-only shadow pass (single-sample)
    UINT                       msaa = 1;              // MSAA sample count for the main targets

    // The frame ring: per slot a command allocator, the per-frame upload buffers (vertices, constants; persistently
    // mapped) and a range of the shader-visible descriptor heap, and the fence value signalled after the slot's frame.
    // A slot is reused only once the GPU has reached its fence value (waited for only when it has not).
    struct Slot {
        ID3D12CommandAllocator* alloc = nullptr;
        UINT64 fence = 0;
        ID3D12Resource* vbUpload = nullptr; UINT vbCap = 0; UINT8* vbPtr = nullptr;
        ID3D12Resource* cbUpload = nullptr; UINT cbCap = 0; UINT8* cbPtr = nullptr;
    };
    Slot slots[kFrames];
    int slot = 0;
    Slot& Cur() { return slots[slot]; }

    // Objects the GPU may still use (an older frame's, or this frame's), released once the fence passes their value.
    struct Grave { IUnknown* obj; UINT64 fence; };
    std::vector<Grave> grave;
    void Bury(IUnknown* obj) { if (obj) grave.push_back({obj, recording ? frameFence : fenceValue}); }
    template <typename T> void BuryAndClear(T*& p) { Bury(p); p = nullptr; }
    void CollectGrave();

    // Waits, counted (CpuWaits / FullGpuWaits): every time the CPU stops for the GPU, and those for the frame just sent.
    std::uint64_t cpuWaits = 0, fullWaits = 0;

    // Directional shadow map (single-sample depth texture, sampled in the main pass).
    ID3D12Resource*            shadowTex = nullptr;
    int                        shadowSize = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE shadowSrvCpu{};       // staging-heap SRV for the shadow map
    bool EnsureShadow(int size);

    // Descriptor heaps.
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    ID3D12DescriptorHeap* dsvHeap = nullptr;
    ID3D12DescriptorHeap* srvHeap = nullptr;      // shader-visible: one ring range per frame slot (7 SRVs / draw)
    ID3D12DescriptorHeap* srvStage = nullptr;     // non-shader-visible: cached texture SRVs
    UINT srvInc = 0, rtvInc = 0, dsvInc = 0;
    UINT srvRingCap = 0, srvRingNext = 0;         // per-slot ring size and cursor (reset per frame)
    UINT stageCap = 0, stageNext = 0;             // staging cursor (persistent)

    // Size-dependent targets.
    int w = 0, h = 0;
    ID3D12Resource* colorTex = nullptr;           // RGBA8 render target (multisampled when msaa>1)
    ID3D12Resource* depthTex = nullptr;           // depth (multisampled when msaa>1)
    ID3D12Resource* resolveTex = nullptr;         // single-sample MSAA resolve target (msaa>1 only)
    UINT readbackPitch = 0;

    // Read-back. Each stream (SetReadbackStream; -1 = the synchronous one) has a ring of kFrames read-back buffers, one
    // per frame in flight, each with the fence value of the frame copied into it. A stream returns the newest finished
    // frame without waiting; the synchronous read-back waits for the frame it just sent.
    struct Readback {
        ID3D12Resource* buf[kFrames] = {};
        UINT64 fence[kFrames] = {};
        bool filled[kFrames] = {};
        int w = 0, h = 0, next = 0;
        std::chrono::steady_clock::time_point last{};
    };
    std::unordered_map<int, Readback> readbacks;
    int stream = -1;
    bool EnsureReadback(Readback& rb, int W, int H);

    UINT vbNext = 0, cbNext = 0;                   // this frame's cursors in the slot's upload buffers
    UINT cbStride = 0;                             // aligned sizeof(CB)

    // From the shared TextureAsset (TextureAsset.hpp); `serial` is the asset version uploaded, `slot` the staging-heap
    // descriptor it owns (reused when the picture is uploaded again, so reloads do not use up the heap).
    struct Tex { ID3D12Resource* res; D3D12_CPU_DESCRIPTOR_HANDLE srv; std::uint64_t serial = 0; std::size_t gpuBytes = 0; };
    std::unordered_map<std::string, Tex> texCache;
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> freeSlots;   // staging descriptors of textures the library let go of
    unsigned texLibGen = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE whiteSrv{};       // 1x1 white default for unused slots

    std::unique_ptr<GpuTimer> hwTimer;            // HardwareTimer(); released before the device

    std::vector<float> verts;
    std::vector<std::uint32_t> pixels;

    bool EnsureTargets(int W, int H);
    void DestroyTargets();
    D3D12_CPU_DESCRIPTOR_HANDLE TextureFor(const std::string& name);   // -> staging SRV handle
    void PrepareTextures(const Scene& scene);
    void Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to);
    bool MakeUpload(UINT bytes, ID3D12Resource*& res, UINT8*& ptr);   // a persistently mapped upload buffer
    bool VertexSpace(UINT bytes);  // room in this slot's vertex upload buffer (grows it without waiting)
    bool BeginFrame();             // take the next slot (waiting only if its frame is not done), open the list
    void SendFrame();              // close, execute, signal this frame's fence
    void AbortFrame();             // a frame that failed half way: close the list, send nothing
    void WaitFence(UINT64 v, bool full);
    void WaitIdle() { WaitFence(fenceValue, true); }
};

void D3D12Renderer::Impl::Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.StateBefore = from;
    b.Transition.StateAfter = to;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    list->ResourceBarrier(1, &b);
}

void D3D12Renderer::Impl::WaitFence(UINT64 v, bool full) {
    if (fence->GetCompletedValue() >= v) return;
    ++cpuWaits;
    if (full) ++fullWaits;
    fence->SetEventOnCompletion(v, fenceEvent);
    WaitForSingleObject(fenceEvent, INFINITE);
}

void D3D12Renderer::Impl::CollectGrave() {
    const UINT64 done = fence->GetCompletedValue();
    std::size_t keep = 0;
    for (std::size_t i = 0; i < grave.size(); ++i) {
        if (grave[i].fence <= done) grave[i].obj->Release();
        else grave[keep++] = grave[i];
    }
    grave.resize(keep);
}

bool D3D12Renderer::Impl::MakeUpload(UINT bytes, ID3D12Resource*& res, UINT8*& ptr) {
    D3D12_HEAP_PROPERTIES up{}; up.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bd{}; bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = bytes; bd.Height = 1;
    bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.Format = DXGI_FORMAT_UNKNOWN; bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    res = nullptr; ptr = nullptr;
    if (FAILED(dev->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                           IID_ID3D12Resource, (void**)&res)) || !res) { res = nullptr; return false; }
    D3D12_RANGE nr{0, 0};
    if (FAILED(res->Map(0, &nr, (void**)&ptr)) || !ptr) { Release(res); ptr = nullptr; return false; }
    return true;
}

// Room for `bytes` more vertex bytes in this frame slot's upload buffer. A bigger buffer replaces it; the old one goes once
// the GPU has finished this frame (draws already recorded still read it), so nothing waits.
bool D3D12Renderer::Impl::VertexSpace(UINT bytes) {
    Slot& s = Cur();
    if (vbNext + bytes <= s.vbCap) return true;
    const UINT need = vbNext + bytes + (1u << 20);
    BuryAndClear(s.vbUpload); s.vbPtr = nullptr; s.vbCap = 0;
    if (!MakeUpload(need, s.vbUpload, s.vbPtr)) return false;
    s.vbCap = need; vbNext = 0;
    return true;
}

// The next frame slot: the CPU waits only when the GPU has not finished the frame that used it kFrames frames ago.
bool D3D12Renderer::Impl::BeginFrame() {
    slot = (slot + 1) % kFrames;
    Slot& s = Cur();
    WaitFence(s.fence, false);
    CollectGrave();
    if (FAILED(s.alloc->Reset()) || FAILED(list->Reset(s.alloc, psoOpaque))) return false;
    frameFence = fenceValue + 1;
    recording = true;
    vbNext = 0; cbNext = 0; srvRingNext = 0;
    return true;
}

void D3D12Renderer::Impl::SendFrame() {
    list->Close();
    ID3D12CommandList* lists[] = {list};
    queue->ExecuteCommandLists(1, lists);
    queue->Signal(fence, frameFence);
    fenceValue = frameFence;
    Cur().fence = frameFence;
    recording = false;
}

void D3D12Renderer::Impl::AbortFrame() {
    if (!recording) return;
    list->Close();   // nothing sent; the slot's allocator is reset when the slot comes round again
    recording = false;
}

static int D3D12GpuTextureCategory() { static const int id = MemoryTracker::Global().Category("Textures (GPU)"); return id; }

// Upload a texture and return its (staging-heap) SRV handle. The pixels come from the shared TextureAsset (one decode for
// every renderer) with our own gamma-correct mip chain; a new asset serial (hot reload, reimport, painted splat)
// uploads again into the same descriptor slot. Failures fall back to the 1x1 white default so a slot is always bound.
// Uploads are recorded on the frame's command list (no wait); RenderToPixels calls this for every picture of the frame
// right after the list opens (PrepareTextures), so the copies come before the draws and a later call is a cache hit.
D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::Impl::TextureFor(const std::string& name) {
    if (name.empty()) return whiteSrv;
    const TextureAsset* asset = textures::ForRender(name);
    const std::uint64_t serial = asset ? asset->serial : 0;
    D3D12_CPU_DESCRIPTOR_HANDLE slot{};
    auto it = texCache.find(name);
    if (it != texCache.end()) {
        if (it->second.serial == serial) return it->second.srv;
        // A new version: the old resource goes once the frames that drew with it are done; keep its descriptor slot.
        if (it->second.srv.ptr != whiteSrv.ptr) slot = it->second.srv;
        Bury(it->second.res);
        if (it->second.gpuBytes) MemoryTracker::Global().Remove(D3D12GpuTextureCategory(), std::int64_t(it->second.gpuBytes), 1);
        texCache.erase(it);
    }
    if (!slot.ptr && !freeSlots.empty()) { slot = freeSlots.back(); freeSlots.pop_back(); }
    if (!slot.ptr && stageNext < stageCap) {
        slot = srvStage->GetCPUDescriptorHandleForHeapStart();
        slot.ptr += (size_t)stageNext * srvInc; stageNext++;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE handle = whiteSrv;
    ID3D12Resource* res = nullptr;
    std::size_t gpuBytes = 0;
    if (asset && asset->Valid() && slot.ptr && recording) {   // uploads are recorded on the frame's command list
        std::vector<Image> built;
        const std::vector<Image>* levels = &asset->UploadLevels(built);
        const UINT n = (UINT)levels->size();
        const UINT iw = (UINT)asset->Width(), ih = (UINT)asset->Height();
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        rd.Width = iw; rd.Height = ih; rd.DepthOrArraySize = 1; rd.MipLevels = (UINT16)n;
        rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if (SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_ID3D12Resource, (void**)&res)) && res) {
            // One upload buffer holding every level at its (256-aligned-pitch) footprint.
            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp(n);
            std::vector<UINT> rows(n);
            std::vector<UINT64> rowBytes(n);
            UINT64 total = 0;
            dev->GetCopyableFootprints(&rd, 0, n, 0, fp.data(), rows.data(), rowBytes.data(), &total);
            D3D12_HEAP_PROPERTIES up{}; up.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC bd{};
            bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = total; bd.Height = 1;
            bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.Format = DXGI_FORMAT_UNKNOWN;
            bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            ID3D12Resource* upRes = nullptr;
            if (SUCCEEDED(dev->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_ID3D12Resource, (void**)&upRes)) && upRes) {
                UINT8* dst = nullptr; D3D12_RANGE nr{0, 0};
                if (SUCCEEDED(upRes->Map(0, &nr, (void**)&dst)) && dst) {
                    for (UINT l = 0; l < n; ++l) {
                        const Image& lv = (*levels)[l];
                        const UINT lw = (UINT)lv.Width(), lh = (UINT)lv.Height();
                        for (UINT y = 0; y < lh; ++y)
                            std::memcpy(dst + fp[l].Offset + (size_t)y * fp[l].Footprint.RowPitch,
                                        lv.Data() + (size_t)y * lw * 4, (size_t)lw * 4);
                        gpuBytes += lv.Pixels().size();
                    }
                    upRes->Unmap(0, nullptr);
                }
                // The copies go on this frame's command list, ahead of its draws (the queue keeps them in order); the
                // upload buffer is released once the GPU has finished the frame. No wait.
                for (UINT l = 0; l < n; ++l) {
                    D3D12_TEXTURE_COPY_LOCATION d{}; d.pResource = res;
                    d.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; d.SubresourceIndex = l;
                    D3D12_TEXTURE_COPY_LOCATION sLoc{}; sLoc.pResource = upRes;
                    sLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; sLoc.PlacedFootprint = fp[l];
                    list->CopyTextureRegion(&d, 0, 0, 0, &sLoc, nullptr);
                }
                Barrier(res, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                RenderStatsCollector::Global().Upload(total);
                Bury(upRes);
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd.Texture2D.MipLevels = n;
            dev->CreateShaderResourceView(res, &sd, slot);
            handle = slot;
        }
    }
    if (handle.ptr == whiteSrv.ptr) {
        if (slot.ptr) freeSlots.push_back(slot);   // nothing made: give the slot back
        gpuBytes = 0;
    }
    if (gpuBytes) MemoryTracker::Global().Add(D3D12GpuTextureCategory(), std::int64_t(gpuBytes), 1);
    texCache[name] = Tex{res, handle, serial, gpuBytes};
    return handle;
}

// Every picture this frame draws with, uploaded (or uploaded again) before recording starts, and the copies of names
// the texture library let go of freed.
void D3D12Renderer::Impl::PrepareTextures(const Scene& scene) {
    if (texLibGen != textures::Generation()) {
        for (auto it = texCache.begin(); it != texCache.end();) {
            if (it->first == "__white__" || textures::IsHeld(it->first)) { ++it; continue; }
            Bury(it->second.res);
            if (it->second.srv.ptr && it->second.srv.ptr != whiteSrv.ptr) freeSlots.push_back(it->second.srv);
            if (it->second.gpuBytes) MemoryTracker::Global().Remove(D3D12GpuTextureCategory(), std::int64_t(it->second.gpuBytes), 1);
            it = texCache.erase(it);
        }
        texLibGen = textures::Generation();
    }
    for (const auto& up : scene.Objects()) {
        const GameObject* go = up.get();
        if (!go || !go->ActiveInHierarchy()) continue;
        const MeshRenderer* mr = go->GetComponent<MeshRenderer>();
        if (!mr || !mr->enabled) continue;
        for (const std::string* n : {&mr->texture, &mr->normalMap, &mr->specularMap, &mr->aoMap, &mr->metallicRoughnessMap, &mr->emissiveMap})
            if (!n->empty()) TextureFor(*n);
        for (const std::string& n : mr->slotTextures) if (!n.empty()) TextureFor(n);
    }
}

// ===========================================================================
bool D3D12Renderer::Init(void* adapter) {
    if (m_impl) return true;
    m_impl = new Impl();
    Impl* p = m_impl;

    if (FAILED(D3D12CreateDevice(static_cast<IUnknown*>(adapter), D3D_FEATURE_LEVEL_11_0, IID_ID3D12Device, (void**)&p->dev))) {
        Log::Error("[d3d12] device creation failed"); Destroy(); return false;
    }
    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(p->dev->CreateCommandQueue(&qd, IID_ID3D12CommandQueue, (void**)&p->queue)) ||
        FAILED(p->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_ID3D12CommandAllocator, (void**)&p->slots[0].alloc)) ||
        FAILED(p->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_ID3D12CommandAllocator, (void**)&p->slots[1].alloc)) ||
        FAILED(p->dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_ID3D12CommandAllocator, (void**)&p->slots[2].alloc)) ||
        FAILED(p->dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, p->slots[0].alloc, nullptr, IID_ID3D12GraphicsCommandList, (void**)&p->list)) ||
        FAILED(p->dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, (void**)&p->fence))) {
        Log::Error("[d3d12] command objects failed"); Destroy(); return false;
    }
    p->list->Close();
    p->fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);

    // Root signature: b0 = CBV (root descriptor), table of t0..t3 (SRV), static sampler s0.
    D3D12_DESCRIPTOR_RANGE srvRange{};
    srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    srvRange.NumDescriptors = 7; srvRange.BaseShaderRegister = 0;   // t0..t3 material, t4 shadow, t5 MR, t6 emissive
    srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister = 0;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &srvRange;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC samps[2]{};
    samps[0].Filter = D3D12_FILTER_ANISOTROPIC; samps[0].MaxAnisotropy = 8;
    samps[0].AddressU = samps[0].AddressV = samps[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    samps[0].MaxLOD = D3D12_FLOAT32_MAX; samps[0].ShaderRegister = 0;
    samps[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    samps[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;   // shadow map: clamp at borders (outside = lit)
    samps[1].AddressU = samps[1].AddressV = samps[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samps[1].MaxLOD = D3D12_FLOAT32_MAX; samps[1].ShaderRegister = 1;
    samps[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rs{};
    rs.NumParameters = 2; rs.pParameters = params;
    rs.NumStaticSamplers = 2; rs.pStaticSamplers = samps;
    rs.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ID3DBlob* rsb = nullptr; ID3DBlob* rerr = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &rsb, &rerr))) {
        if (rerr) rerr->Release();
        Log::Error("[d3d12] root signature serialize failed"); Destroy(); return false;
    }
    p->dev->CreateRootSignature(0, rsb->GetBufferPointer(), rsb->GetBufferSize(), IID_ID3D12RootSignature, (void**)&p->rootSig);
    rsb->Release();
    if (!p->rootSig) { Log::Error("[d3d12] root signature create failed"); Destroy(); return false; }

    // Compile the shared HLSL (shader model 5.1 for D3D12).
    ID3DBlob* vsb = nullptr; ID3DBlob* psb = nullptr; ID3DBlob* err = nullptr;
    const SIZE_T n = (SIZE_T)std::strlen(kHLSL12);
    if (FAILED(TimedShaderBuild([&] { return D3DCompile(kHLSL12, n, "okay3d12", nullptr, nullptr, "VSMain", "vs_5_1", 0, 0, &vsb, &err); })) ||
        FAILED(TimedShaderBuild([&] { return D3DCompile(kHLSL12, n, "okay3d12", nullptr, nullptr, "PSMain", "ps_5_1", 0, 0, &psb, &err); }))) {
        if (err) err->Release();
        if (vsb) vsb->Release();
        Log::Error("[d3d12] shader compile failed"); Destroy(); return false;
    }

    D3D12_INPUT_ELEMENT_DESC il[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 44, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };
    // Pick the highest MSAA level (up to 4x) the device supports for BOTH the colour
    // and depth formats; fall back to 1 (no MSAA) when unsupported.
    p->msaa = 1;
    for (UINT s = 4; s >= 2; s >>= 1) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS qc{}; qc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; qc.SampleCount = s;
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS qd{}; qd.Format = DXGI_FORMAT_D32_FLOAT; qd.SampleCount = s;
        if (SUCCEEDED(p->dev->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &qc, sizeof(qc))) && qc.NumQualityLevels > 0 &&
            SUCCEEDED(p->dev->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &qd, sizeof(qd))) && qd.NumQualityLevels > 0) {
            p->msaa = s; break;
        }
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = p->rootSig;
    pso.VS = {vsb->GetBufferPointer(), vsb->GetBufferSize()};
    pso.PS = {psb->GetBufferPointer(), psb->GetBufferSize()};
    pso.InputLayout = {il, 5};
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1; pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pso.SampleDesc.Count = p->msaa; pso.SampleMask = 0xFFFFFFFF;
    // Rasterizer (no cull, like the other backends).
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.RasterizerState.DepthClipEnable = TRUE;
    // Depth (LESS_EQUAL, write on).
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    // Blend off (opaque).
    for (int i = 0; i < 8; ++i) pso.BlendState.RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(p->dev->CreateGraphicsPipelineState(&pso, IID_ID3D12PipelineState, (void**)&p->psoOpaque))) {
        vsb->Release(); psb->Release(); Log::Error("[d3d12] opaque PSO failed"); Destroy(); return false;
    }
    // Transparent variant: alpha blend + no depth write.
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    pso.BlendState.RenderTarget[0].BlendEnable = TRUE;
    pso.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
    pso.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    pso.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
    pso.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
    pso.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    pso.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
    p->dev->CreateGraphicsPipelineState(&pso, IID_ID3D12PipelineState, (void**)&p->psoBlend);
    vsb->Release(); psb->Release();

    // Depth-only PSO for the shadow-map pass: position-only input, no pixel shader,
    // no render target, single-sample D32 depth, depth write on.
    ID3DBlob* vdb = nullptr; ID3DBlob* derr = nullptr;
    if (SUCCEEDED(TimedShaderBuild([&] { return D3DCompile(kHLSL12, n, "okay3d12", nullptr, nullptr, "VSDepth", "vs_5_1", 0, 0, &vdb, &derr); })) && vdb) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC dp{};
        dp.pRootSignature = p->rootSig;
        dp.VS = {vdb->GetBufferPointer(), vdb->GetBufferSize()};
        dp.InputLayout = {il, 1};                 // POSITION only
        dp.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        dp.NumRenderTargets = 0;
        dp.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        dp.SampleDesc.Count = 1; dp.SampleMask = 0xFFFFFFFF;
        dp.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        dp.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        dp.RasterizerState.DepthClipEnable = TRUE;
        dp.DepthStencilState.DepthEnable = TRUE;
        dp.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        dp.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        p->dev->CreateGraphicsPipelineState(&dp, IID_ID3D12PipelineState, (void**)&p->psoDepth);
        vdb->Release();
    }
    if (derr) derr->Release();

    // Descriptor heaps.
    p->srvInc = p->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    p->rtvInc = p->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_DESCRIPTOR_HEAP_DESC rh{}; rh.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; rh.NumDescriptors = 1;
    p->dev->CreateDescriptorHeap(&rh, IID_ID3D12DescriptorHeap, (void**)&p->rtvHeap);
    D3D12_DESCRIPTOR_HEAP_DESC dh{}; dh.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV; dh.NumDescriptors = 2;  // [0]=main depth [1]=shadow
    p->dev->CreateDescriptorHeap(&dh, IID_ID3D12DescriptorHeap, (void**)&p->dsvHeap);
    p->dsvInc = p->dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    p->srvRingCap = 4096;   // per frame slot: 7 SRVs/draw -> about 585 draws/frame
    D3D12_DESCRIPTOR_HEAP_DESC sh{}; sh.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    sh.NumDescriptors = p->srvRingCap * Impl::kFrames; sh.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    p->dev->CreateDescriptorHeap(&sh, IID_ID3D12DescriptorHeap, (void**)&p->srvHeap);
    p->stageCap = 1024;
    D3D12_DESCRIPTOR_HEAP_DESC st{}; st.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; st.NumDescriptors = p->stageCap;
    p->dev->CreateDescriptorHeap(&st, IID_ID3D12DescriptorHeap, (void**)&p->srvStage);
    if (!p->rtvHeap || !p->dsvHeap || !p->srvHeap || !p->srvStage) { Destroy(); return false; }

    // 1x1 white default texture (for unused t1..t3 / textureless materials).
    {
        D3D12_HEAP_PROPERTIES up{}; up.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bd{}; bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = 256; bd.Height = 1;
        bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.Format = DXGI_FORMAT_UNKNOWN; bd.SampleDesc.Count = 1;
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        // We just need a valid SRV; reuse a default-heap 1x1 texture seeded white.
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd{}; rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        rd.Width = 1; rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
        rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rd.SampleDesc.Count = 1;
        ID3D12Resource* wt = nullptr;
        if (SUCCEEDED(p->dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_ID3D12Resource, (void**)&wt)) && wt) {
            ID3D12Resource* upRes = nullptr;
            if (SUCCEEDED(p->dev->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_ID3D12Resource, (void**)&upRes)) && upRes) {
                UINT8* dst = nullptr; D3D12_RANGE nr{0, 0};
                if (SUCCEEDED(upRes->Map(0, &nr, (void**)&dst)) && dst) { dst[0] = dst[1] = dst[2] = dst[3] = 255; upRes->Unmap(0, nullptr); }
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{}; p->dev->GetCopyableFootprints(&rd, 0, 1, 0, &fp, nullptr, nullptr, nullptr);
                p->slots[0].alloc->Reset(); p->list->Reset(p->slots[0].alloc, nullptr);
                D3D12_TEXTURE_COPY_LOCATION d{}; d.pResource = wt; d.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; d.SubresourceIndex = 0;
                D3D12_TEXTURE_COPY_LOCATION sLoc{}; sLoc.pResource = upRes; sLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; sLoc.PlacedFootprint = fp;
                p->list->CopyTextureRegion(&d, 0, 0, 0, &sLoc, nullptr);
                p->Barrier(wt, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                p->list->Close();
                ID3D12CommandList* lists[] = {p->list}; p->queue->ExecuteCommandLists(1, lists);
                p->queue->Signal(p->fence, ++p->fenceValue); p->slots[0].fence = p->fenceValue;
                p->WaitIdle();   // once, at start-up
                upRes->Release();
            }
            D3D12_CPU_DESCRIPTOR_HANDLE cpu = p->srvStage->GetCPUDescriptorHandleForHeapStart();
            cpu.ptr += (size_t)p->stageNext * p->srvInc; p->stageNext++;
            D3D12_SHADER_RESOURCE_VIEW_DESC sd{}; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd.Texture2D.MipLevels = 1;
            p->dev->CreateShaderResourceView(wt, &sd, cpu);
            p->whiteSrv = cpu;
            p->texCache["__white__"] = Impl::Tex{wt, cpu};
        }
    }

    // Constant-buffer ring per frame slot (256-aligned stride, room for many draws/frame).
    p->cbStride = Align((UINT)sizeof(CB), 256);
    for (Impl::Slot& sl : p->slots)
        if (p->MakeUpload(p->cbStride * 1024, sl.cbUpload, sl.cbPtr)) sl.cbCap = p->cbStride * 1024;
    for (const Impl::Slot& sl : p->slots) if (!sl.cbPtr) { Destroy(); return false; }
    return p->dev && p->rootSig && p->psoOpaque;
}

bool D3D12Renderer::Available() const { return m_impl && m_impl->dev && m_impl->psoOpaque; }

// Old targets go once the frames that drew into them are done (no wait).
void D3D12Renderer::Impl::DestroyTargets() {
    BuryAndClear(colorTex); BuryAndClear(depthTex); BuryAndClear(resolveTex);
}

bool D3D12Renderer::Impl::EnsureTargets(int W, int H) {
    if (colorTex && W == w && H == h) return true;
    DestroyTargets();
    w = W; h = H;
    // When MSAA is on, colour rests in RESOLVE_SOURCE (resolved into a 1-sample target
    // before read-back); without MSAA it rests in COPY_SOURCE (copied straight to readback).
    const D3D12_RESOURCE_STATES colorRest = (msaa > 1) ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE
                                                       : D3D12_RESOURCE_STATE_COPY_SOURCE;
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    // Color RT (multisampled when msaa>1).
    D3D12_RESOURCE_DESC rd{}; rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = (UINT)W; rd.Height = (UINT)H; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rd.SampleDesc.Count = msaa;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE cv{}; cv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            colorRest, &cv, IID_ID3D12Resource, (void**)&colorTex))) return false;
    {
        D3D12_RENDER_TARGET_VIEW_DESC rv{}; rv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rv.ViewDimension = (msaa > 1) ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
        dev->CreateRenderTargetView(colorTex, &rv, rtvHeap->GetCPUDescriptorHandleForHeapStart());
    }
    // Depth (multisampled to match the colour target).
    D3D12_RESOURCE_DESC dd = rd; dd.Format = DXGI_FORMAT_D32_FLOAT;
    dd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE dcv{}; dcv.Format = DXGI_FORMAT_D32_FLOAT; dcv.DepthStencil.Depth = 1.0f;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &dd,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &dcv, IID_ID3D12Resource, (void**)&depthTex))) return false;
    D3D12_DEPTH_STENCIL_VIEW_DESC dvd{}; dvd.Format = DXGI_FORMAT_D32_FLOAT;
    dvd.ViewDimension = (msaa > 1) ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
    dev->CreateDepthStencilView(depthTex, &dvd, dsvHeap->GetCPUDescriptorHandleForHeapStart());   // slot 0
    // MSAA resolve target (single-sample): rests in COPY_SOURCE, resolved into each frame.
    if (msaa > 1) {
        D3D12_RESOURCE_DESC rr = rd; rr.SampleDesc.Count = 1; rr.Flags = D3D12_RESOURCE_FLAG_NONE;
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rr,
                D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr, IID_ID3D12Resource, (void**)&resolveTex))) return false;
    }
    readbackPitch = Align((UINT)W * 4, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);   // the read-back rows (Impl::Readback)
    return true;
}

// A stream's ring of read-back buffers at W x H (256-aligned rows); made again, empty, when the size changed. The old
// buffers go once the frames that copy into them are done.
bool D3D12Renderer::Impl::EnsureReadback(Readback& rb, int W, int H) {
    if (rb.buf[0] && rb.w == W && rb.h == H) return true;
    for (int i = 0; i < kFrames; ++i) { BuryAndClear(rb.buf[i]); rb.fence[i] = 0; rb.filled[i] = false; }
    rb.w = rb.h = 0; rb.next = 0;
    D3D12_HEAP_PROPERTIES rbp{}; rbp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rbd{}; rbd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rbd.Width = (UINT64)Align((UINT)W * 4, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT) * (UINT64)H;
    rbd.Height = 1; rbd.DepthOrArraySize = 1; rbd.MipLevels = 1; rbd.Format = DXGI_FORMAT_UNKNOWN;
    rbd.SampleDesc.Count = 1; rbd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    for (int i = 0; i < kFrames; ++i)
        if (FAILED(dev->CreateCommittedResource(&rbp, D3D12_HEAP_FLAG_NONE, &rbd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                               IID_ID3D12Resource, (void**)&rb.buf[i])) || !rb.buf[i]) { rb.buf[i] = nullptr; return false; }
    rb.w = W; rb.h = H;
    return true;
}

// (Re)create the directional shadow map: a single-sample R32-typeless depth texture
// used as a DSV (depth pass, dsvHeap slot 1) and an SRV (main pass PCF lookup, in the
// staging heap). Returns false on failure (renderer still works, no shadows).
bool D3D12Renderer::Impl::EnsureShadow(int size) {
    if (shadowTex && shadowSize == size) return true;
    BuryAndClear(shadowTex);   // the old map goes once the frames that used it are done
    shadowSize = 0;
    if (!psoDepth) return false;
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{}; rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = (UINT)size; rd.Height = (UINT)size; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R32_TYPELESS; rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE dcv{}; dcv.Format = DXGI_FORMAT_D32_FLOAT; dcv.DepthStencil.Depth = 1.0f;
    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &dcv, IID_ID3D12Resource, (void**)&shadowTex))) return false;
    // DSV in dsvHeap slot 1.
    D3D12_CPU_DESCRIPTOR_HANDLE dsv1 = dsvHeap->GetCPUDescriptorHandleForHeapStart();
    dsv1.ptr += (size_t)dsvInc;
    D3D12_DEPTH_STENCIL_VIEW_DESC dvd{}; dvd.Format = DXGI_FORMAT_D32_FLOAT; dvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    dev->CreateDepthStencilView(shadowTex, &dvd, dsv1);
    // SRV in the staging heap (copied into the per-draw ring as t4).
    if (shadowSrvCpu.ptr == 0) {
        shadowSrvCpu = srvStage->GetCPUDescriptorHandleForHeapStart();
        shadowSrvCpu.ptr += (size_t)stageNext * srvInc; stageNext++;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{}; sd.Format = DXGI_FORMAT_R32_FLOAT;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 1;
    dev->CreateShaderResourceView(shadowTex, &sd, shadowSrvCpu);
    shadowSize = size;
    return true;
}

const std::uint32_t* D3D12Renderer::RenderToPixels(const Scene& scene, const Mat4& vp, const Vec3& eye,
                                                   int w, int h, int /*samples*/,
                                                   float clearR, float clearG, float clearB, float clearA,
                                                   const GameObject* ignore) {
    if (!Available() || w < 1 || h < 1) return nullptr;
    Impl* p = m_impl;
    // The next frame slot of the ring: the CPU waits here only when the GPU has not finished the frame sent kFrames
    // frames ago (never for the frame before this one).
    if (!p->BeginFrame()) { p->AbortFrame(); return nullptr; }
    Impl::Slot& S = p->Cur();
    // Statistics and GPU timer scopes of this frame (Debug/RenderStats.hpp). Ended before the list is sent, so the timer's
    // last stamp and its resolve are recorded on this frame's list.
    std::unique_ptr<RenderFrameMarks> marks(new RenderFrameMarks());
    if (!p->EnsureTargets(w, h)) { marks.reset(); p->AbortFrame(); return nullptr; }

    p->PrepareTextures(scene);   // uploads are recorded on this frame's list, before its draws

    visibility::Build(scene, vp, eye, w, h, visibility::RenderViewFovY(), ignore);

    // ---- Shadow-map depth pre-pass (directional cast shadows) -----------------
    // Render scene depth from the sun into the shadow texture, which the main pass
    // samples (PCF) for real cast shadows. Opt-in via ShadowsEnabled().
    Mat4 lightVP; float shadowTexel = 0.0f; bool shadowOn = false;
    marks->Begin("Shadows");
    if (ShadowsEnabled() && p->psoDepth &&
        ComputeDirectionalShadowVP(scene, vp, eye, lightVP, shadowTexel)) {
        int ssize = ShadowMapResolution(); if (ssize < 256) ssize = 256; if (ssize > 4096) ssize = 4096;
        if (p->EnsureShadow(ssize)) {
            p->Barrier(p->shadowTex, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            D3D12_CPU_DESCRIPTOR_HANDLE sdsv = p->dsvHeap->GetCPUDescriptorHandleForHeapStart();
            sdsv.ptr += (size_t)p->dsvInc;   // slot 1
            p->list->OMSetRenderTargets(0, nullptr, FALSE, &sdsv);
            p->list->ClearDepthStencilView(sdsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
            D3D12_VIEWPORT sv{}; sv.Width = (FLOAT)ssize; sv.Height = (FLOAT)ssize; sv.MaxDepth = 1.0f;
            D3D12_RECT ssc{0, 0, ssize, ssize};
            p->list->RSSetViewports(1, &sv); p->list->RSSetScissorRects(1, &ssc);
            p->list->SetGraphicsRootSignature(p->rootSig);
            p->list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            p->list->SetPipelineState(p->psoDepth);
            const D3D12_GPU_VIRTUAL_ADDRESS cbBaseD = S.cbUpload->GetGPUVirtualAddress();
            for (const auto& upo : scene.Objects()) {
                GameObject* go = upo.get();
                if (!go || !go->ActiveInHierarchy() || go->firstPersonOnly || go->HiddenFromCamera(ignore)) continue;
                auto* mr = go->GetComponent<MeshRenderer>();
                if (!mr || mr->wireframe || !mr->enabled || !mr->castShadows) continue;
                if (mr->color.a < 0.999f) continue;     // transparent meshes don't cast
                const Mesh* lodMesh = visibility::Current().ShadowMesh(go, mr);
                if (!lodMesh) continue;
                const Mesh& mesh = *lodMesh;
                const auto& Vv = mesh.vertices; const auto& T = mesh.triangles;
                if (Vv.empty() || T.size() < 3) continue;
                const int nv = (int)Vv.size();
                p->verts.clear(); p->verts.reserve(T.size() * 3);
                for (std::size_t i = 0; i + 2 < T.size(); i += 3) {
                    int a = T[i], b = T[i+1], cc = T[i+2];
                    if (a < 0 || b < 0 || cc < 0 || a >= nv || b >= nv || cc >= nv) continue;
                    const Vec3& pa = Vv[a]; const Vec3& pb = Vv[b]; const Vec3& pc = Vv[cc];
                    p->verts.push_back(pa.x); p->verts.push_back(pa.y); p->verts.push_back(pa.z);
                    p->verts.push_back(pb.x); p->verts.push_back(pb.y); p->verts.push_back(pb.z);
                    p->verts.push_back(pc.x); p->verts.push_back(pc.y); p->verts.push_back(pc.z);
                }
                const int dvc = (int)(p->verts.size() / 3);
                if (dvc == 0) continue;
                const UINT bytes = (UINT)(p->verts.size() * sizeof(float));
                if (!p->VertexSpace(bytes)) { marks.reset(); p->AbortFrame(); return nullptr; }   // grows without waiting
                UINT vbOff = p->vbNext;
                std::memcpy(S.vbPtr + vbOff, p->verts.data(), bytes);
                RenderStatsCollector::Global().Upload(bytes);
                p->vbNext = Align(vbOff + bytes, 16);
                D3D12_VERTEX_BUFFER_VIEW vbv{};
                vbv.BufferLocation = S.vbUpload->GetGPUVirtualAddress() + vbOff;
                vbv.SizeInBytes = bytes; vbv.StrideInBytes = 3 * sizeof(float);
                p->list->IASetVertexBuffers(0, 1, &vbv);
                if (p->cbNext + p->cbStride > S.cbCap) break;
                CB dcb; std::memset(&dcb, 0, sizeof(dcb));
                Mat4 dmvp = lightVP * go->transform->LocalToWorldMatrix();
                std::memcpy(dcb.mvp, dmvp.m, sizeof(dcb.mvp));
                UINT cbOff = p->cbNext;
                std::memcpy(S.cbPtr + cbOff, &dcb, sizeof(dcb)); p->cbNext += p->cbStride;
                p->list->SetGraphicsRootConstantBufferView(0, cbBaseD + cbOff); RenderStatsCollector::Global().UniformSets();
                DrawCounted12(p->list, (UINT)dvc, 0);
            }
            p->Barrier(p->shadowTex, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            shadowOn = true;
        }
    }
    marks->End();
    marks->Begin("Meshes");

    p->Barrier(p->colorTex, (p->msaa > 1) ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE,
               D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = p->rtvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = p->dsvHeap->GetCPUDescriptorHandleForHeapStart();
    p->list->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    const float clear[4] = {clearR, clearG, clearB, clearA};
    p->list->ClearRenderTargetView(rtv, clear, 0, nullptr);
    p->list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    D3D12_VIEWPORT vpd{}; vpd.Width = (FLOAT)w; vpd.Height = (FLOAT)h; vpd.MaxDepth = 1.0f;
    D3D12_RECT sc{0, 0, w, h};
    p->list->RSSetViewports(1, &vpd); p->list->RSSetScissorRects(1, &sc);
    p->list->SetGraphicsRootSignature(p->rootSig);
    ID3D12DescriptorHeap* heaps[] = {p->srvHeap};
    p->list->SetDescriptorHeaps(1, heaps);
    p->list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    // Light packing — identical layout to the D3D11 backend.
    float frameLights[256]; std::memset(frameLights, 0, sizeof(frameLights));
    int frameLightCount = 0;
    {
        const auto& LS = SceneLights::List();
        int n = (int)LS.size(); if (n > 16) n = 16; frameLightCount = n;
        for (int i = 0; i < n; ++i) {
            const LightSample& s = LS[i]; Vec3 d = s.dir.Normalized(); int b = i * 16;
            frameLights[b+0]=d.x; frameLights[b+1]=d.y; frameLights[b+2]=d.z; frameLights[b+3]=(float)s.type;
            frameLights[b+4]=s.pos.x; frameLights[b+5]=s.pos.y; frameLights[b+6]=s.pos.z; frameLights[b+7]=s.range;
            frameLights[b+8]=s.color.x; frameLights[b+9]=s.color.y; frameLights[b+10]=s.color.z; frameLights[b+11]=s.cosOuter;
            frameLights[b+12]=s.cosInner;
        }
    }
    Vec3 amb = SceneLights::AmbientColor();
    if (amb.x + amb.y + amb.z < 1e-4f) amb = Vec3{0.35f, 0.36f, 0.40f};
    Vec3 toLight = (SceneLight::Direction() * -1.0f).Normalized();
    {
        const auto& rs = scene.renderSettings;
        EnvSky().enabled = rs.skybox;
        EffectiveSkyColors(rs, EnvSky().top, EnvSky().horizon, EnvSky().bottom);   // gradient, or the sun's palette
    }
    auto& sky = EnvSky();

    D3D12_GPU_VIRTUAL_ADDRESS cbBase = S.cbUpload->GetGPUVirtualAddress();
    // This frame slot's range of the shader-visible heap (the other slots' ranges may still be read by frames in flight).
    D3D12_GPU_DESCRIPTOR_HANDLE srvGpu0 = p->srvHeap->GetGPUDescriptorHandleForHeapStart();
    D3D12_CPU_DESCRIPTOR_HANDLE srvCpu0 = p->srvHeap->GetCPUDescriptorHandleForHeapStart();
    srvGpu0.ptr += (UINT64)p->slot * p->srvRingCap * p->srvInc;
    srvCpu0.ptr += (SIZE_T)p->slot * p->srvRingCap * p->srvInc;

    const visibility::Frame& vis = visibility::Current();
    int drawnN = 0;
    for (const visibility::Item& it : vis.items) {
        GameObject* go = it.go;
        auto* mr = it.mr;
        const Mesh& mesh = *it.mesh;
        const auto& Vv = mesh.vertices; const auto& T = mesh.triangles;
        if (Vv.empty() || T.size() < 3) continue;
        ++drawnN;
        const bool hasN = mesh.HasNormals();
        const bool hasUV = !mesh.uvs.empty() && mesh.uvs.size() == Vv.size();
        const bool faceCols = mesh.HasFaceColors();
        const int nv = (int)Vv.size();

        // Build the triangle-list vertices (same as the D3D11 backend).
        p->verts.clear(); p->verts.reserve(T.size() * 14);
        // Material slots: triangles are written grouped by slot so each slot can be drawn with its own picture.
        std::vector<std::array<int, 3>> slotRanges;   // {slot, first vertex, vertex count}
        std::vector<int> slotOrder;
        const bool bySlot = mesh.HasSlots();
        if (bySlot) slotOrder = mesh.GroupBySlot().order;
        const std::size_t triCount = T.size() / 3;
        for (std::size_t oi = 0; oi < triCount; ++oi) {
            const std::size_t i = (bySlot ? (std::size_t)slotOrder[oi] : oi) * 3;
            if (bySlot) {
                const int slot = mesh.triSlot[i / 3];
                const int firstVert = (int)(p->verts.size() / 14);
                if (slotRanges.empty() || slotRanges.back()[0] != slot) slotRanges.push_back({slot, firstVert, 0});
            }
            int a = T[i], b = T[i+1], cc = T[i+2];
            if (a < 0 || b < 0 || cc < 0 || a >= nv || b >= nv || cc >= nv) continue;
            Vec3 fn = Vec3::Cross(Vv[b] - Vv[a], Vv[cc] - Vv[a]);
            { float m = fn.Magnitude(); fn = m > 1e-8f ? fn * (1.0f / m) : Vec3{0, 1, 0}; }
            const float ax = std::fabs(fn.x), ay = std::fabs(fn.y), az = std::fabs(fn.z);
            float cr = 1, cg = 1, cb = 1;
            if (faceCols) { const Color& fc = mesh.triColors[i / 3]; cr = fc.r; cg = fc.g; cb = fc.b; }
            const int idx[3] = {a, b, cc};
            float uu[3], vvv[3];
            for (int k = 0; k < 3; ++k) {
                const Vec3& pos = Vv[idx[k]];
                if (hasUV) { uu[k] = mesh.uvs[idx[k]].x; vvv[k] = mesh.uvs[idx[k]].y; }
                else if (ax >= ay && ax >= az) { uu[k] = pos.z + 0.5f; vvv[k] = pos.y + 0.5f; }
                else if (ay >= ax && ay >= az) { uu[k] = pos.x + 0.5f; vvv[k] = pos.z + 0.5f; }
                else                           { uu[k] = pos.x + 0.5f; vvv[k] = pos.y + 0.5f; }
            }
            Vec3 e1 = Vv[b] - Vv[a], e2 = Vv[cc] - Vv[a];
            float du1 = uu[1]-uu[0], dv1 = vvv[1]-vvv[0], du2 = uu[2]-uu[0], dv2 = vvv[2]-vvv[0];
            float det = du1*dv2 - du2*dv1;
            Vec3 tan = std::fabs(det) > 1e-8f ? (e1*dv2 - e2*dv1) * (1.0f/det) : e1;
            { float m = tan.Magnitude(); tan = m > 1e-6f ? tan * (1.0f/m) : Vec3{1,0,0}; }
            for (int k = 0; k < 3; ++k) {
                const Vec3& pos = Vv[idx[k]];
                Vec3 nrm = hasN ? mesh.normals[idx[k]] : fn;
                float* o; (void)o;
                p->verts.push_back(pos.x); p->verts.push_back(pos.y); p->verts.push_back(pos.z);
                p->verts.push_back(nrm.x); p->verts.push_back(nrm.y); p->verts.push_back(nrm.z);
                p->verts.push_back(uu[k]); p->verts.push_back(vvv[k]);
                { float vr = 1, vg = 1, vb = 1; if (mesh.HasVertexColors()) { const Color& vc = mesh.vertexColors[idx[k]]; vr = vc.r; vg = vc.g; vb = vc.b; }
                  p->verts.push_back(cr * vr); p->verts.push_back(cg * vg); p->verts.push_back(cb * vb); }
                p->verts.push_back(tan.x); p->verts.push_back(tan.y); p->verts.push_back(tan.z);
            }
        }
        const int vcount = (int)(p->verts.size() / 14);
        if (vcount == 0) continue;
        for (std::size_t r = 0; r < slotRanges.size(); ++r) slotRanges[r][2] = (r + 1 < slotRanges.size() ? slotRanges[r + 1][1] : vcount) - slotRanges[r][1];
        const UINT bytes = (UINT)(p->verts.size() * sizeof(float));

        // Append the verts into the per-frame upload buffer (grow if needed).
        if (!p->VertexSpace(bytes)) { marks.reset(); p->AbortFrame(); return nullptr; }   // grows without waiting
        UINT vbOff = p->vbNext;
        std::memcpy(S.vbPtr + vbOff, p->verts.data(), bytes);
        RenderStatsCollector::Global().Upload(bytes);
        p->vbNext = Align(vbOff + bytes, 16);
        D3D12_VERTEX_BUFFER_VIEW vbv{};
        vbv.BufferLocation = S.vbUpload->GetGPUVirtualAddress() + vbOff;
        vbv.SizeInBytes = bytes; vbv.StrideInBytes = 14 * sizeof(float);
        p->list->IASetVertexBuffers(0, 1, &vbv);

        // Fill the constant buffer for this draw.
        if (p->cbNext + p->cbStride > S.cbCap) continue;   // cap: skip extra draws
        CB cb; std::memset(&cb, 0, sizeof(cb));
        Mat4 model = it.model;
        Mat4 mvp = vp * model;
        std::memcpy(cb.mvp, mvp.m, sizeof(cb.mvp));
        std::memcpy(cb.model, model.m, sizeof(cb.model));
        bool unlit = mr->unlit || mr->shader == MeshRenderer::Shader::Unlit;
        float tintR = 1, tintG = 1, tintB = 1;
        if (it.lod >= 0) if (auto* lg = go->GetComponent<LODGroup>(); lg) lg->DebugTint(it.lod, tintR, tintG, tintB);
        cb.color[0]=mr->color.r * tintR; cb.color[1]=mr->color.g * tintG; cb.color[2]=mr->color.b * tintB;
        cb.specular = unlit ? 0.0f : mr->specular; cb.shininess = mr->shininess;
        cb.emissive[0]=mr->emissive.r; cb.emissive[1]=mr->emissive.g; cb.emissive[2]=mr->emissive.b;
        cb.lightDir[0]=toLight.x; cb.lightDir[1]=toLight.y; cb.lightDir[2]=toLight.z;
        cb.unlit = unlit ? 1.0f : 0.0f;
        cb.lightColor[0]=0.85f; cb.lightColor[1]=0.85f; cb.lightColor[2]=0.85f;
        ID3D12Resource* dummy = nullptr; (void)dummy;
        std::string baseTex = mr->texture;
        cb.useTex = baseTex.empty() ? 0.0f : 1.0f;
        cb.ambient[0]=amb.x; cb.ambient[1]=amb.y; cb.ambient[2]=amb.z;
        cb.hasNormal = mr->normalMap.empty() ? 0.0f : 1.0f;
        cb.eye[0]=eye.x; cb.eye[1]=eye.y; cb.eye[2]=eye.z;
        cb.normalStrength = mr->normalStrength;
        cb.tiling[0]=baseTex.empty()?1.0f:mr->tiling.x; cb.tiling[1]=baseTex.empty()?1.0f:mr->tiling.y;
        cb.shadowAlpha = -1.0f; cb.alpha = mr->color.a;
        cb.rimColor[0]=mr->rimColor.r; cb.rimColor[1]=mr->rimColor.g; cb.rimColor[2]=mr->rimColor.b;
        cb.shaderMode = mr->shader == MeshRenderer::Shader::Custom ? 0.0f : (float)(int)mr->shader;   // Custom (.okayshader): not on D3D12 yet, drawn as Standard
        cb.toonBands = (float)mr->toonBands;   // was inside the comment above, so Toon and Rim never got their settings on D3D12
        cb.rimStr = mr->rimStrength;
        cb.gradTop[0]=mr->gradientTop.r; cb.gradTop[1]=mr->gradientTop.g; cb.gradTop[2]=mr->gradientTop.b;
        cb.gradBot[0]=mr->gradientBottom.r; cb.gradBot[1]=mr->gradientBottom.g; cb.gradBot[2]=mr->gradientBottom.b;
        cb.pbr[0]= unlit?0.0f:mr->metallic; cb.pbr[1]= unlit?0.0f:mr->reflectivity;
        cb.pbr[2]= mr->specularMap.empty()?0.0f:1.0f; cb.pbr[3]= mr->aoMap.empty()?0.0f:1.0f;
        cb.pbr2[0]=mr->aoStrength; cb.pbr2[1]= sky.enabled?1.0f:0.0f; cb.pbr2[2]=mr->texOffset.x; cb.pbr2[3]=mr->texOffset.y;
        cb.sky[0]=sky.top.x; cb.sky[1]=sky.top.y; cb.sky[2]=sky.top.z;
        cb.sky[4]=sky.horizon.x; cb.sky[5]=sky.horizon.y; cb.sky[6]=sky.horizon.z;
        cb.sky[8]=sky.bottom.x; cb.sky[9]=sky.bottom.y; cb.sky[10]=sky.bottom.z;
        cb.lightCount[0]=(float)frameLightCount;
        cb.lightCount[1]= mr->metallicRoughnessMap.empty()?0.0f:1.0f;
        cb.lightCount[2]= mr->emissiveMap.empty()?0.0f:1.0f;
        std::memcpy(cb.lights, frameLights, sizeof(frameLights));
        {
            const auto& rs = scene.renderSettings;
            const Vec3 fc = EffectiveFogColor(rs);
            cb.fog[0] = FogActive(rs) ? 1.0f : 0.0f; cb.fog[1] = rs.fogStart; cb.fog[2] = rs.fogEnd; cb.fog[3] = (float)rs.fogMode;
            cb.fogCol[0] = fc.x; cb.fogCol[1] = fc.y; cb.fogCol[2] = fc.z; cb.fogCol[3] = rs.fogDensity;
            cb.fog2[0] = rs.fogHeight; cb.fog2[1] = rs.fogFalloff; cb.fog2[2] = 0.0f; cb.fog2[3] = 0.0f;
        }
        std::memcpy(cb.lightVP, lightVP.m, sizeof(cb.lightVP));
        cb.shadowP[0] = shadowOn ? 1.0f : 0.0f; cb.shadowP[1] = shadowTexel;
        cb.shadowP[2] = (float)p->shadowSize; cb.shadowP[3] = 0.0f;

        // Bind this draw's constants and pictures. A slot with its own picture calls this again with that picture.
        auto bindPicture = [&](const std::string& pic) {
        CB pcb = cb;
        pcb.useTex = pic.empty() ? 0.0f : 1.0f;
        pcb.tiling[0] = pic.empty() ? 1.0f : mr->tiling.x; pcb.tiling[1] = pic.empty() ? 1.0f : mr->tiling.y;
        UINT cbOff = p->cbNext;
        std::memcpy(S.cbPtr + cbOff, &pcb, sizeof(pcb));
        p->cbNext += p->cbStride;
        p->list->SetGraphicsRootConstantBufferView(0, cbBase + cbOff); RenderStatsCollector::Global().UniformSets();

        // Bind the 5 SRVs (base, normal, spec, ao, shadow map) into the SRV ring.
        if (p->srvRingNext + 7 > p->srvRingCap) p->srvRingNext = 0;   // wrap (frame-local)
        UINT ringStart = p->srvRingNext; p->srvRingNext += 7;
        D3D12_CPU_DESCRIPTOR_HANDLE src[7] = {
            p->TextureFor(pic),
            mr->normalMap.empty()   ? p->whiteSrv : p->TextureFor(mr->normalMap),
            mr->specularMap.empty() ? p->whiteSrv : p->TextureFor(mr->specularMap),
            mr->aoMap.empty()       ? p->whiteSrv : p->TextureFor(mr->aoMap),
            (shadowOn && p->shadowSrvCpu.ptr) ? p->shadowSrvCpu : p->whiteSrv,
            mr->metallicRoughnessMap.empty() ? p->whiteSrv : p->TextureFor(mr->metallicRoughnessMap),
            mr->emissiveMap.empty() ? p->whiteSrv : p->TextureFor(mr->emissiveMap),
        };
        for (int s = 0; s < 7; ++s) {
            D3D12_CPU_DESCRIPTOR_HANDLE d = srvCpu0; d.ptr += (size_t)(ringStart + s) * p->srvInc;
            p->dev->CopyDescriptorsSimple(1, d, src[s], D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        D3D12_GPU_DESCRIPTOR_HANDLE tableGpu = srvGpu0; tableGpu.ptr += (UINT64)ringStart * p->srvInc;
        p->list->SetGraphicsRootDescriptorTable(1, tableGpu);
        };
        bindPicture(baseTex);

        p->list->SetPipelineState(mr->color.a < 0.999f ? p->psoBlend : p->psoOpaque);
        bool slotDraw = false;
        if (!slotRanges.empty()) for (const std::string& st : mr->slotTextures) if (!st.empty()) slotDraw = true;
        if (slotDraw) {
            // One draw per slot range, each with its own picture (the object's own picture where the slot has none).
            // Each extra picture takes another constant buffer slot; when the ring is full the rest use the base picture.
            std::string bound = baseTex;
            for (const auto& rg : slotRanges) {
                if (rg[2] <= 0) continue;
                std::string want = baseTex;
                if (rg[0] >= 0 && rg[0] < (int)mr->slotTextures.size() && !mr->slotTextures[rg[0]].empty() &&
                    p->cbNext + p->cbStride <= S.cbCap) want = mr->slotTextures[rg[0]];
                if (want != bound) { bindPicture(want); bound = want; }
                DrawCounted12(p->list, (UINT)rg[2], (UINT)rg[1]);
            }
            if (bound != baseTex && p->cbNext + p->cbStride <= S.cbCap) bindPicture(baseTex);   // the shadow pass below expects it
        } else
        DrawCounted12(p->list, (UINT)vcount, 0);

        // Ground contact shadow: re-draw the SAME geometry flattened onto the ground
        // plane as flat translucent black (the shader returns that when shadowAlpha>=0).
        // Only a fallback for when the shadow map is off (see GLRenderer).
        const LightSample* sunL = SceneLights::Sun();
        const bool planar = !shadowOn && (!sunL || (sunL->castShadows && sunL->shadowStrength > 0.0f));
        if (planar && !go->firstPersonOnly && mr->groundShadow && mr->castShadows && mr->groundShadowStrength > 0.001f &&
            p->cbNext + p->cbStride <= S.cbCap) {
            CB scb = cb;
            Mat4 sModel = Mat4::PlanarShadow(mr->groundShadowY + 0.01f, SceneLight::Direction()) * model;
            Mat4 sMvp = vp * sModel;
            std::memcpy(scb.mvp, sMvp.m, sizeof(scb.mvp));
            scb.shadowAlpha = mr->groundShadowStrength > 1.0f ? 1.0f : mr->groundShadowStrength;
            UINT soff = p->cbNext;
            std::memcpy(S.cbPtr + soff, &scb, sizeof(scb)); p->cbNext += p->cbStride;
            p->list->SetGraphicsRootConstantBufferView(0, cbBase + soff); RenderStatsCollector::Global().UniformSets();
            p->list->SetPipelineState(p->psoBlend);
            DrawCounted12(p->list, (UINT)vcount, 0);
        }
    }

    marks->End();
    marks->Begin("Readback");
    // Resolve MSAA (if on) into the single-sample target, then copy to this frame's read-back buffer. Without MSAA the
    // multisample-free colour target is copied directly.
    ID3D12Resource* copySrc = p->colorTex;
    if (p->msaa > 1 && p->resolveTex) {
        p->Barrier(p->colorTex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
        p->Barrier(p->resolveTex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST);
        p->list->ResolveSubresource(p->resolveTex, 0, p->colorTex, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
        p->Barrier(p->resolveTex, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
        copySrc = p->resolveTex;
    } else {
        p->Barrier(p->colorTex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
    // The read-back ring of this stream (SetReadbackStream; -1 is the synchronous one).
    Impl::Readback& rb = p->readbacks[p->stream];
    const auto now = std::chrono::steady_clock::now();
    const bool fresh = p->stream >= 0 && rb.w == w && rb.h == h && now - rb.last < std::chrono::milliseconds(250);
    rb.last = now;
    if (!p->EnsureReadback(rb, w, h)) { marks.reset(); p->AbortFrame(); return nullptr; }
    const int cur = rb.next;
    rb.next = (rb.next + 1) % Impl::kFrames;
    D3D12_TEXTURE_COPY_LOCATION dst{}; dst.pResource = rb.buf[cur];
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dst.PlacedFootprint.Footprint.Width = (UINT)w; dst.PlacedFootprint.Footprint.Height = (UINT)h;
    dst.PlacedFootprint.Footprint.Depth = 1; dst.PlacedFootprint.Footprint.RowPitch = p->readbackPitch;
    D3D12_TEXTURE_COPY_LOCATION srcL{}; srcL.pResource = copySrc;
    srcL.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; srcL.SubresourceIndex = 0;
    p->list->CopyTextureRegion(&dst, 0, 0, 0, &srcL, nullptr);
    RenderStatsCollector::Global().Readback((std::uint64_t)w * (std::uint64_t)h * 4u);
    LastCullCounters().drawn = drawnN;
    marks.reset();   // the frame's last timer stamp and its resolve, on this list
    p->SendFrame();
    rb.fence[cur] = p->fenceValue; rb.filled[cur] = true;

    // Which frame to hand back. A stream: the newest frame the GPU has finished, without waiting; if none is finished
    // yet, the newest older frame (a wait for that frame, not for the one just sent). The synchronous read-back, the
    // first frame of a stream, a resize or a stream idle for a moment: this frame, the one wait a read-back needs.
    int pick = cur;
    if (fresh) {
        const UINT64 done = p->fence->GetCompletedValue();
        int finished = -1, older = -1;
        for (int i = 0; i < Impl::kFrames; ++i) {
            if (i == cur || !rb.filled[i]) continue;
            if (rb.fence[i] <= done && (finished < 0 || rb.fence[i] > rb.fence[finished])) finished = i;
            if (older < 0 || rb.fence[i] > rb.fence[older]) older = i;
        }
        if (finished >= 0) pick = finished;
        else if (older >= 0) { p->WaitFence(rb.fence[older], false); pick = older; }
    }
    if (pick == cur) p->WaitFence(rb.fence[cur], true);

    // Map the read-back buffer and unpack rows (stripping the 256-aligned padding).
    p->pixels.assign((std::size_t)w * h, 0u);
    UINT8* mapped = nullptr; D3D12_RANGE rr{0, (SIZE_T)p->readbackPitch * h};
    if (SUCCEEDED(rb.buf[pick]->Map(0, &rr, (void**)&mapped)) && mapped) {
        for (int y = 0; y < h; ++y)
            std::memcpy(&p->pixels[(std::size_t)y * w], mapped + (size_t)y * p->readbackPitch, (size_t)w * 4);
        D3D12_RANGE wr{0, 0}; rb.buf[pick]->Unmap(0, &wr);
    }
    return p->pixels.data();
}

void D3D12Renderer::Destroy() {
    if (!m_impl) return;
    Impl* p = m_impl;
    p->AbortFrame();
    if (p->queue && p->fence) p->WaitIdle();   // everything sent is finished: nothing below is in use
    if (p->hwTimer && ActiveGpuTimer() == p->hwTimer.get()) SetActiveGpuTimer(nullptr);
    p->hwTimer.reset();
    for (auto& kv : p->texCache) {
        Release(kv.second.res);
        if (kv.second.gpuBytes) MemoryTracker::Global().Remove(D3D12GpuTextureCategory(), std::int64_t(kv.second.gpuBytes), 1);
    }
    p->texCache.clear();
    p->freeSlots.clear();
    for (Impl::Slot& sl : p->slots) {
        if (sl.cbUpload) { D3D12_RANGE wr{0, 0}; sl.cbUpload->Unmap(0, &wr); }
        if (sl.vbUpload) { D3D12_RANGE wr{0, 0}; sl.vbUpload->Unmap(0, &wr); }
        Release(sl.vbUpload); Release(sl.cbUpload); Release(sl.alloc);
    }
    Release(p->shadowTex);
    Release(p->colorTex); Release(p->depthTex); Release(p->resolveTex);
    for (auto& kv : p->readbacks) for (ID3D12Resource*& b : kv.second.buf) Release(b);
    p->readbacks.clear();
    for (Impl::Grave& g : p->grave) g.obj->Release();
    p->grave.clear();
    Release(p->srvHeap); Release(p->srvStage); Release(p->rtvHeap); Release(p->dsvHeap);
    Release(p->psoOpaque); Release(p->psoBlend); Release(p->psoDepth); Release(p->rootSig);
    Release(p->list); Release(p->fence); Release(p->queue); Release(p->dev);
    if (p->fenceEvent) { CloseHandle(p->fenceEvent); p->fenceEvent = nullptr; }
    delete p; m_impl = nullptr;
}

void D3D12Renderer::SetReadbackStream(int id) { if (m_impl) m_impl->stream = id < 0 ? -1 : id; }

GpuTimer* D3D12Renderer::HardwareTimer() {
    if (!Available()) return nullptr;
    Impl* p = m_impl;
    if (!p->hwTimer) p->hwTimer.reset(new D3D12GpuTimer(p->dev, p->queue, p->fence, &p->list, &p->recording, &p->frameFence));
    return p->hwTimer.get();
}

std::uint64_t D3D12Renderer::CpuWaits() const { return m_impl ? m_impl->cpuWaits : 0; }
std::uint64_t D3D12Renderer::FullGpuWaits() const { return m_impl ? m_impl->fullWaits : 0; }

D3D12Renderer::~D3D12Renderer() { Destroy(); }

} // namespace okay

#endif // _WIN32
