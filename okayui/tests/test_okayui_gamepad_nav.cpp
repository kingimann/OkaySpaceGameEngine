// Gamepad navigation (okay/UI/OkayUIGamepadNav.hpp, OkayInput stage 2), headless: off by default; with it on, the four
// directions move the focus to the nearest control that way (top-left first), accept presses, back acts as Escape and is
// reported to the host, LB / RB switch the first tab bar of the frame (both kinds), custom InvisibleButtons become stops,
// and GamepadNavRepeat turns held directions into presses and repeats. Expected results worked out by hand from the
// rules in the header; our own test.
#include "test_framework.hpp"
#include "OkayUITestKit.hpp"
#include "okay/UI/OkayUIGamepadNav.hpp"

using namespace okayuitest;

namespace {

enum { kB1 = 101, kB2 = 102, kB3 = 103, kB4 = 104 };
// b1 b4      (top row)
// b2 b3      (bottom row)
struct Grid {
    bool clicked[5] = {};
    void Draw() {
        for (bool& c : clicked) c = false;
        if (OkayUI::Begin("Main", 0, 0, 640, 480)) {
            clicked[1] = OkayUI::Button(kB1, 20, 60, 100, 30, "One");
            clicked[4] = OkayUI::Button(kB4, 200, 60, 100, 30, "Four");
            clicked[2] = OkayUI::Button(kB2, 20, 120, 100, 30, "Two");
            clicked[3] = OkayUI::Button(kB3, 200, 120, 100, 30, "Three");
        }
        OkayUI::End();
    }
};

OkayUI::GamepadNav Press(const char* what) {
    OkayUI::GamepadNav n;
    const std::string w = what;
    n.up = w == "up"; n.down = w == "down"; n.left = w == "left"; n.right = w == "right";
    n.accept = w == "accept"; n.back = w == "back"; n.prevTab = w == "lb"; n.nextTab = w == "rb";
    return n;
}

void off_by_default() {
    Reset();
    Sim sim;
    Grid g;
    auto ui = [&] { g.Draw(); };
    sim.Frames(2, ui);
    CHECK(!OkayUI::GamepadNavEnabled());
    OkayUI::SubmitGamepadNav(Press("down"));
    sim.Frame(ui);
    CHECK(OkayUI::GamepadNavFocusId() == 0);
    OkayUI::SubmitGamepadNav(Press("accept"));
    sim.Frame(ui);
    CHECK(!g.clicked[1] && !OkayUI::GamepadBackPressed());
}

void directions_accept_back() {
    Reset();
    OkayUI::SetGamepadNavEnabled(true);
    Sim sim;
    Grid g;
    auto ui = [&] { g.Draw(); };
    auto step = [&](const char* w) { OkayUI::SubmitGamepadNav(Press(w)); sim.Frame(ui); return OkayUI::GamepadNavFocusId(); };
    sim.Frames(2, ui);
    CHECK(step("down") == kB1);    // nothing focused: the top-left control
    CHECK(step("down") == kB2);
    CHECK(step("right") == kB3);
    CHECK(step("up") == kB4);
    CHECK(step("left") == kB1);
    CHECK(step("left") == kB1);    // nothing further left: stays
    CHECK(step("up") == kB1);
    OkayUI::SubmitGamepadNav(Press("accept"));
    sim.Frame(ui);
    CHECK(g.clicked[1] && !g.clicked[2]);
    sim.Frame(ui);
    CHECK(!g.clicked[1]);          // once per press
    OkayUI::SubmitGamepadNav(Press("back"));
    sim.Frame(ui);
    CHECK(OkayUI::GamepadBackPressed());
    sim.Frame(ui);
    CHECK(!OkayUI::GamepadBackPressed());
    // after back hid the ring, the next direction shows it again where it was
    CHECK(step("right") == kB1);
    CHECK(step("right") == kB4);
    // turning it off drops pending presses
    OkayUI::SubmitGamepadNav(Press("left"));
    OkayUI::SetGamepadNavEnabled(false);
    sim.Frame(ui);
    CHECK(OkayUI::GamepadNavFocusId() == kB4);
}

void tabs_follow_lb_rb() {
    Reset();
    OkayUI::SetGamepadNavEnabled(true);
    Sim sim;
    int cur = 0, cur2 = 0;
    static const char* const kLabels[] = {"General", "Controllers", "About"};
    auto ui = [&] {
        if (OkayUI::Begin("Main", 0, 0, 640, 480)) {
            OkayUI::TabBar(kLabels, 3, &cur);
            OkayUI::TabBar(kLabels, 3, &cur2);   // a second bar in the same frame does not switch too
        }
        OkayUI::End();
    };
    sim.Frames(2, ui);
    OkayUI::SubmitGamepadNav(Press("rb")); sim.Frame(ui);
    CHECK(cur == 1 && cur2 == 0);
    OkayUI::SubmitGamepadNav(Press("lb")); sim.Frame(ui);
    OkayUI::SubmitGamepadNav(Press("lb")); sim.Frame(ui);
    CHECK(cur == 2 && cur2 == 0);   // wraps
    // BeginTabBar / BeginTabItem: the chosen tab moves one along (seen in the next frame's bodies)
    int shown = -1;
    auto ui2 = [&] {
        if (OkayUI::Begin("Main", 0, 0, 640, 480)) {
            if (OkayUI::BeginTabBar("tabs")) {
                for (int i = 0; i < 3; ++i) if (OkayUI::BeginTabItem(kLabels[i])) { shown = i; OkayUI::EndTabItem(); }
                OkayUI::EndTabBar();
            }
        }
        OkayUI::End();
    };
    sim.Frames(2, ui2);
    CHECK(shown == 0);
    OkayUI::SubmitGamepadNav(Press("rb")); sim.Frame(ui2); sim.Frame(ui2);
    CHECK(shown == 1);
    OkayUI::SubmitGamepadNav(Press("lb")); sim.Frame(ui2);
    OkayUI::SubmitGamepadNav(Press("lb")); sim.Frame(ui2); sim.Frame(ui2);
    CHECK(shown == 2);
    // the host can take the step for its own pages, and then no bar uses it
    OkayUI::SubmitGamepadNav(Press("rb"));
    int hostStep = 0;
    sim.Frame([&] { hostStep = OkayUI::GamepadTabStep(true); ui2(); });
    sim.Frame(ui2);
    CHECK(hostStep == 1 && shown == 2);
}

void invisible_buttons_join_while_on() {
    Reset();
    Sim sim;
    bool hit = false;
    auto ui = [&] {
        hit = false;
        if (OkayUI::Begin("Main", 0, 0, 640, 480)) hit = OkayUI::InvisibleButton("##card", 200, 60);
        OkayUI::End();
    };
    sim.Frames(2, ui);
    OkayUI::SetGamepadNavEnabled(true);
    sim.Frame(ui);
    OkayUI::SubmitGamepadNav(Press("down")); sim.Frame(ui);
    CHECK(OkayUI::GamepadNavFocusId() != 0);
    OkayUI::SubmitGamepadNav(Press("accept")); sim.Frame(ui);
    CHECK(hit);
    // off: not a stop (the keyboard's Tab order is unchanged)
    Reset();
    sim.Frames(2, ui);
    sim.Hold(OkayUI::KeyId_Tab, true); sim.Frame(ui); sim.Hold(OkayUI::KeyId_Tab, false); sim.Frame(ui);
    CHECK(OkayUI::GamepadNavFocusId() == 0);
}

void repeat() {
    OkayUI::GamepadNavRepeat r;
    OkayUI::GamepadNavHeld h;
    h.down = true;
    CHECK(r.Step(h, 0.00).down);       // pressed
    CHECK(!r.Step(h, 0.20).down);      // held, before the first repeat
    CHECK(r.Step(h, 0.41).down);       // first repeat after 0.4 s
    CHECK(!r.Step(h, 0.45).down);
    CHECK(r.Step(h, 0.54).down);       // then every 0.12 s
    h.down = false; h.accept = true;
    OkayUI::GamepadNav n = r.Step(h, 0.60);
    CHECK(!n.down && n.accept && n.Any());
    CHECK(!r.Step(h, 0.70).accept);    // a button fires once per press
    h.accept = false;
    CHECK(!r.Step(h, 0.80).Any());
    h.down = true;
    CHECK(r.Step(h, 0.81).down);       // released and pressed again: at once
}

} // namespace

int main() {
    RUN_SUITE("okayui_gamepad_nav");
    off_by_default();
    directions_accept_back();
    tabs_follow_lb_rb();
    invisible_buttons_join_while_on();
    repeat();
    TEST_MAIN_RESULT();
}
