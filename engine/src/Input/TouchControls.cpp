#include "okay/Components/TouchControls.hpp"
#include "okay/Components/UIElement.hpp"
#include "okay/Input/Gestures.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/InputLogic.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include <string>
#include <vector>

// Which control holds which finger and what each one reads is decided in okay/Input/InputLogic.hpp (TouchSample: in
// OkayScript in an engine built with OKAY_OKAYSCRIPT_INPUT, okayscript/engine/input/input.okay). This file walks the scene,
// hands it each control's zone and state, writes the results back, and tells the action map and the gesture reader.
namespace okay {
namespace {

using inputlogic::TouchControlState;

bool Usable(GameObject* go) {
    return go && go->active && !UIHidden(go);
}

void EnsureAction(const std::string& name, bool direction) {
    if (name.empty() || InputActions::Has(name)) return;
    InputActions::Define(name, {}, direction);
}

// A control's fields in and out of the plain state the decision reads.
template <class T>
TouchControlState StateOf(T* c, int kind, bool hidden) {
    TouchControlState s{};
    const Vec2 o = TouchControlOrigin(c->anchor, c->position, c->size);
    s.fingerId = c->fingerId;
    s.originX = o.x; s.originY = o.y; s.sizeX = c->size.x; s.sizeY = c->size.y;
    s.kind = kind;
    s.hidden = hidden;
    s.tracking = c->tracking; s.hasFinger = c->hasFinger; s.mouseHeld = c->mouseHeld;
    return s;
}
void Back(TouchButton* b, const TouchControlState& s) {
    b->fingerId = s.fingerId; b->tracking = s.tracking; b->hasFinger = s.hasFinger; b->mouseHeld = s.mouseHeld; b->pressed = s.pressed;
}
void Back(TouchDPad* d, const TouchControlState& s) {
    d->fingerId = s.fingerId; d->tracking = s.tracking; d->hasFinger = s.hasFinger; d->mouseHeld = s.mouseHeld;
    d->value = {s.valueX, s.valueY};
}
void Back(VirtualJoystick* j, const TouchControlState& s) {
    j->fingerId = s.fingerId; j->tracking = s.tracking; j->hasFinger = s.hasFinger; j->mouseHeld = s.mouseHeld;
    j->value = {s.valueX, s.valueY};
    j->knob = {s.knobX, s.knobY};
    j->floatCenter = {s.floatX, s.floatY};
}

} // namespace

void TouchControls::ReleaseAll(Scene& scene) {
    for (const auto& up : scene.Objects()) {
        if (!up) continue;
        if (auto* j = up->GetComponent<VirtualJoystick>()) j->Release();
        if (auto* d = up->GetComponent<TouchDPad>()) d->Release();
        if (auto* b = up->GetComponent<TouchButton>()) b->Release();
    }
}

void TouchControls::Sample(Scene& scene) {
    InputActions::ClearContributions();
    TouchClaims::Clear();

    // Scratch lists kept between frames (cleared, not freed), so a frame allocates nothing once they have grown.
    struct Scratch {
        std::vector<inputlogic::TouchFinger> fingers;
        std::vector<TouchButton*> buttons;
        std::vector<TouchDPad*> pads;
        std::vector<VirtualJoystick*> sticks;
        std::vector<TouchControlState> states;
        std::vector<long long> used, claims;
    };
    static thread_local Scratch scratch;
    std::vector<inputlogic::TouchFinger>& fingers = scratch.fingers;
    std::vector<TouchButton*>& buttons = scratch.buttons;
    std::vector<TouchDPad*>& pads = scratch.pads;
    std::vector<VirtualJoystick*>& sticks = scratch.sticks;
    std::vector<TouchControlState>& states = scratch.states;
    fingers.clear(); buttons.clear(); pads.clear(); sticks.clear(); states.clear();
    for (int i = 0; i < Input::TouchCount(); ++i) {
        const Input::Touch& t = Input::GetTouch(i);
        inputlogic::TouchFinger f{};
        f.id = t.id;
        f.x = t.position.x;
        f.y = t.position.y;
        f.began = t.phase == Input::Touch::Phase::Began;
        f.ended = t.phase == Input::Touch::Phase::Ended;
        fingers.push_back(f);
    }
    inputlogic::TouchPointer pointer{};
    const Vec2 mouse = Input::MousePosition();
    pointer.x = mouse.x;
    pointer.y = mouse.y;
    pointer.down = Input::GetMouseButton(0);
    pointer.pressed = Input::GetMouseButtonDown(0);
    // The first finger also becomes the mouse. Driving both would press twice.
    pointer.isTouch = Input::PointerIsTouch();

    // Every control in the order they are read: buttons, then pads, then sticks, each in scene order.
    auto hidden = [](GameObject* go, bool shows) { return !Usable(go) || !shows; };
    for (const auto& up : scene.Objects())
        if (auto* b = up->GetComponent<TouchButton>()) {
            buttons.push_back(b);
            states.push_back(StateOf(b, inputlogic::kTouchButton, hidden(up.get(), b->Shows())));
        }
    for (const auto& up : scene.Objects())
        if (auto* d = up->GetComponent<TouchDPad>()) {
            pads.push_back(d);
            TouchControlState s = StateOf(d, inputlogic::kTouchDPad, hidden(up.get(), d->Shows()));
            s.valueX = d->value.x; s.valueY = d->value.y;
            s.deadZone = d->deadZone;
            s.diagonals = d->diagonals;
            states.push_back(s);
        }
    for (const auto& up : scene.Objects())
        if (auto* j = up->GetComponent<VirtualJoystick>()) {
            sticks.push_back(j);
            TouchControlState s = StateOf(j, inputlogic::kTouchStick, hidden(up.get(), j->Shows()));
            s.valueX = j->value.x; s.valueY = j->value.y;
            s.knobX = j->knob.x; s.knobY = j->knob.y;
            s.floatX = j->floatCenter.x; s.floatY = j->floatCenter.y;
            s.deadZone = j->deadZone;
            s.floating = j->floating;
            states.push_back(s);
        }
    if (states.empty()) return;

    std::vector<long long>& used = scratch.used;
    std::vector<long long>& claims = scratch.claims;
    if (used.size() < 2 * states.size()) { used.resize(2 * states.size()); claims.resize(2 * states.size()); }
    const long long nClaims = inputlogic::TouchSample(fingers.data(), (long long)fingers.size(), states.data(),
                                                      (long long)states.size(), pointer, used.data(), claims.data());
    // A finger on a control is not also a swipe or a pinch (the lift too, so leaving a stick is not a tap).
    for (long long i = 0; i < nClaims; ++i) TouchClaims::Claim(claims[(size_t)i]);

    size_t at = 0;
    for (TouchButton* b : buttons) {
        Back(b, states[at++]);
        if (b->pressed && !b->action.empty()) {
            EnsureAction(b->action, false);
            InputActions::Contribute(b->action, 1.0f);
        }
    }
    for (TouchDPad* d : pads) {
        Back(d, states[at++]);
        if ((d->value.x != 0.0f || d->value.y != 0.0f) && !d->action.empty()) {
            EnsureAction(d->action, true);
            InputActions::ContributeVector(d->action, d->value);
        }
    }
    for (VirtualJoystick* j : sticks) {
        Back(j, states[at++]);
        if ((j->value.x != 0.0f || j->value.y != 0.0f) && !j->action.empty()) {
            EnsureAction(j->action, true);
            InputActions::ContributeVector(j->action, j->value);
        }
    }
}

} // namespace okay
