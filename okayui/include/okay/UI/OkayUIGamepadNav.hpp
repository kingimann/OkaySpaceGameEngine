#pragma once
// Gamepad navigation for OkayUI (OkayInput stage 2, docs/engine/input_plan.md): a controller moves the focus the way the
// arrow keys and Tab do. OkayUI reads no device itself: the host turns its controllers into GamepadNavHeld (which
// directions and buttons are held), GamepadNavRepeat makes the presses and repeats of one frame from that, and
// SubmitGamepadNav hands them to the next BeginFrame.
//
// What each press does (while SetGamepadNavEnabled(true)):
//   up / down / left / right  the focus moves to the nearest control in that direction (in the popup in front when one is
//                             open, else anywhere on the screen); the first press with nothing focused picks the top-left one.
//                             On a slider or a tree row with the focus, left / right step it, as the arrow keys do.
//   accept                    presses the focused control (as Space / Enter do); a text field takes the keyboard.
//   back                      what Escape does (closes the innermost menu or popup, lets go of a text field), and
//                             GamepadBackPressed() is true for the frame so the host can go back a page.
//   prevTab / nextTab         the first tab bar drawn this frame picks the tab before / after its chosen one; the host can
//                             read the step with GamepadTabStep() for its own page lists.
// With the setting off (the default) nothing changes: no submission is used and InvisibleButton stays out of the Tab order.
//
// Our own design; written from the OkayUI keyboard-focus code it extends (docs/ui/own_ui_toolkit.md section 35).

namespace OkayUI {

/// Which navigation inputs are held this frame (any controller; the host decides which buttons count).
struct GamepadNavHeld {
    bool up = false, down = false, left = false, right = false;
    bool accept = false, back = false, prevTab = false, nextTab = false;
};

/// This frame's presses (edges, and repeats for the four directions).
struct GamepadNav {
    bool up = false, down = false, left = false, right = false;
    bool accept = false, back = false, prevTab = false, nextTab = false;
    bool Any() const { return up || down || left || right || accept || back || prevTab || nextTab; }
};

/// Edges and key-repeat from held states: a direction fires when pressed, again after `firstDelay` seconds held, then
/// every `repeatEvery` seconds. Buttons fire once per press.
class GamepadNavRepeat {
public:
    float firstDelay = 0.40f, repeatEvery = 0.12f;
    GamepadNav Step(const GamepadNavHeld& h, double now) {
        GamepadNav o;
        o.up = Dir(0, h.up, now); o.down = Dir(1, h.down, now); o.left = Dir(2, h.left, now); o.right = Dir(3, h.right, now);
        o.accept = h.accept && !m_prev.accept; o.back = h.back && !m_prev.back;
        o.prevTab = h.prevTab && !m_prev.prevTab; o.nextTab = h.nextTab && !m_prev.nextTab;
        m_prev = h;
        return o;
    }
    void Reset() { *this = GamepadNavRepeat(); }
private:
    bool Dir(int i, bool held, double now) {
        if (!held) { m_down[i] = false; return false; }
        if (!m_down[i]) { m_down[i] = true; m_next[i] = now + firstDelay; return true; }
        if (now >= m_next[i]) { m_next[i] = now + repeatEvery; return true; }
        return false;
    }
    GamepadNavHeld m_prev;
    bool m_down[4] = {false, false, false, false};
    double m_next[4] = {0, 0, 0, 0};
};

/// Turn gamepad navigation on or off for the current context (off by default).
void SetGamepadNavEnabled(bool on);
bool GamepadNavEnabled();
/// This frame's presses, used by the next BeginFrame (ignored while navigation is off). A later call in the same frame
/// adds to the earlier one.
void SubmitGamepadNav(const GamepadNav& nav);
/// In the frame after a submission with `back`: true (the host goes back a page).
bool GamepadBackPressed();
/// -1 / +1 when prevTab / nextTab was pressed this frame and no tab bar has used it yet (0 otherwise). Reading it with
/// `consume` takes it, so a tab bar drawn later does not switch too.
int GamepadTabStep(bool consume = false);
/// The control the controller (or the keyboard) has focused, 0 for none. For tests and hosts.
int GamepadNavFocusId();

} // namespace OkayUI
