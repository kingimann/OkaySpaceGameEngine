#pragma once
// OkayConsole system services: the ways back to the Windows desktop that always work (docs/platform/okayconsole.md
// "System services"). OkayConsole is full screen on a TV, so the person must never be stuck in it:
//  - controller: hold Guide (the Xbox / PS / Home button) for holdSeconds; a short press is the guide panel (GuideTap).
//    Some pads lose Guide to the system (Steam, the Xbox Game Bar), so holding Back + Start (View + Menu) together does the
//    same;
//  - keyboard: hold Esc for holdSeconds (a short Esc is the UI's own "back").
// The caller passes the buttons of every pad OR-ed together (bit per okay::Input::PadButton, as OkayInput's pad state
// keeps them) and whether Esc is down, plus the frame time, so the tests drive it with fake time and fake pads. Each hold
// fires once. The timing is okay::TapHold (engine/include/okay/Input/TapHold.hpp). No threads (rule 21a). Our own code.
#include "okay/Input/TapHold.hpp"
#include <cstdint>

namespace okay::console::sys {

/// okay::Input::PadButton's numbers (engine/include/okay/Input/Input.hpp; the test checks they still match).
constexpr int kPadBackBit = 4, kPadStartBit = 5, kPadGuideBit = 16;

struct EscapeInput {
    std::uint32_t padButtons = 0;   ///< every pad's buttons OR-ed, bit per okay::Input::PadButton
    bool keyEscape = false;         ///< Esc is down
};
enum class EscapeEvent { None, GuideTap, ReturnToDesktop };

struct EscapeSettings {
    float holdSeconds = 3.0f;
    bool backStartCombo = true;   ///< Back + Start held together also returns to the desktop
    bool keyboard = true;         ///< holding Esc returns to the desktop
};

class EscapeDetector {
public:
    EscapeSettings settings;
    /// Feed once a frame. `dt` in seconds.
    EscapeEvent Update(const EscapeInput& in, float dt);
    /// 0..1: how far the longest running escape hold is (the UI draws a "keep holding" ring); 0 when none.
    float Progress() const;
    void Reset() { guide_.Reset(); combo_.Reset(); esc_.Reset(); }

private:
    okay::TapHold guide_, combo_, esc_;
};

}  // namespace okay::console::sys
