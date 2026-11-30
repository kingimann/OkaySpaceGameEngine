// 2-D gamepad / keyboard navigation (nearest widget in the pressed direction, wrap,
// Left/Right kept by value widgets, focus scrolls into view) and touch input (Input touch list, tap fires on
// lift, drags don't click, finger drag-scroll and fling in scroll views and lists).
#include "test_framework.hpp"
#include "okay/Components/UINavigation.hpp"
#include "okay/Platform/Mobile.hpp"
#include "okay/UI/UILayoutUpdate.hpp"
#include <Okay.hpp>
#include <vector>

using namespace okay;

namespace {

struct Finger { long long id; int state; Vec2 pos; };

void InstallHitTests() {   // what the player installs each frame (800x600 screen)
    UIWorld().rectOf = [](GameObject* go, Vec2& o, Vec2& sz) { return GetUIScreenRect(go, 800, 600, o, sz); };
    UIWorld().clipContains = [](GameObject* go, const Vec2& p) { return UIClipHitTest(go, p, 800, 600); };
    UIWorld().screenW = 800; UIWorld().screenH = 600;
}

// One game frame the way the player runs it: drop last frame's lifted touches, take
// this frame's finger events, then the keys / mouse (the OS turns the first finger
// into the left button), layout and update.
void Frame(Scene& s, std::vector<Finger> fingers = {}, Vec2 mouse = {-100, -100},
           unsigned buttons = 0, std::vector<char> keys = {}) {
    Input::ClearTypedText();
    for (const auto& f : fingers) Input::FeedTouch(f.id, f.state, f.pos);
    Input::FeedKeys(keys);
    Input::FeedMouse(mouse, buttons);
    UpdateUILayouts(s);
    s.Update(0.016f);
}

// Key press edge for navigation: release everything, then press `k`, then navigate.
void Press(Scene& s, char k) {
    Input::FeedKeys({});
    Input::FeedKeys({k});
    NavigateUI(s);
}

UIButton* Button(Scene& s, GameObject* parent, const char* name, Vec2 pos, Vec2 size = {100, 40}) {
    GameObject* g = s.CreateGameObject(name);
    if (parent) g->transform->SetParent(parent->transform, false);
    auto* b = g->AddComponent<UIButton>();
    b->position = pos; b->size = size;
    return b;
}

} // namespace

int main() {
    RUN_SUITE("ui_nav_touch");
    InstallHitTests();

    // ---- Input touch list: phases, deltas, lift lasts one frame, drag threshold ----
    {
        Scene s("touch");
        Frame(s, {{7, 0, {100, 100}}});
        CHECK(Input::TouchCount() == 1);
        CHECK(Input::GetTouch(0).id == 7 && Input::GetTouch(0).phase == Input::Touch::Phase::Began);
        CHECK(Input::PointerIsTouch());
        Frame(s);
        CHECK(Input::GetTouch(0).phase == Input::Touch::Phase::Stationary);
        Frame(s, {{7, 1, {104, 103}}});
        CHECK(Input::GetTouch(0).phase == Input::Touch::Phase::Moved);
        CHECK_NEAR(Input::GetTouch(0).delta.x, 4.0f, 1e-4f);
        CHECK_NEAR(Input::GetTouch(0).delta.y, 3.0f, 1e-4f);
        CHECK(!Input::TouchDragging());                       // 5 px: still a tap
        Frame(s, {{8, 0, {300, 300}}, {7, 1, {120, 100}}});
        CHECK(Input::TouchCount() == 2);
        CHECK(Input::TouchDragging());                        // 20 px: a drag
        Frame(s, {{7, 2, {120, 100}}, {8, 2, {300, 300}}});
        CHECK(Input::TouchCount() == 2);                      // lifted, still visible this frame
        CHECK(Input::GetTouch(0).phase == Input::Touch::Phase::Ended);
        Frame(s);
        CHECK(Input::TouchCount() == 0);
        CHECK(!Input::PointerIsTouch());
        Frame(s, {{9, 1, {1, 1}}, {9, 2, {1, 1}}});           // events for an unknown finger: ignored
        CHECK(Input::TouchCount() == 0);
    }

    // ---- Tap: a button fires when the finger lifts; a drag never fires it ----
    {
        Scene s("tap");
        UIButton* b = Button(s, nullptr, "b", {100, 100});
        UIButton* rep = Button(s, nullptr, "rep", {300, 100});
        rep->holdRepeat = true;
        auto* t = s.CreateGameObject("t")->AddComponent<UIToggle>();
        t->position = {100, 300};
        s.Start();
        Frame(s);

        Frame(s, {{1, 0, {120, 110}}}, {120, 110}, 1);        // finger down
        CHECK(!b->WasClicked());
        Frame(s, {}, {120, 110}, 1);
        CHECK(!b->WasClicked());
        Frame(s, {{1, 2, {120, 110}}}, {120, 110}, 0);        // lifted on it
        CHECK(b->WasClicked());
        Frame(s);
        CHECK(!b->WasClicked());

        Frame(s, {{2, 0, {120, 110}}}, {120, 110}, 1);        // down, then drags off 30 px and back
        Frame(s, {{2, 1, {150, 110}}}, {150, 110}, 1);
        Frame(s, {{2, 1, {120, 110}}}, {120, 110}, 1);
        Frame(s, {{2, 2, {120, 110}}}, {120, 110}, 0);
        CHECK(!b->WasClicked());

        Frame(s, {{3, 0, {120, 110}}}, {120, 110}, 1);        // down on it, lifted elsewhere (the finger moves, the mouse with it)
        Frame(s, {{3, 1, {500, 500}}}, {500, 500}, 1);
        Frame(s, {{3, 2, {500, 500}}}, {500, 500}, 0);
        CHECK(!b->WasClicked());

        Frame(s, {}, {120, 110}, 1);                          // the mouse still clicks on press
        CHECK(b->WasClicked());
        Frame(s);

        Frame(s, {{4, 0, {320, 110}}}, {320, 110}, 1);        // hold-repeat buttons fire on touch-down
        CHECK(rep->WasClicked());
        Frame(s, {{4, 2, {320, 110}}}, {320, 110}, 0);

        const bool was = t->on;                               // toggles flip on lift too
        Frame(s, {{5, 0, {110, 310}}}, {110, 310}, 1);
        CHECK(t->on == was);
        Frame(s, {{5, 2, {110, 310}}}, {110, 310}, 0);
        CHECK(t->on != was);
        Frame(s);
    }

    // ---- Multi-touch: each button and toggle follows its own finger; nothing stays pressed (mobile UI, 2026-11-30) ----
    {
        Scene s("multi");
        UIButton* a = Button(s, nullptr, "a", {100, 100});
        UIButton* b = Button(s, nullptr, "b", {400, 100});
        auto* t1 = s.CreateGameObject("t1")->AddComponent<UIToggle>(); t1->position = {100, 300};
        auto* t2 = s.CreateGameObject("t2")->AddComponent<UIToggle>(); t2->position = {400, 300};
        s.Start();
        Frame(s);

        // Two thumbs land on two buttons (the OS's mouse follows the first): both are pressed, no hover-only state.
        Frame(s, {{1, 0, {120, 110}}, {2, 0, {420, 110}}}, {120, 110}, 1);
        CHECK(a->IsPressed() && b->IsPressed());
        CHECK(!a->WasClicked() && !b->WasClicked());
        // The second finger lifts first: only its button fires; the first stays pressed.
        Frame(s, {{2, 2, {420, 110}}}, {120, 110}, 1);
        CHECK(b->WasClicked() && !a->WasClicked());
        CHECK(a->IsPressed() && !b->IsPressed());
        Frame(s, {{1, 2, {120, 110}}}, {120, 110}, 0);
        CHECK(a->WasClicked());
        Frame(s);
        CHECK(!a->IsPressed() && !b->IsPressed());

        // A finger that slides from one button onto the other presses neither (a drag) and fires neither.
        Frame(s, {{3, 0, {120, 110}}}, {120, 110}, 1);
        Frame(s, {{3, 1, {420, 110}}}, {420, 110}, 1);
        CHECK(!a->IsPressed() && !b->IsPressed());
        Frame(s, {{3, 2, {420, 110}}}, {420, 110}, 0);
        CHECK(!a->WasClicked() && !b->WasClicked());
        Frame(s);

        // The touch list is dropped without a lift (the app went to the background): no stuck press, no click.
        Frame(s, {{4, 0, {120, 110}}}, {120, 110}, 1);
        CHECK(a->IsPressed());
        Input::FeedTouch(4, 2, {120, 110});
        Input::ClearTypedText(); Input::ClearTypedText();      // gone, never seen as Ended by the button
        Frame(s);
        CHECK(!a->IsPressed() && !a->WasClicked());

        // A very quick tap (down and up inside one frame) still fires.
        Frame(s, {{5, 0, {120, 110}}, {5, 2, {120, 110}}}, {120, 110}, 0);
        CHECK(a->WasClicked());
        Frame(s);

        // Two fingers flip two toggles at once.
        const bool on1 = t1->on, on2 = t2->on;
        Frame(s, {{6, 0, {110, 310}}, {7, 0, {410, 310}}}, {110, 310}, 1);
        Frame(s, {{6, 2, {110, 310}}, {7, 2, {410, 310}}}, {110, 310}, 0);
        CHECK(t1->on != on1 && t2->on != on2);
        Frame(s);
    }

    // ---- Touch targets: a small control takes a finger close to it; the mouse gets no extra reach ----
    {
        Scene s("targets");
        UIButton* small = Button(s, nullptr, "small", {100, 100}, {20, 20});
        UIButton* left = Button(s, nullptr, "left", {300, 100}, {20, 20});
        UIButton* right = Button(s, nullptr, "right", {322, 100}, {20, 20});   // 2 px apart: their margins overlap
        s.Start();
        Frame(s);
        CHECK_NEAR(UIMinTouchTargetDp(), 44.0f, 1e-4f);
        // A desktop (no device orientation): 1 px per dp, a 20 px button reaches 12 px around itself for a finger.
        Frame(s, {{1, 0, {130, 110}}}, {130, 110}, 1);        // 10 px right of it
        Frame(s, {{1, 2, {130, 110}}}, {130, 110}, 0);
        CHECK(small->WasClicked());
        Frame(s);
        Frame(s, {{2, 0, {135, 110}}}, {135, 110}, 1);        // 15 px: too far
        Frame(s, {{2, 2, {135, 110}}}, {135, 110}, 0);
        CHECK(!small->WasClicked());
        Frame(s);
        Frame(s, {}, {130, 110}, 1);                          // the mouse 10 px off: no click
        CHECK(!small->WasClicked());
        Frame(s);
        // A finger on `right` (inside its own shape, inside `left`'s margin too): only `right` fires, whatever order they update in.
        Frame(s, {{3, 0, {325, 110}}}, {325, 110}, 1);
        Frame(s, {{3, 2, {325, 110}}}, {325, 110}, 0);
        CHECK(right->WasClicked() && !left->WasClicked());
        Frame(s);
        Frame(s, {{4, 0, {317, 110}}}, {317, 110}, 1);        // inside `left`: only `left`
        Frame(s, {{4, 2, {317, 110}}}, {317, 110}, 0);
        CHECK(left->WasClicked() && !right->WasClicked());
        Frame(s);
        // On a phone the margin is in real size: 480 dpi = 3 px per dp, so 44 dp = 132 px; a 20 px button reaches 56 px.
        UICanvas::Orientation() = 0; UICanvas::Dpi() = 480.0f;
        Frame(s, {{5, 0, {160, 110}}}, {160, 110}, 1);        // 40 px right of it
        Frame(s, {{5, 2, {160, 110}}}, {160, 110}, 0);
        CHECK(small->WasClicked());
        Frame(s);
        // Off (0): the shape only.
        UIMinTouchTargetDp() = 0.0f;
        Frame(s, {{6, 0, {125, 110}}}, {125, 110}, 1);
        Frame(s, {{6, 2, {125, 110}}}, {125, 110}, 0);
        CHECK(!small->WasClicked());
        Frame(s);
        UIMinTouchTargetDp() = 44.0f;
        UICanvas::Orientation() = -1; UICanvas::Dpi() = 96.0f;
        // The pure rule: no margin for a control already big enough, half the shortfall on each side otherwise.
        CHECK_NEAR(UITouchReachPx({100, 40}, 44, 1).x, 0.0f, 1e-4f);
        CHECK_NEAR(UITouchReachPx({100, 40}, 44, 1).y, 2.0f, 1e-4f);
        CHECK_NEAR(UITouchReachPx({10, 10}, 48, 2.0f).x, 43.0f, 1e-4f);
        CHECK_NEAR(UITouchReachPx({10, 10}, 0, 2.0f).x, 0.0f, 1e-4f);
    }

    // ---- One-frame taps between two small buttons: only the one really under the finger fires (the margin counts only
    // where no other control is right under the finger), whatever order the buttons update in ----
    {
        Scene s("quick");
        UIButton* first = Button(s, nullptr, "first", {300, 100}, {20, 20});    // updates first; its margin reaches 332
        UIButton* second = Button(s, nullptr, "second", {322, 100}, {20, 20});
        s.Start();
        Frame(s);
        Frame(s, {{1, 0, {325, 110}}, {1, 2, {325, 110}}}, {325, 110}, 0);   // down and up inside one frame, on `second`
        CHECK(second->WasClicked());
        CHECK(!first->WasClicked());
        Frame(s);
        Frame(s, {{2, 0, {296, 110}}, {2, 2, {296, 110}}}, {296, 110}, 0);   // in `first`'s margin, nothing under it: `first`
        CHECK(first->WasClicked() && !second->WasClicked());
        Frame(s);
    }

    // ---- Every tappable widget follows its own finger: two sliders at once, steppers / tabs / dropdowns / fields on lift ----
    {
        Scene s("perfinger");
        auto* sa = s.CreateGameObject("sa")->AddComponent<UISlider>(); sa->position = {100, 100}; sa->size = {200, 20};
        auto* sb = s.CreateGameObject("sb")->AddComponent<UISlider>(); sb->position = {100, 200}; sb->size = {200, 20};
        sa->value = sb->value = 0.0f;
        auto* st = s.CreateGameObject("st")->AddComponent<UIStepper>(); st->position = {100, 300}; st->size = {160, 32};
        auto* tb = s.CreateGameObject("tb")->AddComponent<UITabs>(); tb->position = {400, 100}; tb->size = {300, 40};
        tb->tabs = {"A", "B", "C"};
        auto* dd = s.CreateGameObject("dd")->AddComponent<UIDropdown>(); dd->position = {400, 300}; dd->size = {200, 30};
        dd->options = {"x", "y", "z"};
        auto* in = s.CreateGameObject("in")->AddComponent<UIInputField>(); in->position = {400, 450}; in->size = {200, 30};
        s.Start();
        Frame(s);

        // Two fingers drag two sliders at the same time (the mouse follows only the first).
        Frame(s, {{1, 0, {110, 110}}, {2, 0, {110, 210}}}, {110, 110}, 1);
        Frame(s, {{1, 1, {200, 110}}, {2, 1, {250, 210}}}, {200, 110}, 1);
        CHECK(sa->IsDragging() && sb->IsDragging());
        CHECK(sa->value > 0.3f && sb->value > 0.6f);
        CHECK(sb->value > sa->value);
        Frame(s, {{1, 2, {200, 110}}, {2, 2, {250, 210}}}, {200, 110}, 0);
        Frame(s);
        CHECK(!sa->IsDragging() && !sb->IsDragging());
        // A finger lands just under a thin slider (its touch-target margin): it takes the slider.
        Frame(s, {{3, 0, {110, 128}}}, {110, 128}, 1);
        Frame(s, {{3, 1, {290, 128}}}, {290, 128}, 1);
        CHECK(sa->value > 0.9f);
        Frame(s, {{3, 2, {290, 128}}}, {290, 128}, 0);
        Frame(s);

        // A stepper steps when the finger lifts on its end, not on the press, and not after a drag.
        const float v0 = st->value;
        Frame(s, {{4, 0, {255, 315}}}, {255, 315}, 1);
        CHECK(st->value == v0);
        Frame(s, {{4, 2, {255, 315}}}, {255, 315}, 0);
        CHECK(st->value == v0 + 1.0f);
        Frame(s);
        Frame(s, {{5, 0, {255, 315}}}, {255, 315}, 1);
        Frame(s, {{5, 1, {255, 350}}}, {255, 350}, 1);
        Frame(s, {{5, 2, {255, 350}}}, {255, 350}, 0);
        CHECK(st->value == v0 + 1.0f);
        Frame(s);

        // Tabs: a finger picks a tab on lift; one that drags off picks none.
        CHECK(tb->value == 0);
        Frame(s, {{6, 0, {650, 120}}}, {650, 120}, 1);
        CHECK(tb->value == 0);
        Frame(s, {{6, 2, {650, 120}}}, {650, 120}, 0);
        CHECK(tb->value == 2);
        Frame(s);
        Frame(s, {{7, 0, {450, 120}}}, {450, 120}, 1);
        Frame(s, {{7, 1, {450, 200}}}, {450, 200}, 1);
        Frame(s, {{7, 2, {450, 200}}}, {450, 200}, 0);
        CHECK(tb->value == 2);
        Frame(s);

        // A dropdown opens when the finger lifts on it (not on the press), and a scroll starting on it does not open it.
        Frame(s, {{8, 0, {450, 315}}}, {450, 315}, 1);
        CHECK(!dd->open);
        Frame(s, {{8, 2, {450, 315}}}, {450, 315}, 0);
        CHECK(dd->open);
        Frame(s);
        Frame(s, {{9, 0, {450, 315}}}, {450, 315}, 1);           // a tap on the header again closes it
        Frame(s, {{9, 2, {450, 315}}}, {450, 315}, 0);
        CHECK(!dd->open);
        Frame(s);
        Frame(s, {{10, 0, {450, 315}}}, {450, 315}, 1);
        Frame(s, {{10, 1, {450, 260}}}, {450, 260}, 1);
        Frame(s, {{10, 2, {450, 260}}}, {450, 260}, 0);
        CHECK(!dd->open);
        Frame(s);

        // A text field takes the focus on the lift, and a finger elsewhere takes it away.
        Frame(s, {{11, 0, {450, 465}}}, {450, 465}, 1);
        CHECK(!in->focused);
        Frame(s, {{11, 2, {450, 465}}}, {450, 465}, 0);
        CHECK(in->focused);
        Frame(s);
        Frame(s, {{12, 0, {700, 560}}}, {700, 560}, 1);
        CHECK(!in->focused);
        Frame(s, {{12, 2, {700, 560}}}, {700, 560}, 0);
        Frame(s);
        Input::FeedMouse({-100, -100}, 0);
    }

    // ---- A scroll bar follows its own finger, and a finger can grab a thin bar near the edge ----
    {
        Scene s("bar");
        GameObject* svg = s.CreateGameObject("sv");
        auto* sv = svg->AddComponent<UIScrollView>(); sv->position = {100, 100}; sv->size = {300, 200};
        sv->autoContent = false; sv->contentHeight = 1000.0f; sv->barWidth = 6.0f;
        s.Start();
        Frame(s);
        Frame(s, {{1, 0, {388, 110}}}, {388, 110}, 1);          // 12 px in from the edge: outside the 10 px bar strip
        Frame(s, {{1, 1, {388, 290}}}, {388, 290}, 1);          // ...but within the finger's reach: it drags the thumb down
        CHECK(sv->scroll > 600.0f);
        Frame(s, {{1, 2, {388, 290}}}, {388, 290}, 0);
        Frame(s);
    }

    // ---- The focused text field moves above the on-screen keyboard, and back when it closes ----
    {
        CHECK_NEAR(UIKeyboardLift(500, 540, 800, 300, 8), 48.0f, 1e-3f);     // bottom 540 must be at 800-300-8 = 492
        CHECK_NEAR(UIKeyboardLift(100, 140, 800, 300, 8), 0.0f, 1e-3f);      // already above
        CHECK_NEAR(UIKeyboardLift(500, 540, 800, 0, 8), 0.0f, 1e-3f);        // no keyboard
        CHECK_NEAR(UIKeyboardLift(20, 700, 800, 300, 8), 12.0f, 1e-3f);      // a tall field keeps its top on screen

        UICanvas::Set(800, 600);
        Scene s("kbd");
        // In a scroll view: the view scrolls it up.
        GameObject* svg = s.CreateGameObject("sv");
        auto* sv = svg->AddComponent<UIScrollView>(); sv->position = {0, 0}; sv->size = {800, 600};
        sv->autoContent = false; sv->contentHeight = 1200.0f;
        GameObject* fg = s.CreateGameObject("f"); fg->transform->SetParent(svg->transform, false);
        auto* f = fg->AddComponent<UIInputField>(); f->position = {100, 500}; f->size = {200, 40};
        // On its own (no scroll view): the whole UI pans up.
        auto* g = s.CreateGameObject("g")->AddComponent<UIInputField>(); g->position = {100, 520}; g->size = {200, 40};
        s.Start();
        UIKeyboardAvoidState().Restore();
        f->focused = true;
        UICanvas::KeyboardHeight() = 250.0f;
        UpdateUILayouts(s);
        Vec2 o, sz;
        GetUIScreenRect(fg, 800, 600, o, sz);
        CHECK(o.y + sz.y <= 600.0f - 250.0f - 7.5f);                         // above the keyboard
        CHECK(sv->scroll > 0.0f && UICanvas::KeyboardPan() == 0.0f);
        f->focused = false; g->focused = true;
        UpdateUILayouts(s);
        CHECK(sv->scroll == 0.0f);                                           // the first view went back
        GetUIScreenRect(g->gameObject, 800, 600, o, sz);
        CHECK(o.y + sz.y <= 600.0f - 250.0f - 7.5f);
        CHECK(UICanvas::KeyboardPan() > 0.0f);
        // Hit tests follow the moved field.
        CHECK(g->Contains({o.x + 5.0f, o.y + 5.0f}));
        UICanvas::KeyboardHeight() = 0.0f;                                   // the keyboard closes: everything goes back
        UpdateUILayouts(s);
        CHECK(UICanvas::KeyboardPan() == 0.0f);
        GetUIScreenRect(g->gameObject, 800, 600, o, sz);
        CHECK_NEAR(o.y, 520.0f, 1e-3f);
        g->focused = false;
    }

    // ---- Text fields: a phone's on-screen keyboard follows the focus; only changes are sent ----
    {
        mobile::DesktopServices& d = mobile::Desktop();
        mobile::SetServices(nullptr);
        const int calls = d.keyboardCalls;
        UIKeyboardFollower k;
        CHECK(!k.Step(false));                                // nothing focused, nothing asked
        CHECK(k.Step(true));                                  // a field took the focus: shown
        CHECK(d.keyboardVisible && mobile::KeyboardWanted());
        CHECK(!k.Step(true));                                 // still focused: not asked again
        CHECK(d.keyboardCalls == calls + 1);
        CHECK(k.Step(false));                                 // focus left every field: hidden
        CHECK(!d.keyboardVisible && !mobile::KeyboardWanted());
        mobile::ShowKeyboard();                               // a script's own Device.ShowKeyboard ...
        CHECK(!k.Step(false));                                // ... is left alone while no field is focused
        CHECK(mobile::KeyboardWanted());
        mobile::HideKeyboard();
    }

    // ---- Scroll view: a finger drags the content, a flick glides, bars are excluded ----
    {
        Scene s("scroll");
        auto* sv = s.CreateGameObject("sv")->AddComponent<UIScrollView>();
        sv->position = {0, 0}; sv->size = {300, 200};
        sv->autoContent = false; sv->contentHeight = 2000.0f;
        UIButton* row = Button(s, sv->gameObject, "row", {10, 130});
        s.Start();
        Frame(s);

        Frame(s, {{1, 0, {50, 150}}}, {50, 150}, 1);          // lands on the row's button
        Frame(s, {{1, 1, {50, 145}}}, {50, 145}, 1);
        CHECK_NEAR(sv->scroll, 0.0f, 1e-4f);                  // under the drag threshold
        Frame(s, {{1, 1, {50, 100}}}, {50, 100}, 1);
        CHECK_NEAR(sv->scroll, 50.0f, 1e-3f);                 // whole distance once it's a drag
        CHECK(sv->IsTouchDragging());
        Frame(s, {{1, 1, {50, 60}}}, {50, 60}, 1);
        CHECK_NEAR(sv->scroll, 90.0f, 1e-3f);
        Frame(s, {{1, 2, {50, 40}}}, {50, 40}, 0);            // flick up and lift
        CHECK_NEAR(sv->scroll, 110.0f, 1e-3f);
        CHECK(!row->WasClicked());                            // the drag didn't press the row
        Frame(s);
        const float glide = sv->scroll;
        CHECK(glide > 110.0f);                                // keeps going after the lift
        for (int i = 0; i < 300; ++i) Frame(s);
        const float rest = sv->scroll;
        Frame(s);
        CHECK_NEAR(sv->scroll, rest, 1e-4f);                  // and comes to rest
        CHECK(rest < sv->ScrollMax());

        Frame(s, {{2, 0, {50, 100}}}, {50, 100}, 1);          // drag down past the top: clamps
        Frame(s, {{2, 1, {50, 1500}}}, {50, 1500}, 1);
        CHECK_NEAR(sv->scroll, 0.0f, 1e-4f);
        Frame(s, {{2, 2, {50, 1500}}}, {50, 1500}, 0);
        for (int i = 0; i < 5; ++i) Frame(s);
        CHECK_NEAR(sv->scroll, 0.0f, 1e-4f);

        sv->SetScroll(100.0f);
        Frame(s, {{3, 0, {296, 100}}}, {296, 100}, 1);        // on the scrollbar: the bar handles it
        Frame(s, {{3, 1, {296, 40}}}, {296, 40}, 1);
        CHECK(!sv->IsTouchDragging());
        Frame(s, {{3, 2, {296, 40}}}, {296, 40}, 0);
        Frame(s);

        sv->SetScroll(100.0f);
        Frame(s, {{4, 0, {200, 100}}}, {200, 100}, 1);        // sideways drag on a vertical view
        Frame(s, {{4, 1, {100, 100}}}, {100, 100}, 1);
        CHECK_NEAR(sv->scroll, 100.0f, 1e-4f);
        CHECK_NEAR(sv->scrollX, 0.0f, 1e-4f);
        Frame(s, {{4, 2, {100, 100}}}, {100, 100}, 0);

        sv->axis = UIScrollView::Axis::Horizontal;            // a horizontal view takes x
        sv->contentWidth = 1200.0f;
        Frame(s);
        Frame(s, {{5, 0, {200, 100}}}, {200, 100}, 1);
        Frame(s, {{5, 1, {120, 100}}}, {120, 100}, 1);
        CHECK_NEAR(sv->scrollX, 80.0f, 1e-3f);
        Frame(s, {{5, 2, {120, 100}}}, {120, 100}, 0);

        Frame(s, {{6, 0, {500, 500}}}, {500, 500}, 1);        // a finger outside the view: nothing
        Frame(s, {{6, 1, {400, 500}}}, {400, 500}, 1);
        CHECK(!sv->IsTouchDragging());
        Frame(s, {{6, 2, {400, 500}}}, {400, 500}, 0);
    }

    // ---- List view: drag-scroll through a virtualized list ----
    {
        Scene s("list");
        auto* lv = s.CreateGameObject("list")->AddComponent<UIListView>();
        lv->position = {0, 0}; lv->size = {300, 240};
        lv->itemHeight = 40.0f; lv->spacing = 0.0f;
        for (int i = 0; i < 100; ++i) lv->items.push_back("row");
        Button(s, lv->gameObject, "template", {0, 0}, {300, 40});
        s.Start();
        Frame(s);
        Frame(s, {{1, 0, {100, 200}}}, {100, 200}, 1);
        Frame(s, {{1, 1, {100, 120}}}, {100, 120}, 1);
        CHECK_NEAR(lv->scroll, 80.0f, 1e-3f);
        Frame(s, {{1, 2, {100, 120}}}, {100, 120}, 0);
        CHECK(lv->selected < 0);                              // dragging didn't select a row
        Frame(s);
        Frame(s, {{2, 0, {100, 100}}}, {100, 100}, 1);        // a tap selects the row under it
        Frame(s, {{2, 2, {100, 100}}}, {100, 100}, 0);
        Frame(s);
        CHECK(lv->selected >= 0);
    }

    // ---- 2-D navigation over a grid ----
    {
        Scene s("grid");
        UIButton* g[2][3];
        for (int r = 0; r < 2; ++r)
            for (int c = 0; c < 3; ++c)
                g[r][c] = Button(s, nullptr, "cell", {100.0f + c * 150.0f, 100.0f + r * 100.0f});
        s.Start();
        Frame(s);
        Input::FeedKeys({}); NavigateUI(s);
        CHECK(g[0][0]->IsFocused());
        Press(s, 'd'); CHECK(g[0][1]->IsFocused());
        Press(s, 's'); CHECK(g[1][1]->IsFocused());
        Press(s, 'a'); CHECK(g[1][0]->IsFocused());
        Press(s, 'w'); CHECK(g[0][0]->IsFocused());
        Press(s, 'd'); Press(s, 'd'); CHECK(g[0][2]->IsFocused());
        Press(s, 'd'); CHECK(g[0][2]->IsFocused());           // nothing further right: stays
        Press(s, 's'); CHECK(g[1][2]->IsFocused());
        Press(s, 's'); CHECK(g[0][0]->IsFocused());           // down off the bottom wraps to the first
        Press(s, 'w'); CHECK(g[1][2]->IsFocused());           // up off the top wraps to the last
        int focusedCount = 0;
        for (auto& row : g) for (auto* b : row) focusedCount += b->IsFocused() ? 1 : 0;
        CHECK(focusedCount == 1);

        // D-pad works the same (gamepad buttons 8..11 = up/down/left/right).
        Input::FeedKeys({});
        Input::FeedGamepad({0, 0}, 0); Input::FeedGamepad({0, 0}, 1u << 10); NavigateUI(s);
        CHECK(g[1][1]->IsFocused());
        Input::FeedGamepad({0, 0}, 0); Input::FeedGamepad({0, 0}, 1u << 8); NavigateUI(s);
        CHECK(g[0][1]->IsFocused());
        Input::FeedGamepad({0, 0}, 0);
    }

    // ---- Straight ahead beats a closer widget off to the side ----
    {
        Scene s("ahead");
        UIButton* from = Button(s, nullptr, "from", {100, 100});
        UIButton* ahead = Button(s, nullptr, "ahead", {100, 400});
        UIButton* side = Button(s, nullptr, "side", {400, 200});
        s.Start();
        Frame(s);
        Input::FeedKeys({}); NavigateUI(s);
        CHECK(from->IsFocused());
        Press(s, 's');
        CHECK(ahead->IsFocused());
        CHECK(!side->IsFocused());
    }

    // ---- Left/Right stay with a slider; moving onto it doesn't nudge its value ----
    {
        Scene s("slider");
        UIButton* btn = Button(s, nullptr, "btn", {100, 100});
        auto* sl = s.CreateGameObject("sl")->AddComponent<UISlider>();
        sl->position = {300, 110}; sl->size = {200, 20};
        sl->minValue = 0.0f; sl->maxValue = 1.0f; sl->value = 0.5f;
        s.Start();
        Frame(s);
        Input::FeedKeys({}); NavigateUI(s);
        CHECK(btn->IsFocused());
        Press(s, 'd');
        CHECK(sl->IsFocused());
        CHECK_NEAR(sl->value, 0.5f, 1e-5f);
        Press(s, 'd');
        CHECK(sl->IsFocused());
        CHECK_NEAR(sl->value, 0.55f, 1e-4f);
        Press(s, 'a');
        CHECK(sl->IsFocused());                               // Left adjusts, never leaves the slider
        CHECK_NEAR(sl->value, 0.5f, 1e-4f);
        Press(s, 's');                                        // Up/Down still move away from it
        CHECK(btn->IsFocused());
    }

    // ---- Focus moving onto a hidden widget scrolls its Scroll View to show it ----
    {
        Scene s("navscroll");
        auto* sv = s.CreateGameObject("sv")->AddComponent<UIScrollView>();
        sv->position = {100, 100}; sv->size = {300, 200};
        std::vector<UIButton*> b;
        for (int i = 0; i < 10; ++i) b.push_back(Button(s, sv->gameObject, "item", {110, 110.0f + i * 50.0f}));
        s.Start();
        Frame(s);
        Input::FeedKeys({}); NavigateUI(s);
        CHECK(b[0]->IsFocused());
        for (int i = 0; i < 3; ++i) Press(s, 's');
        CHECK(b[3]->IsFocused());
        CHECK_NEAR(sv->scroll, 0.0f, 1e-4f);                  // still fully visible: no scroll
        Press(s, 's');
        UpdateUILayouts(s);
        CHECK(b[4]->IsFocused());
        CHECK_NEAR(sv->scroll, 50.0f, 1e-3f);                 // bottom edge (250) brought to the viewport's (200)
        for (int i = 0; i < 5; ++i) { Press(s, 's'); UpdateUILayouts(s); }
        CHECK(b[9]->IsFocused());
        CHECK_NEAR(sv->scroll, 300.0f, 1e-3f);                // its bottom (600) lands on the viewport's (300)
        Press(s, 's'); UpdateUILayouts(s);                    // wraps to the first: scrolls back up
        CHECK(b[0]->IsFocused());
        CHECK_NEAR(sv->scroll, 10.0f, 1e-3f);                 // just enough: its top (110) at the viewport's (100)
    }

    // ---- ...and a List View likewise ----
    {
        Scene s("navlist");
        auto* lv = s.CreateGameObject("list")->AddComponent<UIListView>();
        lv->position = {0, 0}; lv->size = {300, 240};
        lv->itemHeight = 40.0f; lv->spacing = 0.0f;
        for (int i = 0; i < 100; ++i) lv->items.push_back("row");
        Button(s, lv->gameObject, "template", {0, 0}, {300, 40});
        s.Start();
        Frame(s);
        Input::FeedKeys({}); NavigateUI(s);
        for (int i = 0; i < 6; ++i) { Press(s, 's'); UpdateUILayouts(s); }
        CHECK_NEAR(lv->scroll, 40.0f, 1e-3f);                 // the 7th row (240..280) scrolled into view
    }

    TEST_MAIN_RESULT();
}
