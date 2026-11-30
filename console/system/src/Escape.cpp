// OkayConsole system services: the escape holds (Escape.hpp). Our own code.
#include "okayconsole/system/Escape.hpp"

namespace okay::console::sys {

EscapeEvent EscapeDetector::Update(const EscapeInput& in, float dt) {
    const float h = settings.holdSeconds > 0.0f ? settings.holdSeconds : 3.0f;
    const bool guide = (in.padButtons >> kPadGuideBit) & 1u;
    const bool combo = settings.backStartCombo && ((in.padButtons >> kPadBackBit) & 1u) && ((in.padButtons >> kPadStartBit) & 1u);
    const bool esc = settings.keyboard && in.keyEscape;
    const okay::TapHold::Result g = guide_.Update(guide, dt, h);
    const okay::TapHold::Result c = combo_.Update(combo, dt, h);
    const okay::TapHold::Result e = esc_.Update(esc, dt, h);
    if (g == okay::TapHold::Hold || c == okay::TapHold::Hold || e == okay::TapHold::Hold) {
        // One escape per hold: the other holds that are running start again from a fresh press.
        if (g != okay::TapHold::Hold && guide_.down) guide_.fired = true;
        if (c != okay::TapHold::Hold && combo_.down) combo_.fired = true;
        if (e != okay::TapHold::Hold && esc_.down) esc_.fired = true;
        return EscapeEvent::ReturnToDesktop;
    }
    if (g == okay::TapHold::Tap && !combo) return EscapeEvent::GuideTap;   // a short Guide press; Back/Start taps are the UI's
    return EscapeEvent::None;
}

float EscapeDetector::Progress() const {
    const float h = settings.holdSeconds > 0.0f ? settings.holdSeconds : 3.0f;
    float p = guide_.Progress(h);
    if (combo_.Progress(h) > p) p = combo_.Progress(h);
    if (esc_.Progress(h) > p) p = esc_.Progress(h);
    return p;
}

}  // namespace okay::console::sys
