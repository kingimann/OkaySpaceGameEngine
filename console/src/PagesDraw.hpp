#pragma once
// OkayConsole's Friends, Messages and Store pages, the on-screen keyboard and the toasts, drawn (PagesDraw.cpp) over their
// models (Pages.hpp, shared/OnScreenKeyboard.hpp). Called from the home screen's drawing (HomeDraw.hpp Host::drawPage) and,
// for the keyboard and the toasts, after it in windows of their own above it. A click returns what A would have done.
#include <cstdint>
#include "HomeDraw.hpp"
#include "Pages.hpp"
#include "OnScreenKeyboard.hpp"   // shared/: the controller's keyboard

#include <functional>
#include <string>

namespace okay::console {

/// What the pages need from the program: the accent, the clock (unix seconds) and the button pictures' family.
struct PageStyle {
    ImVec4 accent;
    std::int64_t now = 0;
    bool padActive = false;
    okay::GlyphStyle padStyle = okay::GlyphStyle::Generic;
};

PageResult DrawFriends(ImDrawList* dl, const Layout& lo, ImVec2 o, FriendsPage& page, const PageStyle& st, bool focused);
PageResult DrawMessages(ImDrawList* dl, const Layout& lo, ImVec2 o, MessagesPage& page, const PageStyle& st, bool focused);
/// Also sets the grid's columns on the page (StorePage::SetColumns).
PageResult DrawStore(ImDrawList* dl, const Layout& lo, ImVec2 o, StorePage& page, const PageStyle& st, bool focused);

/// The keyboard over the lower part of the screen, in a window of its own. Returns what a click on a key did.
okaykb::PadResult DrawKeyboard(okaykb::PadKeyboard& kb, const Layout& lo, const PageStyle& st);
/// One toast at the top right: `t` 0..1 how far it is through its time (it slides in, stays, fades out).
void DrawToast(const Layout& lo, const std::string& title, const std::string& body, float t, const PageStyle& st);

/// The loading screen (Loading.hpp) over the whole window: the OkaySpace mark (okay::SplashCube, the splash's) breathing
/// gently, the status words of the step running now (or the summary at the end), the bar of finished work, and a line under
/// it ("Any button skips"). `opacity` fades it into Home; `timeSec` drives the animation.
void DrawLoading(const Layout& lo, const std::string& status, float progress, float opacity, double timeSec, const PageStyle& st,
                 const std::string& footer);
/// "Starting <game>..." / "Welcome back" over the whole window: the game's cover (`drawArt`, the home screen's) behind, the
/// words and a small spinner. `opacity` fades it.
void DrawGameStart(const Layout& lo, const Tile& game, const std::string& words, float opacity, double timeSec, const PageStyle& st,
                   const std::function<void(ImDrawList*, const Tile&, ImVec2, ImVec2, float, bool)>& drawArt);

/// "just now", "5 minutes ago", "2 hours ago", "3 days ago".
std::string AgoText(std::int64_t when, std::int64_t now);

}  // namespace okay::console
