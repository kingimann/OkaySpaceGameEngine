// rhi::PixelBlit on the Software device: a picture in memory (top row first) drawn over a render target comes out the
// right way up, stretched, and its shader passes the HLSL and MSL rules (those backends are not run here).
#include "test_framework.hpp"
#include "okay/Render/RHI/PixelBlit.hpp"

#include <cstdint>
#include <vector>

using namespace okay::rhi;

int main() {
    std::unique_ptr<Device> dev = CreateSoftwareDevice();
    CHECK(dev != nullptr);
    PixelBlit blit;
    CHECK(blit.Init(*dev) && blit.Ready());
    TextureDesc td; td.width = 4; td.height = 4; td.renderTarget = true;
    TextureHandle target = dev->CreateTexture(td);
    CHECK((bool)target);
    // 2 x 2 picture, top row red, bottom row blue (memory order: top row first).
    const std::uint8_t pic[16] = {255, 0, 0, 255, 255, 0, 0, 255, 0, 0, 255, 255, 0, 0, 255, 255};
    CHECK(blit.Draw(target, pic, 2, 2));
    std::vector<std::uint8_t> px;
    CHECK(dev->ReadTexture(target, px) && px.size() == 64);
    // RHI read-back: row 0 first, and row 0 is the BOTTOM (window y up). So row 0 is blue and row 3 red.
    CHECK(px[0] == 0 && px[2] == 255);
    CHECK(px[3 * 16 + 0] == 255 && px[3 * 16 + 2] == 0);
    // A new size makes a new texture; the same size updates it.
    const std::uint8_t one[4] = {0, 255, 0, 255};
    CHECK(blit.Draw(target, one, 1, 1));
    CHECK(dev->ReadTexture(target, px) && px[1] == 255 && px[63 - 2] == 255);
    CHECK(blit.Draw(target, one, 1, 1));
    CHECK(!blit.Draw(target, nullptr, 1, 1) && !blit.Draw(target, one, 0, 1) && !blit.Draw(TextureHandle{}, one, 1, 1));
    const ShaderDesc d = PixelBlitShaderDesc();
    CHECK(ValidateShaderDesc(d).empty() && ValidateHlslDesc(d).empty());
    const std::string m = ValidateMslDesc(d);
    if (!m.empty()) std::cerr << "    " << m << "\n";
    CHECK(m.empty());
    blit.Shutdown();
    dev->Destroy(target);
    CHECK(dev->LiveResources() == 0);
    TEST_MAIN_RESULT();
}
