// Run headless: the device simulator's pictures (editor/DeviceFrameDraw.cpp, our own generic bezels) drawn with OkayUI through the
// editor's Dear-ImGui-named API into the software backend, the way the editor's Simulator window draws them. Five devices in different
// turns and looks (a pill camera, a notch in landscape, a punch hole in the dark theme with LTE and charging, a home-button phone, a
// three-button Android) and the app screens (home, lock, call) with the volume pop-up. Checks a few pixels by reason and a golden image
// (okayui/tests/golden/port_devframe.png; OKAYUI_UPDATE_GOLDEN=1 writes it again).
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "DeviceFrameDraw.hpp"

#include <string>

using namespace okayuitest;
namespace UI = OkayUI;
namespace dm = okay::devemu;
namespace df = oked::devframe;

static void Golden(const char* name, const Bitmap& b) {
    std::string why; const bool ok = MatchesGolden(name, b, &why);
    if (!ok) std::cerr << "  golden " << name << ": " << why << "\n";
    CHECK(ok);
}

int main() {
    RUN_SUITE("port probe: device simulator pictures run headless");
    Reset();
    constexpr int W = 1000, H = 560;
    Sim s(W, H);
    struct Cell { const char* id; dm::Orientation o; dm::Box box; df::Look look; dm::AppState app; };
    df::Look light; light.battery = 76; light.network = dm::Network::Wifi; light.location = true;
    df::Look dark = light; dark.dark = true; dark.charging = true; dark.network = dm::Network::Lte; dark.battery = 15;
    df::Look slow = light; slow.network = dm::Network::Slow3G; slow.safeArea = false;
    df::Look off = light; off.network = dm::Network::Offline;
    const Cell cells[] = {
        {"iphone-16-pro", dm::Orientation::Portrait, {10, 10, 190, 360}, light, dm::AppState::Running},
        {"iphone-13", dm::Orientation::LandscapeLeft, {200, 10, 330, 200}, light, dm::AppState::Running},
        {"pixel-8", dm::Orientation::Portrait, {530, 10, 160, 360}, dark, dm::AppState::Running},
        {"iphone-se", dm::Orientation::Portrait, {690, 10, 140, 360}, slow, dm::AppState::Running},
        {"galaxy-a15", dm::Orientation::Portrait, {830, 10, 160, 360}, off, dm::AppState::Running},
        {"iphone-15", dm::Orientation::Portrait, {200, 210, 110, 340}, light, dm::AppState::Background},
        {"pixel-9", dm::Orientation::Portrait, {310, 210, 110, 340}, light, dm::AppState::Locked},
        {"galaxy-s24", dm::Orientation::Portrait, {420, 210, 110, 340}, light, dm::AppState::InCall},
    };
    dm::Placement placed[8];
    auto ui = [&] {
        UI::SetNextWindowPos({0, 0}, UI::Cond_Always);
        UI::SetNextWindowSize({(float)W, (float)H}, UI::Cond_Always);
        ImGui::Begin("##devframe", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(ImVec2(0, 0), ImVec2((float)W, (float)H), IM_COL32(8, 8, 10, 255));
        for (int i = 0; i < 8; ++i) {
            const Cell& c = cells[i];
            const dm::DeviceSpec* d = dm::FindDevice(c.id);
            if (!d) continue;
            int w = 0, h = 0;
            dm::ScreenPixels(*d, c.o, w, h);
            const dm::Placement p = dm::PlaceScreen(c.box, w, h, dm::Zoom::Fit, 100, 1.0f, {}, dm::FrameRoom(c.box));
            placed[i] = p;
            df::DrawBody(dl, *d, c.o, p);
            // the "game": a plain gradient, so the overlay's parts stand out
            dl->AddRectFilledMultiColor(ImVec2(p.screen.x, p.screen.y), ImVec2(p.screen.Right(), p.screen.Bottom()),
                                        IM_COL32(40, 90, 160, 255), IM_COL32(40, 90, 160, 255), IM_COL32(20, 140, 110, 255), IM_COL32(20, 140, 110, 255));
            df::DrawOverlay(dl, *d, c.o, p, c.look);
            df::DrawAppScreen(dl, *d, p, c.app, c.look);
            if (i == 5) df::DrawVolumePopup(dl, p, 10, dm::Lifecycle::kVolumeSteps, 1.0f);
        }
        ImGui::End();
    };
    for (int i = 0; i < 3; ++i) s.Frame(ui);
    const UI::DrawData dd = UI::GetDrawData();
    CHECK(dd.vertexCount > 2000 && dd.dropped == 0);
    const Bitmap pic = s.Draw(8, 8, 10);
    // Something was drawn in every cell.
    for (const Cell& c : cells) CHECK(CountNot(pic, (int)c.box.x, (int)c.box.y, (int)c.box.Right(), (int)c.box.Bottom(), Rgba(8, 8, 10)) > 2000);
    {   // the iPhone: its screen's middle is the game, the pill camera is black, the bezel is the body's colour
        const dm::Placement& p = placed[0];
        const unsigned mid = PixelAt(pic, (int)(p.screen.x + p.screen.w * 0.5f), (int)(p.screen.y + p.screen.h * 0.5f));
        CHECK(mid != Rgba(8, 8, 10) && mid != Rgba(0, 0, 0));
        const dm::CutoutShape cut = dm::CutoutPx(*dm::FindDevice("iphone-16-pro"), dm::Orientation::Portrait);
        const dm::Pt cc = dm::DeviceToView(p, dm::Pt{cut.box.x + cut.box.w * 0.5f, cut.box.y + cut.box.h * 0.5f});
        CHECK(PixelAt(pic, (int)cc.x, (int)cc.y) == Rgba(0, 0, 0));
        const unsigned bezel = PixelAt(pic, (int)(p.screen.x - 3), (int)(p.screen.y + p.screen.h * 0.5f));
        CHECK(bezel == Rgba(52, 52, 56));
    }
    {   // the locked phone's screen is black in its middle
        const dm::Placement& p = placed[6];
        CHECK(PixelAt(pic, (int)(p.screen.x + p.screen.w * 0.5f), (int)(p.screen.y + p.screen.h * 0.6f)) == Rgba(0, 0, 0));
    }
    {   // the call screen's Accept button is green, Decline red
        ImVec2 dec, acc; float r = 0.0f;
        df::CallButtons(placed[7], dec, acc, r);
        const unsigned a = PixelAt(pic, (int)acc.x, (int)(acc.y - r * 0.7f)), dcol = PixelAt(pic, (int)dec.x, (int)(dec.y - r * 0.7f));
        CHECK(a == Rgba(60, 200, 90));
        CHECK(dcol == Rgba(230, 60, 55));
    }
    Golden("port_devframe", pic);
    TEST_MAIN_RESULT();
}
