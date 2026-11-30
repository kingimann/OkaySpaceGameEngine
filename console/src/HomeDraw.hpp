#pragma once
// OkayConsole's home screen drawn (HomeDraw.cpp) over its model (Home.hpp): the whole window, drawn with OkayUI through Dear
// ImGui's names, with the pictures and words console/main.cpp hands over in a Host. Read Home.hpp first.
#include "imgui.h"   // OkayUI's (okayui/probe)
#include "Home.hpp"
#include "okay/Input/DeviceModel.hpp"   // okay::GlyphStyle (the button pictures of the connected pad's family)

#include <functional>
#include <string>

namespace okay::console {

struct Host {
    /// A tile's picture filling a..b (the cover art, else the launcher's own placeholder art; a friend's picture; a setting's icon).
    /// `background`: the big picture behind the whole screen (no rounding).
    std::function<void(ImDrawList*, const Tile&, ImVec2 a, ImVec2 b, float rounding, bool background)> drawArt;
    /// The signed-in person's round picture centred on c, d across (null: their initial on a disc).
    std::function<void(ImDrawList*, ImVec2 c, float d)> drawProfile;
    /// A card's small round picture (a friend's) centred on c, d across; null or false: the card draws its own mark.
    std::function<bool(ImDrawList*, const Card&, ImVec2 c, float d)> drawCardPicture;
    std::string userName;    ///< "" = not signed in
    std::string clock;       ///< "14:05"
    ImVec4 accent;           ///< the launcher's accent colour (Settings > Appearance)
    float uiScale = 1.0f;
    float textScale = 1.0f;  ///< Settings > Display > Text size
    std::string libraryNote; ///< the Library's order and filter in words ("Recently played  ·  All games")
    int unread = 0;          ///< notifications not read yet (a pill in the top bar)
    float escapeProgress = 0.0f;   ///< 0..1 while Guide / Back + Start / Esc is held to return to the desktop (console/system EscapeDetector)
    bool padActive = false;  ///< a controller was used last: hints show its buttons, else the keyboard's keys
    okay::GlyphStyle padStyle = okay::GlyphStyle::Generic;
};

/// Draw console mode over the whole main viewport for this frame and take this frame's input: `pad` from the controllers
/// (OkayUI::GamepadNavRepeat plus Start and Y), the keyboard and mouse read here. Returns what the launcher should do.
Command Draw(Model& m, const Host& host, const Input& pad);
/// Forget the animations (the next Draw starts settled: no slide, no fade).
void ResetAnimations();

}  // namespace okay::console
