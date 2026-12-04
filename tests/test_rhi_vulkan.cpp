// The RHI's Vulkan backend (engine/src/Render/RHI/VulkanDevice.cpp). Two parts:
//   * always (every machine): the memory sub-allocator's bookkeeping (rhi::RangeAllocator, VulkanMemory.hpp): first fit at
//     the alignment asked, the gap before an aligned range stays usable, freed neighbours join, a full block refuses, a block
//     whose ranges are all freed is one free range again
//   * where a Vulkan driver is installed: the shared device checks (tests/rhi_device_checks.hpp, as rhi_d3d11 / rhi_d3d12):
//     upload and read-back, the RHI test scene, instancing, particles and the post chain against the Software device with
//     rhi_gl's tolerances; then the explicit-device checks shared with rhi_d3d12 (pipeline cache, barriers, the frame ring
//     with no per-frame full wait, a long-lived dynamic buffer); and the sub-allocator in use (many buffers, few blocks)
// Without a driver (no loader, or a loader with no installable client driver, as on this project's Linux machine) the second
// part SKIPS: exit code 77 and a "SKIP: no Vulkan" line naming the reason.
//   OKAY_SHOT_DIR=<folder>   save rhi_vulkan*.png there (to look at; never committed)
#include "test_framework.hpp"
#include "rhi_device_checks.hpp"
#include "okay/Render/RHI/VulkanMemory.hpp"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

using namespace okay;

namespace {

void RangeAllocatorChecks() {
    rhi::RangeAllocator r(1024);
    std::uint64_t a = 0, b = 0, c = 0, d = 0;
    CHECK(r.Alloc(100, 1, a) && a == 0);
    CHECK(r.Alloc(100, 256, b) && b == 256);          // aligned: bytes 100..255 stay free
    CHECK(r.Alloc(100, 4, c) && c == 100);            // first fit finds the gap before b
    CHECK(r.Used() == 300 && r.FreeRanges() == 2);    // 200..255 and 356..1023
    CHECK(!r.Alloc(800, 1, d));                       // larger than any free range
    CHECK(r.Alloc(668, 1, d) && d == 356);            // exactly the last range
    CHECK(r.FreeRanges() == 1);                       // only 200..255 left
    r.Free(c, 100);                                   // 100..255 joined
    CHECK(r.FreeRanges() == 1);
    r.Free(a, 100);                                   // 0..255
    CHECK(r.FreeRanges() == 1);
    r.Free(d, 668);
    CHECK(r.FreeRanges() == 2);                       // 0..255 and 356..1023
    r.Free(b, 100);                                   // everything joined again
    CHECK(r.Empty() && r.Used() == 0 && r.FreeRanges() == 1);
    std::uint64_t e = 0;
    CHECK(r.Alloc(1024, 1024, e) && e == 0 && !r.Alloc(1, 1, e));
    // Many small ranges, freed in another order, give the block back whole.
    rhi::RangeAllocator m(1 << 20);
    std::vector<std::uint64_t> at;
    for (int i = 0; i < 500; ++i) { std::uint64_t o = 0; CHECK(m.Alloc(1000 + (std::uint64_t)(i % 7) * 64, 256, o)); CHECK(o % 256 == 0); at.push_back(o); }
    for (int i = 0; i < 500; i += 2) m.Free(at[(std::size_t)i], 1000 + (std::uint64_t)(i % 7) * 64);
    for (int i = 1; i < 500; i += 2) m.Free(at[(std::size_t)i], 1000 + (std::uint64_t)(i % 7) * 64);
    CHECK(m.Empty());
    std::printf("  sub-allocator bookkeeping: checked\n");
}

} // namespace

int main() {
    RUN_SUITE("rhi_vulkan");
    RangeAllocatorChecks();

    std::string why;
    auto dev = rhi::CreateVulkanDevice(&why);
    if (!dev) {
        std::printf("SKIP: %s\n", why.empty() ? "no Vulkan" : why.c_str());
        std::cout << ::okaytest::g_checks << " checks, " << ::okaytest::g_failures << " failures\n";
        return ::okaytest::g_failures ? 1 : 77;
    }
    const rhi::Caps& caps = dev->GetCaps();
    std::printf("  device: %s, %s, vendor %s, frames in flight %d\n", caps.deviceName.c_str(), caps.version.c_str(), caps.vendor.c_str(),
                caps.framesInFlight);
    CHECK(caps.backend == rhi::Backend::Vulkan && caps.needsBarriers && caps.instancing && caps.framesInFlight == 3);
    CHECK(caps.maxTextureSize >= 4096);
    const char* shots = std::getenv("OKAY_SHOT_DIR");

    rhitest::RunDeviceChecks(*dev, "Vulkan", "rhi_vulkan", shots, &rhitest::SettleFrames);
    rhitest::RunExplicitDeviceChecks(*dev, "rhi_vulkan", shots, &rhi::VulkanPipelineCount);

    // ---- The sub-allocator in use: 300 small buffers share a few blocks of device memory ----
    {
        const std::size_t before = rhi::VulkanMemoryBlocks(*dev);
        std::vector<rhi::BufferHandle> bufs;
        std::vector<float> data(256, 1.0f);
        for (int i = 0; i < 300; ++i) {
            rhi::BufferDesc bd; bd.size = data.size() * sizeof(float); bd.initialData = data.data();
            bufs.push_back(dev->CreateBuffer(bd));
            CHECK(bufs.back());
        }
        const std::size_t during = rhi::VulkanMemoryBlocks(*dev);
        std::printf("  memory blocks: %zu before, %zu with 300 more buffers\n", before, during);
        CHECK(during <= before + 1);   // 300 KB fits in one 32 MB block
        for (rhi::BufferHandle b : bufs) dev->Destroy(b);
        rhitest::SettleFrames(*dev);
        CHECK(dev->LiveResources() == 0);
    }

    // ---- A shader without SPIR-V is refused with a reason (the Vulkan device runs only SPIR-V) ----
    {
        rhi::ShaderDesc d = rhitest::ColorShader();
        d.spirvVertex.clear();
        CHECK(!dev->CreateShader(d));
        CHECK(dev->LastError().find("SPIR-V") != std::string::npos);
    }

    dev.reset();
    TEST_MAIN_RESULT();
}
