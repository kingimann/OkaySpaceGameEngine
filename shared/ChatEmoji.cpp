// The chat's own emoji drawings and the reaction palette (ChatEmoji.hpp). Moved out of launcher/ChatText.cpp unchanged.
#include "ChatEmoji.hpp"

#include <cmath>

namespace okaychat {

int ReactionEmojiId(const std::string& key) {
    for (const auto& r : kReactions) if (key == r.key) return r.id;
    return 3;   // default to the heart glyph for unknown keys
}

// Draw emoji `id` centered at `c`, fitting a box of side `s`.
// theme-allow-begin: an illustration (emoji glyphs), the same in every theme
void DrawEmoji(ImDrawList* dl, ImVec2 c, float s, int id) {
    float r = s * 0.46f;
    ImU32 face = IM_COL32(245, 200, 70, 255), dark = IM_COL32(60, 48, 20, 255), white = IM_COL32(250,250,250,255);
    auto eyes = [&](float ey, float er){ dl->AddCircleFilled(ImVec2(c.x-r*0.34f,c.y+ey), er, dark, 10);
                                         dl->AddCircleFilled(ImVec2(c.x+r*0.34f,c.y+ey), er, dark, 10); };
    auto mouthArc = [&](ImVec2 ctr, float rad, float a0, float a1){
        dl->PathClear(); dl->PathArcTo(ctr, rad, a0, a1, 16); dl->PathStroke(dark, 0, 2.2f); };
    const float PI = 3.14159265f;
    if (id == kEmojiUnknown) {   // neutral tile: "an emoji was here"
        dl->AddRectFilled(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), IM_COL32(255, 255, 255, 30), r * 0.45f);
        dl->AddCircleFilled(ImVec2(c.x - r * 0.32f, c.y - r * 0.12f), r * 0.11f, IM_COL32(255, 255, 255, 120), 8);
        dl->AddCircleFilled(ImVec2(c.x + r * 0.32f, c.y - r * 0.12f), r * 0.11f, IM_COL32(255, 255, 255, 120), 8);
        dl->AddLine(ImVec2(c.x - r * 0.3f, c.y + r * 0.35f), ImVec2(c.x + r * 0.3f, c.y + r * 0.35f), IM_COL32(255, 255, 255, 120), 1.5f);
        return;
    }
    switch (id) {
        case 0: // smile
            dl->AddCircleFilled(c, r, face, 24); eyes(-r*0.18f, r*0.10f);
            mouthArc(ImVec2(c.x, c.y - r*0.05f), r*0.42f, 0.18f*PI, 0.82f*PI); break;
        case 1: // grin (open smile w/ teeth)
            dl->AddCircleFilled(c, r, face, 24); eyes(-r*0.2f, r*0.10f);
            dl->PathClear(); dl->PathArcTo(ImVec2(c.x,c.y+r*0.02f), r*0.5f, 0.1f*PI, 0.9f*PI, 20); dl->PathFillConvex(dark);
            dl->AddRectFilled(ImVec2(c.x-r*0.4f,c.y+r*0.08f), ImVec2(c.x+r*0.4f,c.y+r*0.2f), white); break;
        case 2: // sad
            dl->AddCircleFilled(c, r, face, 24); eyes(-r*0.18f, r*0.10f);
            mouthArc(ImVec2(c.x, c.y + r*0.55f), r*0.42f, 1.18f*PI, 1.82f*PI); break;
        case 3: { // heart
            ImU32 red = IM_COL32(232, 72, 92, 255);
            dl->AddCircleFilled(ImVec2(c.x-r*0.28f, c.y-r*0.12f), r*0.34f, red, 16);
            dl->AddCircleFilled(ImVec2(c.x+r*0.28f, c.y-r*0.12f), r*0.34f, red, 16);
            dl->AddTriangleFilled(ImVec2(c.x-r*0.58f,c.y+r*0.02f), ImVec2(c.x+r*0.58f,c.y+r*0.02f), ImVec2(c.x,c.y+r*0.62f), red); break; }
        case 4: { // fire
            dl->AddTriangleFilled(ImVec2(c.x,c.y-r*0.7f), ImVec2(c.x-r*0.5f,c.y+r*0.5f), ImVec2(c.x+r*0.5f,c.y+r*0.5f), IM_COL32(236,120,40,255));
            dl->AddTriangleFilled(ImVec2(c.x,c.y-r*0.1f), ImVec2(c.x-r*0.26f,c.y+r*0.5f), ImVec2(c.x+r*0.26f,c.y+r*0.5f), IM_COL32(250,210,70,255)); break; }
        case 5: { // star
            ImU32 gold = IM_COL32(245, 205, 80, 255); ImVec2 p[10];
            for (int k=0;k<10;++k){ float a=-PI/2+k*PI/5; float rr=(k%2==0)?r:r*0.42f; p[k]=ImVec2(c.x+std::cos(a)*rr,c.y+std::sin(a)*rr);}
            dl->AddConcavePolyFilled(p, 10, gold); break; }   // one outline: no seams between its points
        case 6: // laugh (grin + closed happy eyes)
            dl->AddCircleFilled(c, r, face, 24);
            mouthArc(ImVec2(c.x-r*0.34f, c.y-r*0.05f), r*0.18f, 1.1f*PI, 1.9f*PI);
            mouthArc(ImVec2(c.x+r*0.34f, c.y-r*0.05f), r*0.18f, 1.1f*PI, 1.9f*PI);
            dl->PathClear(); dl->PathArcTo(ImVec2(c.x,c.y+r*0.05f), r*0.5f, 0.08f*PI, 0.92f*PI, 20); dl->PathFillConvex(dark); break;
        case 7: // wow (o mouth)
            dl->AddCircleFilled(c, r, face, 24); eyes(-r*0.2f, r*0.12f);
            dl->AddCircleFilled(ImVec2(c.x, c.y+r*0.32f), r*0.2f, dark, 14); break;
        case 8: // cool (sunglasses)
            dl->AddCircleFilled(c, r, face, 24);
            dl->AddRectFilled(ImVec2(c.x-r*0.6f,c.y-r*0.28f), ImVec2(c.x-r*0.08f,c.y+r*0.02f), dark, 2);
            dl->AddRectFilled(ImVec2(c.x+r*0.08f,c.y-r*0.28f), ImVec2(c.x+r*0.6f,c.y+r*0.02f), dark, 2);
            dl->AddLine(ImVec2(c.x-r*0.08f,c.y-r*0.16f), ImVec2(c.x+r*0.08f,c.y-r*0.16f), dark, 2.0f);
            mouthArc(ImVec2(c.x, c.y + r*0.02f), r*0.36f, 0.18f*PI, 0.82f*PI); break;
        case 9: { // thumbs up
            ImU32 sk = IM_COL32(240, 196, 120, 255);
            dl->AddRectFilled(ImVec2(c.x-r*0.1f,c.y-r*0.6f), ImVec2(c.x+r*0.32f,c.y+r*0.05f), sk, r*0.12f); // thumb
            dl->AddRectFilled(ImVec2(c.x-r*0.5f,c.y-r*0.05f), ImVec2(c.x+r*0.5f,c.y+r*0.6f), sk, r*0.14f);  // fist
            break; }
        default: break;
    }
}
// theme-allow-end

// A heart centered at c with lobe-radius ~r, in an arbitrary color (used for
// the like toggle, where the color conveys liked/not-liked state).
void DrawHeart(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    dl->AddCircleFilled(ImVec2(c.x - r*0.45f, c.y - r*0.2f), r*0.55f, col, 14);
    dl->AddCircleFilled(ImVec2(c.x + r*0.45f, c.y - r*0.2f), r*0.55f, col, 14);
    dl->AddTriangleFilled(ImVec2(c.x - r*0.95f, c.y + r*0.05f), ImVec2(c.x + r*0.95f, c.y + r*0.05f), ImVec2(c.x, c.y + r), col);
}

}  // namespace okaychat
