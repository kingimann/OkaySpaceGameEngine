// The Controllers page (shared/ControllersPageUI.hpp: launcher Settings > Controllers, editor Project Settings > Input >
// Controllers) drawn headless with OkayUI over the device model and fake pads (OkayInput stage 2):
//  - it draws with no controller (the empty text) and with two;
//  - a controller's held buttons become gamepad navigation (HeldFromPads), and the page can be worked with it: down picks
//    the first row, down again the second, accept chooses it, down reaches the "Navigate menus with a controller" switch
//    and accept flips it (DrawControllersPage reports the change);
//  - the toast text of a connect comes out of NextToast, the active-device switch does not.
// Expected results worked out by hand from the page's own code; our own test.
#include "test_framework.hpp"
#include "IdentityFakePad.hpp"
#include "OkayUITestKit.hpp"
#include "imgui.h"
#include "ControllersPageUI.hpp"
#include <memory>

using namespace okayuitest;
namespace pf = okay::platform;

namespace {

using FakePad = okaytest::IdentityPad;

} // namespace

int main() {
    RUN_SUITE("controllers_page_ui");
    Reset();
    okay::DeviceRegistry::Reset();
    okay::PadProfiles::Reset();
    okaycontrollers::PageState st;
    bool nav = false, changed = false;
    auto ui = [&] {
        changed = false;
        if (OkayUI::Begin("Main", 0, 0, 800, 700)) changed = okaycontrollers::DrawControllersPage(st, &nav, "Off by default in the editor.");
        OkayUI::End();
    };
    Sim sim(800, 700);
    sim.Frames(2, ui);   // no controller: draws the empty text
    CHECK(okay::BuildControllerPage(0).rows.empty());

    okay::PadSet set;
    FakePad* ds = nullptr;
    { auto p = std::make_unique<FakePad>(); p->who.instance = 1; p->who.vendor = 0x054C; p->who.product = 0x0CE6; p->who.label = "DualSense Wireless Controller"; ds = p.get(); set.Attach(std::move(p)); }
    { auto p = std::make_unique<FakePad>(); p->who.instance = 2; p->who.vendor = 0x045E; p->who.product = 0x0B12; p->who.label = "Xbox Wireless Controller"; set.Attach(std::move(p)); }
    std::string toast;
    CHECK(okaycontrollers::NextToast(toast) && toast == "DualSense Wireless Controller connected");
    CHECK(okaycontrollers::NextToast(toast) && toast == "Xbox Series X|S Controller connected");
    CHECK(!okaycontrollers::NextToast(toast));

    OkayUI::SetGamepadNavEnabled(true);
    OkayUI::GamepadNavRepeat rep;
    double t = 1.0;
    // One frame: the host reads the pads, turns them into presses, then draws.
    auto frame = [&] {
        set.Watch();
        OkayUI::SubmitGamepadNav(rep.Step(okaycontrollers::HeldFromPads(), t));
        t += 1.0;   // far apart: no repeats
        sim.Frame(ui);
    };
    auto tap = [&](pf::GamepadButton b) { ds->held[(int)b] = true; frame(); ds->held[(int)b] = false; frame(); };
    frame(); frame();
    std::string none;
    while (okaycontrollers::NextToast(none)) {}
    const okay::ControllerPageModel m0 = okay::BuildControllerPage(st.selectedId);
    CHECK(m0.rows.size() == 2);

    tap(pf::GamepadButton::DpadDown);   // the first row
    CHECK(OkayUI::GamepadNavFocusId() != 0);
    const int firstRow = OkayUI::GamepadNavFocusId();
    tap(pf::GamepadButton::DpadDown);   // the second row
    CHECK(OkayUI::GamepadNavFocusId() != 0 && OkayUI::GamepadNavFocusId() != firstRow);
    tap(pf::GamepadButton::A);          // choose it
    CHECK(st.selectedId == m0.rows[1].id);
    CHECK(okay::BuildControllerPage(st.selectedId).selected == 1);
    tap(pf::GamepadButton::DpadDown);   // the switch under the test view
    bool sawChange = false;
    ds->held[(int)pf::GamepadButton::A] = true; frame(); sawChange = changed; ds->held[(int)pf::GamepadButton::A] = false; frame();
    CHECK(nav && sawChange);
    // the DualSense was used: it is the active device, and the prompts are PlayStation's
    CHECK(okay::DeviceRegistry::ActiveSlot() == 0 && okay::ActivePromptStyle() == okay::GlyphStyle::PlayStation);
    // the left stick moves the focus too
    okaycontrollers::HeldFromPads();
    ds->sticks[(int)pf::GamepadAxis::LeftY] = -32767;   // up (+y is down in the platform layer)
    set.Watch();
    CHECK(okaycontrollers::HeldFromPads().up && !okaycontrollers::HeldFromPads().down);
    ds->sticks[(int)pf::GamepadAxis::LeftY] = 0;
    // the active-device switch is not a toast
    CHECK(!okaycontrollers::NextToast(toast));
    OkayUI::SetGamepadNavEnabled(false);
    TEST_MAIN_RESULT();
}
