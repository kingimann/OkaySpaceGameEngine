// The Metal RHI backend's Apple-free decisions (engine/src/Render/RHI/MetalTables.hpp), on Linux: state mapping,
// viewport, uniform ring placement, pipeline keys and texture upload / read-back bytes. MetalDevice.mm itself is written,
// not compiled (no Mac here).
#include "test_framework.hpp"
#include "../engine/src/Render/RHI/MetalTables.hpp"
#include "okay/Render/RHI/MetalDevice.hpp"

#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

using namespace okay::rhi;
using namespace okay::rhi::metal;

int main() {
    // Formats
    CHECK(ToPixelFormat(Format::RGBA8) == PixelFormat::RGBA8Unorm && ToPixelFormat(Format::RGBA16F) == PixelFormat::RGBA16Float);
    CHECK(ToPixelFormat(Format::RGBA32F) == PixelFormat::RGBA32Float && ToPixelFormat(Format::Depth) == PixelFormat::Depth32Float);
    CHECK(GpuBytesPerPixel(Format::RGBA8) == 4 && GpuBytesPerPixel(Format::RGBA16F) == 8 && GpuBytesPerPixel(Format::RGBA32F) == 16 && GpuBytesPerPixel(Format::Depth) == 4);
    CHECK(ToVertexFormat(VertexFormat::Float1) == VertexFormatM::Float && ToVertexFormat(VertexFormat::Float3) == VertexFormatM::Float3);
    CHECK(ToVertexFormat(VertexFormat::UNorm8x4) == VertexFormatM::UChar4Normalized);
    // Blend factors: every RHI factor maps, and to distinct Metal ones
    {
        std::unordered_set<int> seen;
        for (int i = 0; i <= (int)BlendFactor::OneMinusDstAlpha; ++i) seen.insert((int)ToBlendFactor((BlendFactor)i));
        CHECK(seen.size() == 10);
        CHECK(ToBlendFactor(BlendFactor::SrcAlpha) == BlendFactorM::SourceAlpha && ToBlendFactor(BlendFactor::OneMinusDstColor) == BlendFactorM::OneMinusDestinationColor);
    }
    // Compare: the same order, by name
    CHECK(ToCompare(CompareOp::Never) == CompareM::Never && ToCompare(CompareOp::LessEqual) == CompareM::LessEqual);
    CHECK(ToCompare(CompareOp::GreaterEqual) == CompareM::GreaterEqual && ToCompare(CompareOp::Always) == CompareM::Always);
    CHECK(ToCompare(CompareOp::NotEqual) == CompareM::NotEqual && ToCompare(CompareOp::Greater) == CompareM::Greater);
    CHECK(ToCull(CullMode::Back) == CullM::Back && ToCull(CullMode::None) == CullM::None && ToCull(CullMode::Front) == CullM::Front);
    CHECK(kFrontFaceClockwise);
    CHECK(ToLoad(LoadOp::Clear) == LoadM::Clear && ToLoad(LoadOp::DontCare) == LoadM::DontCare && ToLoad(LoadOp::Load) == LoadM::Load);
    CHECK(ToFilter(Filter::Nearest) == FilterM::Nearest && ToAddress(Wrap::Repeat) == AddressM::Repeat && ToAddress(Wrap::Clamp) == AddressM::ClampToEdge);
    CHECK(ToIndex(IndexType::U16) == IndexM::UInt16 && IndexBytes(IndexType::U32) == 4 && IndexBytes(IndexType::U16) == 2);
    // Viewport carries over (rhiClip flips y)
    {
        ViewportM v = ToViewport(10, 20, 300, 200);
        CHECK(v.originX == 10 && v.originY == 20 && v.width == 300 && v.height == 200 && v.znear == 0 && v.zfar == 1);
    }
    // rhiClip in the prelude: y flipped, z remapped from -w..w to 0..w
    CHECK(std::string(kMslPrelude).find("float4(p.x, -p.y, (p.z + p.w) * 0.5, p.w)") != std::string::npos);
    CHECK(CheckMslText(kMslPrelude).empty());
    // The swap chain's present pass (MetalDevice.mm compiles it): structurally fine and samples v = p.y (no flip in it:
    // Metal's NDC y = +1 is the top row, where the RHI picture's last row belongs).
    {
        const std::string e = CheckMslText(std::string("#include <metal_stdlib>\nusing namespace metal;\n") + kPresentMsl);
        if (!e.empty()) std::cerr << "    kPresentMsl: " << e << "\n";
        CHECK(e.empty());
        CHECK(std::string(kPresentMsl).find("o.uv = p;") != std::string::npos);
    }

    // Uniform ring
    {
        UniformRing r(1000);
        CHECK(r.Capacity() == 1024);
        r.Begin(4);
        CHECK(r.Slot() == 1);
        CHECK(r.Place(160) == 0 && r.Place(16) == 256 && r.Place(16) == 512 && r.Used() == 528);
        CHECK(r.Place(600) == UINT32_MAX && r.WantedCapacity() >= 768 + 600);
        CHECK(r.Place(16) == 768);   // a refused block does not use space
        r.Grow();
        CHECK(r.Capacity() >= 1368 && r.WantedCapacity() == 0);
        r.Begin(5);
        CHECK(r.Slot() == 2 && r.Used() == 0 && r.Place(4) == 0);
        r.Begin(6);
        CHECK(r.Slot() == 0);
        CHECK(r.Place(0xFFFFFFF0u) == UINT32_MAX);   // no overflow on a huge request
        CHECK(AlignUp(0, 256) == 0 && AlignUp(1, 256) == 256 && AlignUp(256, 256) == 256);
    }
    // Pipeline keys
    {
        PipelineKey a; a.pipeline = 3; a.color = PixelFormat::BGRA8Unorm;
        PipelineKey b = a; b.hasDepth = true;
        PipelineKey c = a; c.color = PixelFormat::RGBA16Float;
        PipelineKey d = a;
        CHECK(a == d && !(a == b) && !(a == c));
        CHECK(HashKey(a) == HashKey(d) && HashKey(a) != HashKey(b) && HashKey(a) != HashKey(c));
        std::unordered_map<PipelineKey, int, PipelineKeyHash> cache;
        cache[a] = 1; cache[b] = 2; cache[c] = 3; cache[d] = 4;
        CHECK(cache.size() == 3 && cache[a] == 4);
        std::unordered_set<std::uint64_t> hs;
        for (std::uint32_t p = 1; p <= 1000; ++p) { PipelineKey k; k.pipeline = p; hs.insert(HashKey(k)); }
        CHECK(hs.size() == 1000);
        DepthState x; x.test = true; x.write = true; x.compare = CompareOp::Less;
        DepthState y = x; y.write = false;
        CHECK(DepthKey(x) != DepthKey(y) && DepthKey(DepthState()) == ((std::uint32_t)CompareOp::LessEqual << 2));
    }
    // Upload and read-back bytes
    {
        const float px[8] = {0.0f, 0.5f, 1.0f, -2.0f, 65504.0f, 1e-5f, 0.25f, 3.0f};
        std::vector<std::uint8_t> up = UploadBytes(Format::RGBA16F, px, 2, 1);
        CHECK(up.size() == 16);
        std::vector<std::uint8_t> back = ReadbackBytes(PixelFormat::RGBA16Float, up.data(), 2, 1);
        CHECK(back.size() == 32);
        float f[8]; std::memcpy(f, back.data(), 32);
        CHECK(f[0] == 0.0f && f[1] == 0.5f && f[2] == 1.0f && f[3] == -2.0f && f[4] == 65504.0f && f[6] == 0.25f && f[7] == 3.0f);
        CHECK(std::fabs(f[5] - 1e-5f) < 1e-7f);
        const std::uint8_t rgba[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        CHECK(UploadBytes(Format::RGBA8, rgba, 2, 1) == std::vector<std::uint8_t>(rgba, rgba + 8));
        const std::uint8_t bgra[4] = {30, 20, 10, 255};
        CHECK(ReadbackBytes(PixelFormat::BGRA8Unorm, bgra, 1, 1) == (std::vector<std::uint8_t>{10, 20, 30, 255}));
        CHECK(UploadBytes(Format::RGBA8, nullptr, 4, 4).size() == 64 && UploadBytes(Format::RGBA8, rgba, -1, 4).empty());
        const float big[4] = {1, 2, 3, 4};
        CHECK(UploadBytes(Format::RGBA32F, big, 1, 1).size() == 16);
    }
    TEST_MAIN_RESULT();
}
