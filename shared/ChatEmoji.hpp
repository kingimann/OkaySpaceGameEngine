#pragma once
// The emoji the chat draws itself (the shipped font has no emoji glyphs): small vector drawings keyed by a number, and the
// quick-reaction palette (the short keys stored in message_reactions.emoji and the drawing each one shows). Moved out of
// launcher/ChatText.cpp (2026-12-02) so the launcher and the Engine C interface (okay_ui_emoji, the Rust app's reactions)
// draw the same ones; our own drawings. Drawing through Dear ImGui's names (OkayUI's imgui.h first on the include path).
#include "imgui.h"
#include <string>

namespace okaychat {

static constexpr int kEmojiUnknown = 99;   // a Unicode emoji we have no drawing for: a neutral tile

// The quick-reaction palette (Messenger/Telegram-style): a short key stored in
// message_reactions.emoji, paired with the drawable emoji id it renders as.
struct ReactionDef { const char* key; int id; };
static const ReactionDef kReactions[] = {
    {"heart", 3}, {"thumbsup", 9}, {"laugh", 6}, {"wow", 7}, {"sad", 2}, {"fire", 4},
};

/// The drawing of a reaction key (the heart for a key it does not know).
int ReactionEmojiId(const std::string& key);
/// Emoji `id` (0 smile, 1 grin, 2 sad, 3 heart, 4 fire, 5 star, 6 laugh, 7 wow, 8 cool, 9 thumbs up, kEmojiUnknown a tile)
/// centred at `c` in a box of side `s`.
void DrawEmoji(ImDrawList* dl, ImVec2 c, float s, int id);
/// A heart centred at `c` with lobe radius about `r`, in any colour (a like toggle).
void DrawHeart(ImDrawList* dl, ImVec2 c, float r, ImU32 col);

}  // namespace okaychat
