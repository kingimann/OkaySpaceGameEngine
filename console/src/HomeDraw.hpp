#pragma once
// OkayConsole's home screen drawn (HomeDraw.cpp) over its model (Home.hpp): the whole window, drawn with OkayUI through Dear
// ImGui's names, with the pictures and words console/main.cpp hands over in a Host. Read Home.hpp first.
#include "imgui.h"   // OkayUI's (okayui/probe)
#include "Home.hpp"
#include "okay/Input/DeviceModel.hpp"   // okay::GlyphStyle (the button pictures of the connected pad's family)

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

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
    /// Something above the screen takes every press (the on-screen keyboard): Draw reads no keys, pad or mouse.
    bool modal = false;
    /// A page section (Store, Friends, Messages; Pages.hpp) drawn into `area` (screen pixels); `focused` = its body has the
    /// focus (not the tabs, no menu open). Returns nothing; the host steps the page itself on Cmd::Page.
    std::function<void(ImDrawList*, const Layout& lo, ImVec2 origin, bool focused)> drawPage;
    /// The hints while a page's body has the focus (A first). Empty: the usual ones.
    struct PageHint { std::vector<int> pad; std::vector<std::string> keys; std::string words; };
    std::vector<PageHint> pageHints;
    okay::GlyphStyle padStyle = okay::GlyphStyle::Generic;
};

// ---- The drawing kit the home screen and the pages share (PagesDraw.cpp) ----
/// An eased step from `now` toward `target` (rate per second).
inline float Ease(float now, float target, float dt, float rate) {
    const float t = now + (target - now) * std::min(1.0f, dt * rate);
    return std::fabs(t - target) < 0.002f ? target : t;
}
/// Text at a pixel size: the window font scaled (as the launcher's pages do it), shortened to maxW when given.
struct Pen {
    float base = 17.0f;
    void Size(float px) const { ImGui::SetWindowFontScale(px / base); }
    float Width(const std::string& s, float px) const { Size(px); return ImGui::CalcTextSize(s.c_str()).x; }
    void Text(ImDrawList* dl, float px, ImVec2 p, ImU32 col, const std::string& s, float maxW = 0.0f) const;
};
inline ImVec2 P(const L::Rect& r) { return ImVec2(r.x, r.y); }
inline ImVec2 Q(const L::Rect& r) { return ImVec2(r.R(), r.B()); }
inline L::Rect Off(const L::Rect& r, ImVec2 o) { return L::Rect{r.x + o.x, r.y + o.y, r.w, r.h}; }
inline L::Rect Grow(const L::Rect& r, float d) { return L::Rect{r.x - d, r.y - d, r.w + 2 * d, r.h + 2 * d}; }
/// The focus ring: a bright outline with a soft accent halo, `d` outside the box.
void Ring(ImDrawList* dl, const L::Rect& r, float d, float rounding, float thick, const ImVec4& accent);
/// Text on an accent fill: white on a dark accent, the deep surface colour on a light one.
ImU32 OnAccent(const ImVec4& acc);

/// Draw console mode over the whole main viewport for this frame and take this frame's input: `pad` from the controllers
/// (OkayUI::GamepadNavRepeat plus Start and Y), the keyboard and mouse read here. Returns what the launcher should do.
Command Draw(Model& m, const Host& host, const Input& pad);
/// Forget the animations (the next Draw starts settled: no slide, no fade).
void ResetAnimations();

}  // namespace okay::console
