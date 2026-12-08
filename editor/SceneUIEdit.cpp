// UI overlay and UI widget editing in the Scene view (SceneUIEdit.hpp): text drawing (bitmap and TTF), anchor pips
// and handles, the loading-screen preview, the game UI drawn over the Scene and Game views, the world-space UI
// projector, align / distribute and the widget picking, dragging and resizing. Moved out of main.cpp unchanged
// (docs/engine/modularization_plan.md Part B, move 8): only the includes, the namespace lines and the linkage of
// the names main.cpp still uses differ.
#include "EditorCommon.hpp"
#include "SceneUIEdit.hpp"
#include "MainShared.hpp"          // the UI editor's state, g_sdlRenderer, the item icon and tooltip helpers (main.cpp)
#include "UIPreviewPainter.hpp"    // UIPreviewPainter, PreviewFontAtlas
#include "okay/UI/UIRenderer.hpp"  // RenderSceneUI
#include "LevelTools.hpp"          // LevelEditorProjection
#include "TimelineWindow.hpp"      // TimelinePreviewOverlay

namespace oked {

// A TTF font's glyph atlas as an SDL texture for the editor's ImGui draw lists
// (uploaded again when the font bakes new characters). nullptr if it can't be created.
static okay::ui2d::Tex TtfAtlasTexture(okay::TtfFont* f) {
    return oked::PreviewFontAtlas(g_sdlRenderer, f);
}

// Draw a string with a TTF font into an ImGui draw list (a textured quad per glyph,
// tinted by `col`). Shares the font-pixel space of the bitmap path so callers don't
// special-case sizing. Gradient is approximated as the flat top color.
static void DrawTtfText(ImDrawList* dl, okay::TtfFont* f, okay::ui2d::Tex tex,
                        const std::string& text, float ox, float oy, float px,
                        ImU32 col, float letterSp, float lineSp, bool italic) {
    const float s = px * (float)okay::Font8x8::Height / f->BakeHeight(); // screen px per atlas px
    const float aw = (float)f->Atlas().Width(), ah = (float)f->Atlas().Height();
    const float baseline = f->Ascent((float)okay::Font8x8::Height) * px; // top -> baseline, screen px
    const float slant = italic ? 0.30f : 0.0f;
    float penX = ox, penY = oy;
    const char* p = text.c_str();
    const char* const end = p + text.size();
    while (p < end) {   // UTF-8: accented letters, Cyrillic, CJK... (DrawBitmapText baked them)
        const std::uint32_t cp = okay::utf8::Next(p, end);
        if (cp == '\n') { penY += f->LineHeight((float)okay::Font8x8::Height) * px + lineSp * px; penX = ox; continue; }
        const okay::TtfFont::Glyph* g = f->GlyphFor(cp);
        if (!g) { penX += px * 4.0f; continue; }
        int gw = g->x1 - g->x0, gh = g->y1 - g->y0;
        if (gw > 0 && gh > 0) {
            float x0 = penX + g->xoff * s, y0 = penY + baseline + g->yoff * s;
            float x1 = x0 + gw * s, y1 = y0 + gh * s;
            ImVec2 uv0(g->x0 / aw, g->y0 / ah), uv1(g->x1 / aw, g->y1 / ah);
            float sh0 = (penY + baseline - y0) * slant, sh1 = (penY + baseline - y1) * slant; // shear by height above baseline
            dl->AddImageQuad((ImTextureID)tex,
                ImVec2(x0 + sh0, y0), ImVec2(x1 + sh0, y0), ImVec2(x1 + sh1, y1), ImVec2(x0 + sh1, y1),
                uv0, ImVec2(uv1.x, uv0.y), uv1, ImVec2(uv0.x, uv1.y), col);
        }
        penX += g->xadvance * s + letterSp * px;
    }
}

// Scene-wide default UI font: when a text/widget draw passes no explicit font,
// DrawBitmapText falls back to this. Set for the duration of the UI pass (from
// Scene::uiFont) and cleared after, so it only affects game UI, not editor chrome.
okay::TtfFont* g_uiDefaultFont = nullptr;

// Draw a string with the engine's 8x8 bitmap font into an ImGui draw list, so
// the editor viewport shows the same text the built game will (HUDs, labels).
// When `ttf` is a loaded font, the TTF atlas is used instead (same sizing).
void DrawBitmapText(ImDrawList* dl, const std::string& text, float ox, float oy,
                    float px, ImU32 col, float letterSp, float lineSp,
                    bool italic, bool gradient, ImU32 col2,
                    okay::TtfFont* ttf) {
    if (!ttf) ttf = g_uiDefaultFont;   // scene-wide default UI font (set during the UI pass)
    ttf = okay::FontForText(ttf, text);   // one with every character of the text (a language's letters)
    // A smooth font scales below one font pixel (a phone preview, a small window), so
    // text keeps its size relative to its box; only the 8x8 pixel font needs >= 1.
    if (px < 0.15f) px = 0.15f;
    if (ttf && ttf->Valid()) {
        ttf->Prepare(text);   // bake new characters before the atlas is uploaded
        if (okay::ui2d::Tex tex = TtfAtlasTexture(ttf)) {
            DrawTtfText(dl, ttf, tex, text, ox, oy, px, col, letterSp, lineSp, italic);
            return;
        }
    }
    if (px < 1.0f) px = 1.0f;
    const float slant = italic ? 0.30f : 0.0f;
    int ca = (col >> IM_COL32_A_SHIFT) & 0xFF, cr = (col >> IM_COL32_R_SHIFT) & 0xFF;
    int cg = (col >> IM_COL32_G_SHIFT) & 0xFF, cb = (col >> IM_COL32_B_SHIFT) & 0xFF;
    int ba = (col2 >> IM_COL32_A_SHIFT) & 0xFF, br = (col2 >> IM_COL32_R_SHIFT) & 0xFF;
    int bg = (col2 >> IM_COL32_G_SHIFT) & 0xFF, bb = (col2 >> IM_COL32_B_SHIFT) & 0xFF;
    float cx = ox;
    const char* p = text.c_str();
    const char* const end = p + text.size();
    while (p < end) {
        const std::uint32_t cp = okay::utf8::Next(p, end);
        if (cp == '\n') { oy += (Font8x8::Height + 1 + lineSp) * px; cx = ox; continue; }
        const char ch = cp < 128 ? (char)cp : ' ';   // the 8x8 font has ASCII only: other characters leave a gap
        for (int y = 0; y < Font8x8::Height; ++y) {
            ImU32 rc = col;
            if (gradient) {
                float t = (float)y / (float)(Font8x8::Height - 1);
                rc = IM_COL32((int)(cr + (br - cr) * t), (int)(cg + (bg - cg) * t),
                              (int)(cb + (bb - cb) * t), (int)(ca + (ba - ca) * t));
            }
            float sx = (Font8x8::Height - 1 - y) * slant * px;
            for (int x = 0; x < Font8x8::Width; ++x)
                if (Font8x8::Pixel(ch, x, y))
                    dl->AddRectFilled(ImVec2(cx + x * px + sx, oy + y * px),
                                      ImVec2(cx + (x + 1) * px + sx, oy + (y + 1) * px), rc);
        }
        cx += (Font8x8::Width + 1 + letterSp) * px;
    }
}

// The 8 resize handles of a screen rect, in order:
// 0=TL 1=T(op) 2=TR 3=R(ight) 4=BR 5=B(ottom) 6=BL 7=L(eft).
void UIHandlePositions(ImVec2 a, ImVec2 b, ImVec2 out[8]) {
    float mx = (a.x + b.x) * 0.5f, my = (a.y + b.y) * 0.5f;
    out[0] = ImVec2(a.x, a.y); out[1] = ImVec2(mx, a.y); out[2] = ImVec2(b.x, a.y);
    out[3] = ImVec2(b.x, my);  out[4] = ImVec2(b.x, b.y); out[5] = ImVec2(mx, b.y);
    out[6] = ImVec2(a.x, b.y); out[7] = ImVec2(a.x, my);
}

// The 9 anchor-pip positions on a rect, row-major (TL,T,TR, L,C,R, BL,B,BR) —
// matching UIAnchor's index order — for the Scene-view anchor handles.
static void UIAnchorPips(ImVec2 a, ImVec2 b, ImVec2 out[9]) {
    float xs[3] = {a.x, (a.x + b.x) * 0.5f, b.x};
    float ys[3] = {a.y, (a.y + b.y) * 0.5f, b.y};
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) out[row * 3 + col] = ImVec2(xs[col], ys[row]);
}

// The screen rect (canvas-local + canvasPos applied) a widget anchors WITHIN: its
// owning UI parent if any, else the whole canvas. Used to place the anchor pips.
static void UIAnchorRefRect(GameObject* go, ImVec2 canvasPos, ImVec2 canvasSize,
                            ImVec2& a, ImVec2& b) {
    if (GameObject* par = OwningUIParent(go)) {
        Vec2 po, ps;
        if (GetUIScreenRect(par, canvasSize.x, canvasSize.y, po, ps)) {
            a = ImVec2(canvasPos.x + po.x, canvasPos.y + po.y);
            b = ImVec2(a.x + ps.x, a.y + ps.y);
            return;
        }
    }
    a = canvasPos;
    b = ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y);
}

// The camera to frame the Game view through: the scene's main camera if one is
// active (set on Play), else the first Camera component found (edit mode).
Camera* SceneCamera(Scene& s) {
    // The same choice the game makes (okay::PickRenderCamera): the main camera
    // while it can render, else the best active one — and never a dangling pointer
    // to a deleted camera (that made the Game view go black).
    std::vector<Camera*> cams;
    for (const auto& go : s.Objects())
        if (auto* c = go->GetComponent<Camera>()) cams.push_back(c);
    s.mainCamera = okay::PickRenderCamera(s.mainCamera, cams);
    return s.mainCamera;
}
// Draw a LoadingScreen in the Game view: the same commands the built player draws
// (okay::BuildLoadingScreen), so every layout previews exactly.
// Draw an overlay's command list (a loading screen, a cutscene's fade and
// subtitle) into the rect at `pos`: the same list the built player draws.
static void DrawOverlayCmds(ImDrawList* dl, const std::vector<okay::LoadingDrawCmd>& cmds, ImVec2 pos, ImVec2 size) {
    using K = okay::LoadingDrawCmd::Kind;
    auto col = [](const okay::Color& c, float a) {
        return IM_COL32((int)(c.r * 255), (int)(c.g * 255), (int)(c.b * 255),
                        (int)(std::clamp(a * c.a, 0.0f, 1.0f) * 255));
    };
    dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);
    for (const okay::LoadingDrawCmd& d : cmds) {
        const ImVec2 p0(pos.x + d.x, pos.y + d.y), p1(pos.x + d.x + d.w, pos.y + d.y + d.h);
        switch (d.kind) {
        case K::Rect:     dl->AddRectFilled(p0, p1, col(d.color, d.alpha), d.radius); break;
        case K::Gradient: dl->AddRectFilledMultiColor(p0, p1, col(d.color, d.alpha), col(d.color, d.alpha),
                                                      col(d.color2, d.alpha), col(d.color2, d.alpha)); break;
        case K::Outline:  dl->AddRect(p0, p1, col(d.color, d.alpha), d.radius); break;
        case K::Image:
            if (okay::ui2d::Tex tex = GetThumb(d.text))
                dl->AddImage((ImTextureID)tex, p0, p1, ImVec2(d.u0, d.v0), ImVec2(d.u1, d.v1),
                             IM_COL32(255, 255, 255, (int)(std::clamp(d.alpha, 0.0f, 1.0f) * 255)));
            break;
        case K::Text: {
            ImFont* f = ImGui::GetFont();
            const float fs = d.h / 0.72f;   // the 8x8 font's text height is about a cap height
            const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, d.text.c_str());
            const float x = d.align == 1 ? d.x - ts.x * 0.5f : d.align == 2 ? d.x - ts.x : d.x;
            dl->AddText(f, fs, ImVec2(pos.x + x, pos.y + d.y - fs * 0.12f), col(d.color, d.alpha), d.text.c_str());
            break;
        }
        case K::Circle: dl->AddCircleFilled(ImVec2(pos.x + d.x, pos.y + d.y), d.w, col(d.color, d.alpha)); break;
        case K::Line:   dl->AddLine(ImVec2(pos.x + d.x, pos.y + d.y), ImVec2(pos.x + d.w, pos.y + d.h), col(d.color, d.alpha), d.radius); break;
        case K::Arc: {
            const float span = std::fabs(d.u1 - d.u0);
            const int segs = std::max(8, (int)(span / 6.2831853f * 64.0f));
            dl->PathArcTo(ImVec2(pos.x + d.x, pos.y + d.y), d.w, d.u0, d.u1, segs);
            dl->PathStroke(col(d.color, d.alpha), span >= 6.28f ? ImDrawFlags_Closed : 0, d.radius);
            break;
        }
        }
    }
    dl->PopClipRect();
}
void DrawLoadingScreenCmds(ImDrawList* dl, const okay::LoadingScreen& ls, ImVec2 pos, ImVec2 size,
                                  float previewTime) {
    DrawOverlayCmds(dl, okay::BuildLoadingScreen(ls, size.x, size.y, previewTime), pos, size);
}


// Screen-space UI overlay (text, images, panels, bars, sliders, toggles,
// buttons). UI objects anchor to the canvas via UICanvas, so this is identical
// in the 2D Scene view, the 3D Scene view and the Game view — calling it from
// all three is what makes created UI actually appear (it used to draw only in
// the 2D scene, so UI added to a 3D project was invisible).
// Where the scene's own UI (screen-space text, panels, buttons) was drawn in an editor view, in screen pixels, so the
// view's stats line can keep off it (okay::edlayout::PlaceStatsLine). Filled by DrawUIOverlay for the view at
// `canvas` (its position before the authoring zoom) on frame `frame`.
SceneUIRects g_sceneUIRects;
SceneUIRects g_gameUIRects;   // the same for the Game view, so its top-left labels keep off the game's own UI text too
void DrawUIOverlay(EditorState& ed, ImDrawList* dl, ImVec2 canvasPos,
                   ImVec2 canvasSize, bool gameView) {
    const auto& objs = ed.scene().Objects();
    SceneUIRects& uiRects = gameView ? g_gameUIRects : g_sceneUIRects;
    uiRects.canvas = canvasPos; uiRects.frame = ImGui::GetFrameCount(); uiRects.rects.clear();
    // Clip ALL UI geometry to the visible panel rect (captured before the authoring
    // zoom rescales the working copies below). A widget with a bad anchor / stretch /
    // scale can resolve to an enormous off-screen rect; feeding those extreme vertex
    // and scissor coordinates to a hardware backend (Direct3D) can crash the driver,
    // where the software rasterizer merely clips them. RAII so it's popped on every
    // return path. Covers the Scene overlay, the Game view, and the UI-Only view.
    struct UIClipGuard {
        ImDrawList* d;
        UIClipGuard(ImDrawList* dl_, ImVec2 a, ImVec2 b) : d(dl_) { d->PushClipRect(a, b, true); }
        ~UIClipGuard() { d->PopClipRect(); }
    } _uiClip(dl, canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y));

    // The scene's default UI font applies to every widget in this pass unless the
    // widget overrides it; cleared at the end so editor chrome stays unaffected.
    g_uiDefaultFont = okay::SceneUIFont(ed.scene().uiFont);   // "" = the launcher font, "pixel" = 8x8
    okay::SetActiveUIFont(g_uiDefaultFont);
    struct ClearUIFont { ~ClearUIFont() { g_uiDefaultFont = nullptr; } } _clearUIFont;

    // Authoring zoom (Scene view only): scale/pan the canvas so the UI is easy to
    // edit. The Game view always shows the true 1:1 layout.
    if (!gameView) ApplyUIEditZoom(canvasPos, canvasSize);

    // Publish the canvas size so anchored widgets resolve and (in Play) hit-test
    // against the same dimensions the preview uses.
    UICanvas::Set(canvasSize.x, canvasSize.y);

    // The widgets themselves: the engine's UI renderer, the same pass the built game
    // runs, drawn into this draw list (UIPreviewPainter). Edit mode shows widgets at
    // rest and ignores input; the playing Game view is live. World-space UI (the
    // WorldUI label and any world-space Canvas) projects through the UIWorld()
    // context the CALLER installed, so in-world UI lines up with this view's camera.
    {
        oked::UIPreviewPainter painter(dl, canvasPos, g_sdlRenderer, &GetThumb);
        okay::ui2d::UIRenderOptions opt;
        opt.interactive = gameView && ed.isPlaying();
        opt.worldLabelsViaUIWorld = true;
        okay::ui2d::RenderSceneUI(ed.scene(), painter, (int)canvasSize.x, (int)canvasSize.y, opt);
    }
    for (const auto& up : objs) {
        if (!up || !up->ActiveInHierarchy()) continue;
        Vec2 o, sz;
        if (!GetUIScreenRect(up.get(), canvasSize.x, canvasSize.y, o, sz) || sz.x <= 0.0f || sz.y <= 0.0f) continue;
        uiRects.rects.push_back(okay::edlayout::MakeRc(canvasPos.x + o.x, canvasPos.y + o.y, sz.x, sz.y));
    }

    // Multi-selection: outline every selected widget (the primary gets the full
    // box + handles below). Secondary members get a lighter cyan box so it's clear
    // what a group move/align will act on.
    if (!gameView && ed.MultiSelection().size() > 1) {
        for (GameObject* g : ed.MultiSelection()) {
            if (!g || g == ed.selected()) continue;
            Vec2 o, sz;
            if (GetUIScreenRect(g, canvasSize.x, canvasSize.y, o, sz)) {
                ImVec2 a(canvasPos.x + o.x, canvasPos.y + o.y);
                ImVec2 b(a.x + sz.x, a.y + sz.y);
                dl->AddRect(a, b, IM_COL32(80, 210, 230, 220), 0.0f, 0, 1.5f);
            }
        }
    }
    // Selection highlight for the selected widget — works for every UI type and
    // in both the 2D and 3D Scene views (the Game view stays clean). Drag the
    // body to move; drag a handle to resize (handles only on sizable widgets).
    if (!gameView && ed.selected()) {
        UIRect r = GetUIRect(ed.selected());
        Vec2 o, sz;
        if (GetUIScreenRect(ed.selected(), canvasSize.x, canvasSize.y, o, sz)) {
            ImVec2 a(canvasPos.x + o.x, canvasPos.y + o.y);
            ImVec2 b(a.x + sz.x, a.y + sz.y);
            // Anchor handles: 9 pips on the rect this widget anchors WITHIN (its UI
            // parent, else the canvas). The current anchor is the big filled diamond;
            // click any pip to re-anchor there (handled in the press logic). A thin
            // line links the active anchor to the widget so it's clear at a glance.
            // Stretch anchors (index 9..11) have no single 3×3 pip — clamp the marker
            // index into range so we never read past the 9-element pip array (OOB crash).
            int ai = (int)r.anchor;
            bool stretchAnchor = r.Stretches();
            int markAi = (ai >= 0 && ai < 9) ? ai : 4;   // Center as a stand-in for stretch
            ImVec2 ra, rb; UIAnchorRefRect(ed.selected(), canvasPos, canvasSize, ra, rb);
            ImVec2 pips[9]; UIAnchorPips(ra, rb, pips);
            ImVec2 wc((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            if (!stretchAnchor) dl->AddLine(pips[markAi], wc, IM_COL32(90, 170, 240, 150), 1.0f);
            for (int pi = 0; pi < 9; ++pi) {
                bool cur = (pi == markAi && !stretchAnchor);
                dl->AddNgonFilled(pips[pi], cur ? 5.0f : 3.0f,
                                  cur ? IM_COL32(90, 170, 240, 235) : IM_COL32(90, 170, 240, 110), 4);
            }
            // Selection box.
            dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1),
                        IM_COL32(255, 200, 0, 255), 2.0f, 0, 2.0f);
            if (r.sizePtr) {   // resizable: draw the 8 grab handles (white core + dark ring
                                // so they read clearly over any content and are easy to hit)
                ImVec2 h[8]; UIHandlePositions(a, b, h);
                for (int i = 0; i < 8; ++i) {
                    dl->AddRectFilled(ImVec2(h[i].x - 6, h[i].y - 6),
                                      ImVec2(h[i].x + 6, h[i].y + 6), IM_COL32(20, 20, 24, 255), 2.0f);
                    dl->AddRectFilled(ImVec2(h[i].x - 4, h[i].y - 4),
                                      ImVec2(h[i].x + 4, h[i].y + 4), IM_COL32(255, 210, 40, 255), 1.5f);
                }
            }
            // Live position + size readout above the box (the unscaled pixel values
            // you author), on a dark chip so it stays legible over any content.
            char dims[80];
            std::snprintf(dims, sizeof(dims), "%g, %g   %g x %g",
                          r.position ? r.position->x : 0.0f, r.position ? r.position->y : 0.0f,
                          r.size.x, r.size.y);
            ImVec2 tp(a.x, a.y - 17);
            ImVec2 ts = ImGui::CalcTextSize(dims);
            dl->AddRectFilled(ImVec2(tp.x - 3, tp.y - 1), ImVec2(tp.x + ts.x + 3, tp.y + ts.y + 1),
                              IM_COL32(0, 0, 0, 140), 3.0f);
            dl->AddText(tp, IM_COL32(255, 220, 120, 255), dims);
        }
        // Smart-snap alignment guides, full canvas extent —
        // shown while dragging an edge/center that lines up with a canvas/parent/sibling
        // edge or center.
        const ImU32 kSnapBlue = IM_COL32(70, 150, 255, 235);
        if (g_uiGuideX >= 0.0f)
            dl->AddLine(ImVec2(canvasPos.x + g_uiGuideX, canvasPos.y),
                        ImVec2(canvasPos.x + g_uiGuideX, canvasPos.y + canvasSize.y), kSnapBlue, 1.5f);
        if (g_uiGuideY >= 0.0f)
            dl->AddLine(ImVec2(canvasPos.x, canvasPos.y + g_uiGuideY),
                        ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + g_uiGuideY), kSnapBlue, 1.5f);
    }
    // Minecraft-style inventory hotbar / backpack preview (mirrors the player).
    for (const auto& up : objs) {
        auto* ui = up ? up->GetComponent<okay::InventoryUI>() : nullptr;
        if (!ui) continue;
        okay::Inventory* inv = ui->Inv();
        // Layout + input shared with the built player (okay/Inventory/InventoryInput).
        const okay::InventoryInput::HotbarLayout L = okay::InventoryInput::LayoutHotbar(*ui, canvasSize.x, canvasSize.y);
        const int n = L.hotbar, total = L.total;
        const float sz = L.sz;
        float cr = ui->cornerRadius;
        auto col = [&](const okay::Color& c) { return IM_COL32((int)(c.r*255),(int)(c.g*255),(int)(c.b*255),(int)(c.a*255)); };
        auto slot = [&](float x, float y, int idx, bool sel) {
            float S = sz, X = x, Y = y;
            if (sel && ui->selectedScale != 1.0f && ui->selectedScale > 0.01f) {
                S = sz * ui->selectedScale; X = x - (S - sz) * 0.5f; Y = y - (S - sz) * 0.5f;
            }
            ImVec2 p0(canvasPos.x + X, canvasPos.y + Y), p1(p0.x + S, p0.y + S);
            okay::Color bcol = sel ? ui->selectedColor : ui->slotBorder;
            bool empty = !(inv && idx >= 0 && idx < (int)inv->slots.size() && !inv->slots[idx].item.empty());
            if (!sel && !empty)
                if (const okay::Color* rc = ui->RarityOf(inv->slots[idx].item)) bcol = *rc;   // rarity tint
            dl->AddRectFilled(p0, p1, col(bcol), cr);
            float b = (ui->borderWidth < 0 ? 0 : ui->borderWidth) + (sel ? 1.0f : 0.0f);
            okay::Color fillc = empty ? ui->emptySlotColor : (idx < n ? ui->hotbarColor : ui->slotColor);
            dl->AddRectFilled(ImVec2(p0.x + b, p0.y + b), ImVec2(p1.x - b, p1.y - b), col(fillc), cr > b ? cr - b : 0.0f);
            int shown = (inv && idx >= 0 && idx < (int)inv->slots.size()) ? inv->slots[idx].count : 0;
            if (idx == ui->dragIndex) shown -= (ui->dragAmount > 0 ? ui->dragAmount : shown);
            if (shown > 0 && inv && idx >= 0 && idx < (int)inv->slots.size() && !inv->slots[idx].item.empty()) {
                const auto& it = inv->slots[idx];
                DrawItemIconIm(dl, ImVec2(p0.x + b + 2, p0.y + b + 2), ImVec2(p1.x - b - 2, p1.y - b - 2), ui->iconFolder, it.item);
                if (ItemThumb(okay::ItemIconPath(ui->iconFolder, it.item)) == nullptr) {   // no picture: name along the bottom, cut to the slot width
                    const okay::ItemDefinition* nd = okay::ItemDatabase::Get().Find(it.item);
                    const std::string full = nd ? nd->DisplayName() : it.item;
                    const std::string fit = okay::InventoryText::FitWidth(full, (p1.x - p0.x) - 2 * b - 4.0f,
                        [](const std::string& s) { return ImGui::CalcTextSize(s.c_str()).x; });
                    if (!fit.empty())
                        dl->AddText(ImVec2(p0.x + b + 2, p1.y - b - ImGui::GetTextLineHeight() - 1), col(ui->countColor), fit.c_str());
                }
                if (ui->showCounts && shown > 1) {
                    std::string cs = std::to_string(shown);
                    ImVec2 ts = ImGui::CalcTextSize(cs.c_str());
                    dl->AddText(ImVec2(p1.x - ts.x - 4, p1.y - ts.y - 3), col(ui->countColor), cs.c_str());
                }
            }
        };
        const float rowW = L.rowW, hx = L.hx, hy = L.hy, gap = L.gap;
        const int bpRows = L.rows;
        auto bpY = [&](int row) { return L.RowY(row); };
        if (ui->open && bpRows > 0) {
            if (ui->darkenWhenOpen)
                dl->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), IM_COL32(0, 0, 0, 150));
            for (int row = 0; row < bpRows; ++row)
                for (int c = 0; c < n && n + row * n + c < total; ++c)
                    slot(hx + c * (sz + gap), bpY(row), n + row * n + c, false);
            // Backpack header title above the grid.
            if (ui->showTitle && !ui->backpackTitle.empty()) {
                float t = bpY(0), bb = bpY(bpRows - 1), top = (t < bb ? t : bb);
                ImVec2 ts = ImGui::CalcTextSize(ui->backpackTitle.c_str());
                dl->AddText(ImVec2(canvasPos.x + hx + rowW * 0.5f - ts.x * 0.5f,
                                   canvasPos.y + top - ts.y - 4.0f),
                            col(ui->titleColor), ui->backpackTitle.c_str());
            }
        }
        for (int i = 0; i < n && i < total; ++i) slot(hx + i * (sz + gap), hy, i, i == ui->selected);
        // Equipment column (worn items) beside the open backpack, as in the player.
        auto equipBox = [&](float x, float y, const std::string& item, const std::string& label) {
            ImVec2 p0(canvasPos.x + x, canvasPos.y + y), p1(p0.x + sz, p0.y + sz);
            dl->AddRectFilled(p0, p1, col(ui->slotBorder), cr);
            float b = ui->borderWidth < 0 ? 0 : ui->borderWidth;
            dl->AddRectFilled(ImVec2(p0.x + b, p0.y + b), ImVec2(p1.x - b, p1.y - b), col(item.empty() ? ui->emptySlotColor : ui->slotColor), cr > b ? cr - b : 0.0f);
            if (!item.empty())
                DrawItemIconIm(dl, ImVec2(p0.x + b + 2, p0.y + b + 2), ImVec2(p1.x - b - 2, p1.y - b - 2), ui->iconFolder, item);
            else if (!label.empty()) {
                okay::Color tc = ui->textColor; tc.a = 0.45f;
                dl->AddText(ImVec2(p0.x + 3, p0.y + sz * 0.5f - ImGui::GetTextLineHeight() * 0.5f), col(tc), label.c_str());
            }
        };
        if (L.equip)
            for (int e = 0; e < L.equipN; ++e) {
                float x, y; L.EquipXY(e, x, y);
                equipBox(x, y, e == ui->equipDrag ? std::string() : L.equip->ItemIn(e), L.equip->slots[e].name);
            }
        // Hotbar slot numbers (1–9).
        if (ui->slotNumbers)
            for (int i = 0; i < n && i < 9; ++i)
                dl->AddText(ImVec2(canvasPos.x + hx + i * (sz + gap) + 3, canvasPos.y + hy + 2),
                            col(ui->numberColor), std::to_string(i + 1).c_str());
        if (ui->open && ui->navSlot >= 0 && ui->navSlot < total) {
            float sx, sy; L.SlotXY(ui->navSlot, sx, sy);
            dl->AddRect(ImVec2(canvasPos.x + sx - 2, canvasPos.y + sy - 2),
                        ImVec2(canvasPos.x + sx + sz + 2, canvasPos.y + sy + sz + 2), col(ui->selectedColor), cr, 0, 2.0f);
        }
        // Hover tooltip (Game view only — the mouse is fed against that canvas).
        if (gameView && ui->showTooltips && inv && ui->dragIndex < 0) {
            okay::Vec2 m = okay::Input::MousePosition();
            int hov = -1;
            for (int i = 0; i < n; ++i) { float sx = hx + i * (sz + gap);
                if (m.x >= sx && m.x < sx + sz && m.y >= hy && m.y < hy + sz) { hov = i; break; } }
            if (ui->open && hov < 0)
                for (int row = 0; row < bpRows && hov < 0; ++row)
                    for (int c = 0; c < n && n + row * n + c < total; ++c) { float sx = hx + c * (sz + gap), sy = bpY(row);
                        if (m.x >= sx && m.x < sx + sz && m.y >= sy && m.y < sy + sz) { hov = n + row * n + c; break; } }
            if (hov >= 0 && hov < (int)inv->slots.size() && !inv->slots[hov].item.empty()) {
                const auto& it = inv->slots[hov];
                const okay::Equipment* worn = okay::Equipment::Of(inv->gameObject);
                DrawItemTipIm(dl, canvasPos, m, okay::DescribeItem(it.item, it.count, &it.data, worn),
                              col(ui->tooltipColor), col(ui->tooltipText), canvasSize.x, canvasSize.y);
            }
            if (L.equip && ui->dragIndex < 0) {
                const int eq = L.PickEquip(m.x, m.y);
                if (eq >= 0 && !L.equip->ItemIn(eq).empty()) {
                    const auto& slot = L.equip->slots[eq];
                    DrawItemTipIm(dl, canvasPos, m, okay::DescribeItem(slot.item, 1, &slot.data, nullptr),
                                  col(ui->tooltipColor), col(ui->tooltipText), canvasSize.x, canvasSize.y);
                }
            }
        }
        // Drag-and-drop in the editor Play view (Input is fed canvas-relative, matching
        // the slots' local coords). Mirrors the player. ONLY in the Game view: this
        // overlay is also drawn for the Scene view, whose canvas size differs, so its
        // slot layout wouldn't match the game-relative mouse — running the drop there
        // (it shares the same fed mouse and consumes the mouse-up) landed items in the
        // wrong slot, ~a row off. The Game view's canvas is what the mouse is fed against.
        if (gameView) {
            okay::Vec2 m = okay::Input::MousePosition();
            const okay::InventoryInput::HotbarFrame fr = okay::InventoryInput::HandleHotbar(*ui, L, m);
            if (L.equip && fr.equipHover >= 0) {   // equipment slot under the cursor
                float ex, ey; L.EquipXY(fr.equipHover, ex, ey);
                dl->AddRectFilled(ImVec2(canvasPos.x + ex, canvasPos.y + ey), ImVec2(canvasPos.x + ex + sz, canvasPos.y + ey + sz), col(ui->hoverColor), cr);
            }
            if (L.equip && ui->equipDrag >= 0 && ui->equipDrag < L.equipN)   // a worn item following the cursor
                equipBox(m.x - sz * 0.5f, m.y - sz * 0.5f, L.equip->ItemIn(ui->equipDrag), std::string());
            if (fr.target >= 0) {   // highlight the destination slot
                float sx, sy; L.SlotXY(fr.target, sx, sy);
                ImU32 hc = IM_COL32((int)(ui->selectedColor.r*255), (int)(ui->selectedColor.g*255), (int)(ui->selectedColor.b*255), 100);
                dl->AddRectFilled(ImVec2(canvasPos.x + sx, canvasPos.y + sy),
                                  ImVec2(canvasPos.x + sx + sz, canvasPos.y + sy + sz), hc, cr);
            }
            if (inv && ui->dragIndex >= 0 && ui->dragIndex < (int)inv->slots.size()) {
                const auto& it = inv->slots[ui->dragIndex];
                ImVec2 p0(canvasPos.x + m.x - sz * 0.5f, canvasPos.y + m.y - sz * 0.5f);
                ImVec2 p1(p0.x + sz, p0.y + sz);
                dl->AddRectFilled(p0, p1, col(ui->slotBorder), cr);
                dl->AddRectFilled(ImVec2(p0.x + 2, p0.y + 2), ImVec2(p1.x - 2, p1.y - 2), col(ui->slotColor), cr);
                DrawItemIconIm(dl, ImVec2(p0.x + 4, p0.y + 4), ImVec2(p1.x - 4, p1.y - 4), ui->iconFolder, it.item);
                int carried = ui->dragAmount > 0 ? ui->dragAmount : it.count;
                if (ui->showCounts && carried > 1) {
                    std::string ccs = std::to_string(carried);
                    ImVec2 ts = ImGui::CalcTextSize(ccs.c_str());
                    dl->AddText(ImVec2(p1.x - ts.x - 4, p1.y - ts.y - 3), col(ui->countColor), ccs.c_str());
                }
            }
        }   // the Scene pass leaves the drag state to the Game pass
        break;
    }
    // Unturned-style multi-container grid inventory preview (player grid + worn
    // clothes/bags on the left, nearby ground containers on the right; cross-bag drag).
    for (const auto& up : objs) {
        auto* gui = up ? up->GetComponent<okay::GridInventoryUI>() : nullptr;
        if (!gui) continue;
        okay::GridInventory* primary = gui->Inv();
        if (!primary || !primary->open) break;
        // Layout + input shared with the built player (okay/Inventory/InventoryInput).
        const okay::InventoryInput::GridLayout GL = okay::InventoryInput::LayoutGrid(*gui, *primary, canvasSize.x, canvasSize.y);
        const float cs = GL.cs, gp = GL.gp;
        float cr = gui->cornerRadius < 0.0f ? 0.0f : gui->cornerRadius;
        auto col = [&](const okay::Color& c) { return IM_COL32((int)(c.r*255),(int)(c.g*255),(int)(c.b*255),(int)(c.a*255)); };
        auto lighten = [&](okay::Color c, float f) { return okay::Color{c.r+(1-c.r)*f, c.g+(1-c.g)*f, c.b+(1-c.b)*f, c.a}; };
        auto darken  = [&](okay::Color c, float f) { return okay::Color{c.r*(1-f), c.g*(1-f), c.b*(1-f), c.a}; };
        auto rectF = [&](float x, float y, float w, float h, const okay::Color& c, float rad) {
            dl->AddRectFilled(ImVec2(canvasPos.x+x, canvasPos.y+y), ImVec2(canvasPos.x+x+w, canvasPos.y+y+h), col(c), rad); };
        auto rectS = [&](float x, float y, float w, float h, const okay::Color& c, float rad) {
            dl->AddRect(ImVec2(canvasPos.x+x, canvasPos.y+y), ImVec2(canvasPos.x+x+w, canvasPos.y+y+h), col(c), rad); };
        auto shadowE = [&](float x, float y, float w, float h, float rad) {
            if (gui->dropShadows) dl->AddRectFilled(ImVec2(canvasPos.x+x+3, canvasPos.y+y+5), ImVec2(canvasPos.x+x+3+w, canvasPos.y+y+5+h), IM_COL32(0,0,0,90), rad); };

        const std::vector<okay::GridInventory*>& equipped = GL.equipped;
        const std::vector<okay::InventoryInput::GridPanel>& panels = GL.panels;
        const float labelH = GL.labelH, colGap = GL.colGap, pad = GL.pad, headH = GL.headH, headGap = GL.headGap;
        const float lw = GL.lw, lh = GL.lh, rw = GL.rw, rh = GL.rh;
        const float startLX = GL.startX, startLY = GL.startY;   // canvas-local, so the hit-test matches the fed Input
        const bool hasNear = GL.hasNear;

        if (gui->darkenWhenOpen)
            dl->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), IM_COL32(0, 0, 0, (int)(gui->backdropDim * 255.0f)));
        auto backing = [&](float x, float y, float w, float h) {
            shadowE(x, y, w, h, cr + 3);
            rectF(x, y, w, h, gui->panelColor, cr + 3);
            rectS(x, y, w, h, lighten(gui->panelColor, 0.16f), cr + 3);
        };
        backing(startLX - pad, startLY - pad, lw + pad*2, lh + pad*2);
        if (hasNear) backing(startLX + lw + colGap - pad, startLY - pad, rw + pad*2, rh + pad*2);
        // One slim centred title over the equipped column (the per-bag headers below
        // carry the container names), plus an aggregate weight bar.
        if (gui->showMasterTitle) {
            float hbX = startLX - pad, hbW = lw + pad*2; if (hbW < 200.0f) hbW = 200.0f;
            float hbY = startLY - pad - headH - headGap;
            ImVec2 ts = ImGui::CalcTextSize(gui->masterTitle.c_str());
            dl->AddText(ImVec2(canvasPos.x + hbX + (hbW - ts.x) * 0.5f, canvasPos.y + hbY), col(gui->textColor), gui->masterTitle.c_str());
            float totW = 0, totL = 0; for (auto* g : equipped) { totW += g->TotalWeight(); totL += g->weightLimit; }
            if (gui->showWeight && totL > 0.0f) {
                bool over = totW > totL; float frac = totW / totL; if (frac > 1) frac = 1; if (frac < 0) frac = 0;
                float by = hbY + 18.0f, bw = hbW - 8;
                rectF(hbX + 4, by, bw, 5, darken(gui->panelColor, 0.4f), 2);
                okay::Color bc = over ? gui->overweightColor : (frac > 0.85f ? gui->weightWarn : gui->weightGood);
                rectF(hbX + 4, by, bw * frac, 5, bc, 2);
            }
        }
        if (hasNear) {
            float nx = startLX + lw + colGap;
            rectF(nx - 4, startLY - pad - headH - headGap + 2, 4, 14, okay::Color::FromBytes(200,170,110,255), 0);
            dl->AddText(ImVec2(canvasPos.x + nx + 6, canvasPos.y + startLY - pad - headH - headGap), col(gui->textColor), gui->nearbyTitle.c_str());
        }

        okay::Vec2 m = okay::Input::MousePosition();   // canvas-local
        const okay::InventoryInput::GridFrame hov = okay::InventoryInput::HoverGrid(GL, m);
        const int hovPanel = hov.panel, hovCx = hov.cx, hovCy = hov.cy;
        auto drawOne = [&](const okay::GridItem& it, float lx, float ly, bool ghost, bool hover) {
            float w = it.w * cs + (it.w - 1) * gp, h = it.h * cs + (it.h - 1) * gp;
            const okay::Color* rar = gui->RarityOf(it.name);
            okay::Color accent = rar ? *rar : gui->Accent(it.name);
            okay::Color base = lighten(gui->itemColor, hover ? 0.12f : 0.0f); if (ghost) base.a *= 0.7f;
            rectF(lx, ly, w, h, base, cr);
            if (gui->useGradients) rectF(lx + 2, ly + 2, w - 4, 2, okay::Color{1,1,1, ghost ? 0.10f : 0.18f}, 0);   // sheen
            if (gui->accentBars) rectF(lx, ly, 3, h, accent, 0);                             // accent bar
            rectS(lx, ly, w, h, rar ? *rar : gui->itemBorder, cr);
            if (hover) { rectF(lx, ly, w, h, gui->hoverColor, cr); rectS(lx, ly, w, h, lighten(gui->itemBorder, 0.35f), cr); }
            ImVec2 p0(canvasPos.x + lx, canvasPos.y + ly);
            DrawItemIconIm(dl, ImVec2(p0.x + 6, p0.y + 6), ImVec2(p0.x + w - 6, p0.y + h - 6), gui->iconFolder, it.name);
            if (it.count > 1) {
                std::string cstr = std::to_string(it.count);
                ImVec2 ts = ImGui::CalcTextSize(cstr.c_str());
                rectF(lx + w - ts.x - 9, ly + h - ts.y - 7, ts.x + 7, ts.y + 5, okay::Color::FromBytes(10,12,18,225), 3);
                dl->AddText(ImVec2(p0.x + w - ts.x - 5, p0.y + h - ts.y - 4), IM_COL32(255,255,255,255), cstr.c_str());
            }
        };

        for (int pi = 0; pi < (int)panels.size(); ++pi) {
            const okay::InventoryInput::GridPanel& P = panels[pi]; okay::GridInventory* inv = P.inv;
            okay::Color acc = gui->Accent(P.label);
            float hy = P.oy - labelH - 2;
            rectF(P.ox - 6, hy, P.gw + 12, labelH, lighten(gui->headerColor, 0.06f), cr);
            if (gui->accentBars) rectF(P.ox - 6, hy, 3, labelH, acc, 0);
            dl->AddText(ImVec2(canvasPos.x + P.ox + (gui->accentBars ? 2.0f : 6.0f), canvasPos.y + hy + 4), col(gui->textColor), P.label.c_str());
            if (P.ground && P.actW > 0)
                dl->AddText(ImVec2(canvasPos.x + P.actX + 2, canvasPos.y + P.actY + 3), col(gui->textColor), "Take all");
            if (gui->showWeight && inv->weightLimit > 0.0f) {
                char wb[48]; std::snprintf(wb, sizeof(wb), "%.1f/%.0f", inv->TotalWeight(), inv->weightLimit);
                ImVec2 ts = ImGui::CalcTextSize(wb);
                dl->AddText(ImVec2(canvasPos.x + P.ox + P.gw - ts.x, canvasPos.y + hy + 4), col(inv->OverWeight() ? gui->overweightColor : gui->textColor), wb);
            }
            for (int y = 0; y < inv->rows; ++y)
                for (int x = 0; x < inv->cols; ++x) {
                    float cxp = P.ox + x * (cs + gp), cyp = P.oy + y * (cs + gp);
                    rectF(cxp, cyp, cs, cs, darken(gui->cellColor, 0.10f), cr);
                    rectS(cxp, cyp, cs, cs, darken(gui->cellColor, 0.32f), cr);
                }
            if (gui->dragInv && hovPanel == pi) {
                const okay::GridItem it = gui->HeldItem();
                int tx = hovCx - gui->grabX, ty = hovCy - gui->grabY;
                bool okp = gui->CanDrop(inv, hovCx, hovCy);
                for (int yy = 0; yy < it.h; ++yy)
                    for (int xx = 0; xx < it.w; ++xx) {
                        int gxc = tx + xx, gyc = ty + yy;
                        if (gxc < 0 || gyc < 0 || gxc >= inv->cols || gyc >= inv->rows) continue;
                        dl->AddRectFilled(ImVec2(canvasPos.x + P.ox + gxc * (cs + gp), canvasPos.y + P.oy + gyc * (cs + gp)),
                                          ImVec2(canvasPos.x + P.ox + gxc * (cs + gp) + cs, canvasPos.y + P.oy + gyc * (cs + gp) + cs),
                                          col(okp ? gui->dropOk : gui->dropBad), cr);
                    }
            }
            int hovered = (!gui->dragInv && hovPanel == pi) ? inv->ItemAtCell(hovCx, hovCy) : -1;
            for (int i = 0; i < (int)inv->items.size(); ++i) {
                if (inv == gui->dragInv && i == gui->dragIndex) continue;
                const auto& it = inv->items[i];
                drawOne(it, P.ox + it.x * (cs + gp), P.oy + it.y * (cs + gp), false, i == hovered);
            }
        }

        // Input — Game view ONLY (the mouse is fed against the Game canvas; the Scene
        // pass uses a different canvas size and would drop into the wrong cell).
        if (gameView && gui->showTooltips && !gui->dragInv && hovPanel >= 0) {
            okay::GridInventory* inv = panels[hovPanel].inv;
            int hov = inv->ItemAtCell(hovCx, hovCy);
            if (hov >= 0) {
                const auto& it = inv->items[hov];
                DrawItemTipIm(dl, canvasPos, m,
                              okay::DescribeItem(it.name, it.count, &it.data, nullptr, it.weight, it.w, it.h),
                              col(gui->tooltipColor), col(gui->tooltipText), canvasSize.x, canvasSize.y);
            }
        }
        // Rotate (applied only on a good drop), pick up, right-click split, drop / transfer /
        // merge. The Scene pass leaves the drag to the Game pass.
        if (gameView) okay::InventoryInput::HandleGrid(*gui, GL, hov);
        if (gameView && gui->dragInv) {
            const okay::GridItem it = gui->HeldItem();
            float gx = m.x - gui->grabX * (cs + gp) - cs * 0.5f, gy = m.y - gui->grabY * (cs + gp) - cs * 0.5f;
            shadowE(gx, gy, it.w * cs + (it.w - 1) * gp, it.h * cs + (it.h - 1) * gp, cr);
            drawOne(it, gx, gy, true, false);
        }
        break;
    }
    // Crafting bench panel (mirrors the player): lists recipes, crafts on click.
    for (const auto& up : objs) {
        auto* cs = up ? up->GetComponent<okay::CraftingStation>() : nullptr;
        if (!cs || !cs->open) continue;
        okay::Inventory* inv = cs->Inv();
        auto col = [&](const okay::Color& c) { return IM_COL32((int)(c.r*255),(int)(c.g*255),(int)(c.b*255),(int)(c.a*255)); };
        float cr = cs->cornerRadius;
        // Layout + input shared with the built player (okay/Inventory/InventoryInput).
        const okay::InventoryInput::CraftingLayout L = okay::InventoryInput::LayoutCrafting(*cs, canvasSize.x, canvasSize.y);
        const float pw = L.pw, ph = L.ph, px = canvasPos.x + L.px, py = canvasPos.y + L.py;
        const auto recipes = cs->Recipes();
        const bool busy = !cs->Queue().Jobs().empty();
        dl->AddRectFilled(ImVec2(px, py - 26), ImVec2(px + pw, py + ph + (busy ? 16.0f : 0.0f)), col(cs->panelColor), cr + 2);
        dl->AddRectFilled(ImVec2(px, py - 26), ImVec2(px + pw, py - 2), col(cs->titleBar), cr + 2);
        dl->AddText(ImVec2(px + 8, py - 20), col(cs->textColor), cs->title.c_str());
        auto label = [](const std::string& item) {
            const okay::ItemDefinition* d = okay::ItemDatabase::Get().Find(item);
            return d ? d->DisplayName() : item;
        };
        // Click: craft one, shift-click: as many as you can afford (Game view only).
        const int hover = gameView ? okay::InventoryInput::HandleCrafting(*cs, L, okay::Input::MousePosition()) : -1;
        for (int i = 0; i < L.rows && i < (int)recipes.size(); ++i) {
            const auto& rec = recipes[i];
            const float ry = canvasPos.y + L.RowY(i);
            const bool can = inv && cs->CanCraft(rec, *inv);
            dl->AddRectFilled(ImVec2(px + 4, ry), ImVec2(px + pw - 4, ry + cs->rowHeight - 2), col(can ? cs->canColor : cs->cantColor), cr);
            if (i == hover) dl->AddRectFilled(ImVec2(px + 4, ry), ImVec2(px + pw - 4, ry + cs->rowHeight - 2), col(cs->hoverColor), cr);
            std::string out = label(rec.output) + (rec.outputCount > 1 ? " x" + std::to_string(rec.outputCount) : std::string());
            dl->AddText(ImVec2(px + 10, ry + 5), col(cs->textColor), out.c_str());
            std::string ins;
            for (std::size_t k = 0; k < rec.inputs.size(); ++k) { if (k) ins += ", "; ins += std::to_string(rec.inputs[k].count) + " " + label(rec.inputs[k].item); }
            ImVec2 ts = ImGui::CalcTextSize(ins.c_str());
            dl->AddText(ImVec2(px + pw - 10 - ts.x, ry + 6), col(cs->textColor), ins.c_str());
        }
        if (busy) {   // the queue: progress of the item being made, and how many are waiting
            const float by = py + ph + 2.0f;
            dl->AddRectFilled(ImVec2(px + 6, by), ImVec2(px + pw - 6, by + 8), col(cs->cantColor), 3.0f);
            dl->AddRectFilled(ImVec2(px + 6, by), ImVec2(px + 6 + (pw - 12) * cs->Queue().Progress(), by + 8), col(cs->canColor), 3.0f);
            const int waiting = (int)cs->Queue().Jobs().size();
            if (waiting > 1) dl->AddText(ImVec2(px + pw - 30, by - 3), col(cs->textColor), ("x" + std::to_string(waiting)).c_str());
        }
        break;
    }
    // Chest panel (mirrors the player): chest items on top, your inventory below; click to move.
    for (const auto& up : objs) {
        auto* ch = up ? up->GetComponent<okay::ChestInventory>() : nullptr;
        if (!ch || !ch->open) continue;
        // Layout + input shared with the built player (okay/Inventory/InventoryInput).
        const okay::InventoryInput::ChestLayout L = okay::InventoryInput::LayoutChest(*ch, canvasSize.x, canvasSize.y);
        if (!L.chest) break;
        auto col = [&](const okay::Color& c) { return IM_COL32((int)(c.r*255),(int)(c.g*255),(int)(c.b*255),(int)(c.a*255)); };
        float cr = ch->cornerRadius;
        float ox = canvasPos.x + L.panelX, oy = canvasPos.y + L.topY;
        if (ch->darkenWhenOpen)
            dl->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), IM_COL32(0, 0, 0, 150));
        const float bodyH = L.drawH > 0 ? L.drawH : L.totalH + 46.0f;
        dl->AddRectFilled(ImVec2(ox - 12, oy - 34), ImVec2(ox + L.panelW + 12, oy - 34 + bodyH), col(ch->panelColor), cr + 2);
        dl->AddRectFilled(ImVec2(ox - 12, oy - 34), ImVec2(ox + L.panelW + 12, oy - 8), col(ch->titleBar), cr + 2);
        dl->AddText(ImVec2(ox, oy - 28), col(ch->textColor), ch->title.c_str());
        auto btn = [&](const okay::InventoryInput::ClickRect& b, const char* label) {
            dl->AddRectFilled(ImVec2(canvasPos.x + b.x, canvasPos.y + b.y),
                              ImVec2(canvasPos.x + b.x + b.w, canvasPos.y + b.y + b.h), col(ch->slotColor), 3.0f);
            dl->AddText(ImVec2(canvasPos.x + b.x + 4, canvasPos.y + b.y + 1), col(ch->textColor), label);
        };
        btn(L.takeAll, "Take all"); btn(L.stash, "Stash"); btn(L.sort, "Sort");
        okay::Vec2 m = okay::Input::MousePosition();
        int hovSide = -1, hovIdx = -1;
        if (gameView) L.Pick(m.x, m.y, hovSide, hovIdx);
        auto stack = [&](const okay::Inventory::Slot& it, ImVec2 p0, ImVec2 p1) {
            DrawItemIconIm(dl, ImVec2(p0.x + 4, p0.y + 4), ImVec2(p1.x - 4, p1.y - 4), ch->iconFolder, it.item);
            if (it.count > 1) { std::string c = std::to_string(it.count); ImVec2 ts = ImGui::CalcTextSize(c.c_str());
                dl->AddText(ImVec2(p1.x - ts.x - 3, p1.y - ts.y - 2), col(ch->textColor), c.c_str()); }
        };
        auto grid = [&](int side) {
            okay::Inventory* inv = L.Inv(side);
            const float sz = L.Size(side);
            for (int i = 0; i < L.Count(side); ++i) {
                float lx2, ly2; L.SlotXY(side, i, lx2, ly2);
                ImVec2 p0(canvasPos.x + lx2, canvasPos.y + ly2), p1(p0.x + sz, p0.y + sz);
                dl->AddRectFilled(p0, p1, col(ch->slotBorder), cr);
                dl->AddRectFilled(ImVec2(p0.x + 2, p0.y + 2), ImVec2(p1.x - 2, p1.y - 2), col(ch->slotColor), cr);
                if (side == hovSide && i == hovIdx) dl->AddRectFilled(p0, p1, col(ch->hoverColor), cr);
                bool dragged = (side == ch->dragSide && i == ch->dragIndex);
                if (!dragged && inv && i < (int)inv->slots.size() && !inv->slots[i].item.empty()) stack(inv->slots[i], p0, p1);
            }
        };
        if (L.scrolling)
            dl->PushClipRect(ImVec2(ox - 12, canvasPos.y + L.viewY),
                             ImVec2(ox + L.panelW + 12, canvasPos.y + L.viewY + L.viewH), true);
        grid(0);
        dl->AddText(ImVec2(canvasPos.x + L.playOx, oy + L.chestH + 6 - (L.scrolling ? ch->scroll : 0.0f)), col(ch->textColor), "Your inventory");
        if (L.player) grid(1);
        if (L.scrolling) dl->PopClipRect();
        if (gameView && hovIdx >= 0 && ch->dragSide < 0) {
            okay::Inventory* hinv = L.Inv(hovSide);
            if (hinv && hovIdx < (int)hinv->slots.size() && !hinv->slots[hovIdx].item.empty()) {
                const auto& it = hinv->slots[hovIdx];
                const okay::Equipment* worn = L.player ? okay::Equipment::Of(L.player->gameObject) : nullptr;
                DrawItemTipIm(dl, canvasPos, m, okay::DescribeItem(it.item, it.count, &it.data, hovSide == 1 ? worn : nullptr),
                              col(ch->panelColor), col(ch->textColor), canvasSize.x, canvasSize.y);
            }
        }
        if (gameView) {
            okay::InventoryInput::HandleChest(*ch, L, m);   // lift / drop (move, swap, merge)
            if (ch->dragSide >= 0) {   // the lifted item floats under the cursor at its source grid's size
                const auto& it = L.Inv(ch->dragSide)->slots[ch->dragIndex];
                const float sz = L.Size(ch->dragSide);
                ImVec2 p0(canvasPos.x + m.x - sz * 0.5f, canvasPos.y + m.y - sz * 0.5f), p1(p0.x + sz, p0.y + sz);
                dl->AddRectFilled(p0, p1, col(ch->slotBorder), cr);
                dl->AddRectFilled(ImVec2(p0.x + 2, p0.y + 2), ImVec2(p1.x - 2, p1.y - 2), col(ch->slotColor), cr);
                stack(it, p0, p1);
            }
        }
        break;
    }
    // Loading-screen overlay: covers the view while a LoadingScreen is active in Play
    // (mirrors what the built player draws over the game).
    for (const auto& up : objs) {
        auto* ls = up ? up->GetComponent<okay::LoadingScreen>() : nullptr;
        if (!ls || !ls->Active()) continue;
        DrawLoadingScreenCmds(dl, *ls, canvasPos, canvasSize);
        break;
    }
    // Cutscene overlay (the fade and the subtitle): a sequence playing in Play,
    // or the Timeline window's preview while editing. The Game view only.
    if (gameView) {
        okay::SeqOverlay ov;
        bool have = false;
        if (auto* sp = okay::SequencePlayer::Playing(ed.scene())) { ov = sp->Overlay(); have = true; }
        else have = TimelinePreviewOverlay(ov);
        if (have) DrawOverlayCmds(dl, okay::SequencePlayer::BuildOverlay(ov, canvasSize.x, canvasSize.y,
                                                                        !okay::CaptionOverlay::Any(&ed.scene())), canvasPos, canvasSize);
    }
    UIWorld().active = false;   // end world-space UI projection for this overlay
}

// Install the UIWorld() projector for a viewport, matching how that viewport draws
// the scene: the 2D ortho camera in 2D mode, the perspective editor/main camera in
// 3D. ONE source of truth so in-world UI editing (pick/drag) and rendering agree.
// Returns coordinates canvas-LOCAL (relative to canvasPos), like the screen-space
// path, so DrawUIOverlay's `canvasPos + o` and the pickers line up.
void SetEditorWorldUIProjector(EditorState& ed, ImVec2 canvasSize,
                                      bool view3D, bool gameView) {
    UIWorld().active = true;
    UIWorld().screenW = canvasSize.x; UIWorld().screenH = canvasSize.y;
    ImVec2 cs = canvasSize;
    // A hidden/minimized/just-switched-away Game view leaves the canvas size stale or
    // zero. A zero (or non-finite) dimension divides to NaN in the projection below and
    // bakes NaN into the hit-test lambdas, which then crashes the next in-world UI
    // Contains() during Play (the "crashes when I switch tabs / click off" bug). Skip
    // the projector cleanly in that case rather than installing a poisoned one.
    if (!(cs.x >= 1.0f) || !(cs.y >= 1.0f)) { UIWorld().active = false; return; }
    if (view3D) {
        Mat4 view, proj; Vec3 right{1.0f, 0.0f, 0.0f};
        if (gameView) {
            Camera* mc = SceneCamera(ed.scene());
            if (!mc || !mc->gameObject) { UIWorld().active = false; return; }
            view = mc->ViewMatrix();
            proj = mc->ProjectionMatrix(cs.x / cs.y);
            right = mc->gameObject->transform->Right();
        } else {
            float yawR = ed.camYaw * Mathf::Deg2Rad, pitchR = ed.camPitch * Mathf::Deg2Rad;
            Vec3 dir{Mathf::Cos(pitchR) * Mathf::Sin(yawR), Mathf::Sin(pitchR),
                     Mathf::Cos(pitchR) * Mathf::Cos(yawR)};
            Vec3 eye = ed.camTarget + dir * ed.camDist;
            view = Mat4::LookAt(eye, ed.camTarget, Vec3::Up);
            proj = LevelEditorProjection(g_editorFov, cs.x / cs.y, g_editorNear, 2000.0f, ed.camDist);
            right = Vec3::Cross((ed.camTarget - eye).Normalized(), Vec3::Up).Normalized();
        }
        UIWorld().right = right;
        Mat4 vp = proj * view;
        UIWorld().project = [vp, cs](const Vec3& wp, Vec2& out, float& depth) -> bool {
            Vec4 c = vp * Vec4{wp.x, wp.y, wp.z, 1.0f};
            if (c.w <= 0.05f) return false;
            out = Vec2{cs.x * 0.5f + (c.x / c.w) * cs.x * 0.5f,
                       cs.y * 0.5f - (c.y / c.w) * cs.y * 0.5f};
            depth = c.w; return true;
        };
    } else {
        Vec2 camPos = ed.cameraPos; float zoom = ed.cameraZoom;
        if (gameView) {
            if (Camera* mc = SceneCamera(ed.scene())) {
                if (mc->gameObject && mc->gameObject->transform) {
                    Vec3 cp = mc->RenderPosition();
                    camPos = {cp.x, cp.y}; zoom = mc->EffectiveOrthoSize() * 2.0f;
                }
            }
        }
        float scale = cs.y / (zoom > 0.001f ? zoom : 1.0f);
        UIWorld().right = {1.0f, 0.0f, 0.0f};
        UIWorld().project = [camPos, scale, cs](const Vec3& wp, Vec2& out, float& depth) -> bool {
            out = Vec2{cs.x * 0.5f + (wp.x - camPos.x) * scale, cs.y * 0.5f - (wp.y - camPos.y) * scale};
            depth = 1.0f; return true;
        };
    }
    // Let low-level hit-tests (UIButton::Contains) ask for a widget's projected
    // on-screen rect so a 3D button is clickable where it actually appears.
    if (UIWorld().active) {
        UIWorld().rectOf = [cs](GameObject* go, Vec2& o, Vec2& sz) {
            if (UIHidden(go)) return false;   // hidden canvas / inactive parent: not clickable
            return GetUIScreenRect(go, cs.x, cs.y, o, sz);
        };
        UIWorld().clipContains = [cs](GameObject* go, const Vec2& p) { return UIClipHitTest(go, p, cs.x, cs.y); };
    }
}

// Shift every descendant UI widget's pixel offset by (dx, dy) design px, so moving
// a container (e.g. a Button) carries its children (e.g. its label Text) along and
// the layout stays intact. Recurses the whole subtree.
// Does `go`'s anchor chain pass through `dragged`? A UI widget resolves its screen
// rect WITHIN its OwningUIParent, so if `dragged` is somewhere up that chain the
// widget already moves with it for free. Scroll Views break the chain on purpose
// (OwningUIParent skips them — they manage their own content offset).
static bool UIAnchorsTo(GameObject* go, GameObject* dragged) {
    for (GameObject* p = OwningUIParent(go); p; p = OwningUIParent(p))
        if (p == dragged) return true;
    return false;
}
// Carry the dragged widget's descendants that do NOT already auto-follow it via
// anchoring (e.g. a Scroll View's content). Anchored children resolve relative to
// the parent's rect, so shifting them too would double-move them — that drift is
// exactly why a parent and its children appeared to come apart while dragging.
static void MoveUIChildrenBy(GameObject* dragged, GameObject* go, float dx, float dy) {
    if (!go || !go->transform || (dx == 0.0f && dy == 0.0f)) return;
    for (Transform* c : go->transform->Children()) {
        if (!c || !c->gameObject) continue;
        UIRect r = GetUIRect(c->gameObject);
        if (r.valid && r.position && !UIAnchorsTo(c->gameObject, dragged)) {
            r.position->x += dx; r.position->y += dy;
        }
        MoveUIChildrenBy(dragged, c->gameObject, dx, dy);
    }
}

// Scale a widget's descendants proportionally as the widget is resized, so a
// container (a Button, Panel…) and everything inside it — its label Text, an icon —
// grow and shrink as ONE group, like scale tool. Each child's offset, box
// size and text pixel-size scale by (sx,sy); recurses through the subtree. Anchored
// children already RE-POSITION within the parent's rect; this adds the proportional
// GROW so the label no longer stays a fixed size while its button changes.
static void ScaleUIChildrenBy(GameObject* go, float sx, float sy) {
    if (!go || !go->transform) return;
    if (!(sx > 0.0f) || !(sy > 0.0f)) return;          // guard NaN/negatives
    if (sx == 1.0f && sy == 1.0f) return;
    for (Transform* c : go->transform->Children()) {
        if (!c || !c->gameObject) continue;
        GameObject* ch = c->gameObject;
        UIRect r = GetUIRect(ch);
        if (r.valid) {
            if (r.position) { r.position->x *= sx; r.position->y *= sy; }
            if (r.sizePtr)  { r.sizePtr->x  *= sx; r.sizePtr->y  *= sy; }
            // Text scales its font with the box (average the axes so glyphs stay round).
            if (auto* tr = ch->GetComponent<TextRenderer>()) tr->pixelSize *= (sx + sy) * 0.5f;
        }
        ScaleUIChildrenBy(ch, sx, sy);
    }
}

// Align the multi-selection in SCREEN space. A widget's stored position is a linear
// offset (screen edge = anchorBase + position*scale), so shifting position by
// Δscreen/scale moves its on-screen edge by Δscreen — this works for ANY anchor.
// mode: 0..5 = align Left, H-Center, Right, Top, V-Center, Bottom.
void AlignUISelection(EditorState& ed, int mode, float W, float H) {
    const auto& sel = ed.MultiSelection();
    if (sel.size() < 2 || W < 1.0f || H < 1.0f) return;
    struct Item { UIRect r; Vec2 o, sz; float s; };
    std::vector<Item> items;
    float minL = 1e30f, maxR = -1e30f, minT = 1e30f, maxB = -1e30f;
    for (GameObject* g : sel) {
        if (!g) continue; UIRect r = GetUIRect(g); if (!r.valid || !r.position) continue;
        Vec2 o, sz; if (!GetUIScreenRect(g, W, H, o, sz)) continue;
        float s = UIScaleFor(g, W, H); if (s < 1e-3f) s = 1.0f;
        items.push_back({r, o, sz, s});
        minL = std::min(minL, o.x); maxR = std::max(maxR, o.x + sz.x);
        minT = std::min(minT, o.y); maxB = std::max(maxB, o.y + sz.y);
    }
    if (items.size() < 2) return;
    ed.PushUndo();
    float cx = (minL + maxR) * 0.5f, cy = (minT + maxB) * 0.5f;
    for (auto& it : items) {
        float tx = it.o.x, ty = it.o.y;
        switch (mode) {
            case 0: tx = minL; break;              case 1: tx = cx - it.sz.x * 0.5f; break;
            case 2: tx = maxR - it.sz.x; break;    case 3: ty = minT; break;
            case 4: ty = cy - it.sz.y * 0.5f; break; case 5: ty = maxB - it.sz.y; break;
        }
        it.r.position->x += (tx - it.o.x) / it.s;
        it.r.position->y += (ty - it.o.y) / it.s;
    }
    ed.dirty = true;
}

// Evenly distribute the multi-selection by center, along X (horiz) or Y.
void DistributeUISelection(EditorState& ed, bool horiz, float W, float H) {
    const auto& sel = ed.MultiSelection();
    if (sel.size() < 3 || W < 1.0f || H < 1.0f) return;
    struct Item { UIRect r; float s, c; };
    std::vector<Item> items;
    for (GameObject* g : sel) {
        if (!g) continue; UIRect r = GetUIRect(g); if (!r.valid || !r.position) continue;
        Vec2 o, sz; if (!GetUIScreenRect(g, W, H, o, sz)) continue;
        float s = UIScaleFor(g, W, H); if (s < 1e-3f) s = 1.0f;
        items.push_back({r, s, horiz ? (o.x + sz.x * 0.5f) : (o.y + sz.y * 0.5f)});
    }
    if (items.size() < 3) return;
    ed.PushUndo();
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.c < b.c; });
    float first = items.front().c, last = items.back().c, step = (last - first) / (float)(items.size() - 1);
    for (std::size_t i = 0; i < items.size(); ++i) {
        float target = first + step * i; auto& it = items[i];
        if (horiz) it.r.position->x += (target - it.c) / it.s;
        else       it.r.position->y += (target - it.c) / it.s;
    }
    ed.dirty = true;
}

// Click-to-select and drag-to-reposition for screen-space UI in the Scene view.
// Runs in both 2D and 3D modes (UI is an overlay, identical in either), and
// takes priority over the world picking below it — clicking a HUD button selects
// the button, dragging it edits its pixel offset. Sets g_uiHandled so the 2D/3D
// world pickers skip a click the UI already consumed.
void EditUIWidgets(EditorState& ed, ImVec2 canvasPos, ImVec2 canvasSize,
                   bool hovered, ImGuiIO& io, bool uiOnly) {
    g_uiHandled = false;
    if (!uiOnly) g_uiMarquee = false;   // marquee box-select is a UI-Only affordance; never in the 3D/2D Scene view
    g_lastUICanvas = {canvasSize.x, canvasSize.y};   // remembered for Hierarchy reparenting

    // UI authoring zoom/pan (Scene view): Ctrl+Wheel zooms toward the cursor, and
    // a middle-mouse drag pans. Done before the canvas transform so hit-testing
    // below uses the same zoomed canvas the overlay draws with.
    if (hovered && io.KeyCtrl && io.MouseWheel != 0.0f) {
        ImVec2 c(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.5f);
        float old = g_uiEditZoom;
        g_uiEditZoom = Mathf::Clamp(g_uiEditZoom * (1.0f + io.MouseWheel * 0.12f), 0.25f, 6.0f);
        // Keep the point under the cursor fixed while zooming.
        float k = g_uiEditZoom / old;
        ImVec2 pivot(c.x + g_uiEditPan.x, c.y + g_uiEditPan.y);
        g_uiEditPan.x = (g_uiEditPan.x + (pivot.x - io.MousePos.x) * (k - 1.0f));
        g_uiEditPan.y = (g_uiEditPan.y + (pivot.y - io.MousePos.y) * (k - 1.0f));
        g_uiHandled = true;
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        g_uiEditPan.x += io.MouseDelta.x; g_uiEditPan.y += io.MouseDelta.y;
    }
    ApplyUIEditZoom(canvasPos, canvasSize);

    UICanvas::Set(canvasSize.x, canvasSize.y);
    Vec2 mouseCanvas{io.MousePos.x - canvasPos.x, io.MousePos.y - canvasPos.y};

    // Box-select (marquee): while active, track the far corner; on release, select
    // every widget the box touches (Ctrl/Shift = add to the current selection). A
    // tiny box is treated as a plain click on empty space -> deselect.
    if (g_uiMarquee) {
        g_uiMarqueeB = io.MousePos;
        g_uiHandled = true;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            ImVec2 a(std::min(g_uiMarqueeA.x, g_uiMarqueeB.x), std::min(g_uiMarqueeA.y, g_uiMarqueeB.y));
            ImVec2 b(std::max(g_uiMarqueeA.x, g_uiMarqueeB.x), std::max(g_uiMarqueeA.y, g_uiMarqueeB.y));
            bool tiny = (b.x - a.x < 3.0f && b.y - a.y < 3.0f);
            if (tiny) { if (!g_uiMarqueeAdd) ed.Select(nullptr); }
            else {
                if (!g_uiMarqueeAdd) ed.Select(nullptr);
                for (const auto& up : ed.scene().Objects()) {
                    GameObject* g = up.get();
                    if (!g || !g->active || UIHidden(g)) continue;
                    UIRect rr = GetUIRect(g); if (!rr.valid) continue;
                    Vec2 o, sz; if (!GetUIScreenRect(g, canvasSize.x, canvasSize.y, o, sz)) continue;
                    ImVec2 wa(canvasPos.x + o.x, canvasPos.y + o.y), wb(wa.x + sz.x, wa.y + sz.y);
                    bool intersects = !(wb.x < a.x || wa.x > b.x || wb.y < a.y || wa.y > b.y);
                    if (intersects && !ed.IsSelected(g)) ed.ToggleSelect(g);
                }
            }
            g_uiMarquee = false;
        }
        return;
    }

    // Mouse wheel over a Scroll View's viewport scrolls it (preview authoring).
    if (hovered && io.MouseWheel != 0.0f && !ed.isPlaying()) {  // play mode scrolls via Input wheel
        for (const auto& up : ed.scene().Objects()) {
            auto* sv = up->GetComponent<UIScrollView>();
            if (!sv || !up->active || UIHidden(up.get())) continue;
            float s = UIScaleFor(up.get(), canvasSize.x, canvasSize.y);
            Vec2 o = ResolveAnchor(sv->anchor, sv->position * s, sv->size * s, canvasSize.x, canvasSize.y);
            if (mouseCanvas.x >= o.x && mouseCanvas.x <= o.x + sv->size.x * s &&
                mouseCanvas.y >= o.y && mouseCanvas.y <= o.y + sv->size.y * s) {
                sv->ScrollBy(-io.MouseWheel * 30.0f);
                g_uiHandled = true;
                break;
            }
        }
    }

    // Continue an in-progress move/resize of the grabbed widget. Mouse pixels are
    // divided by the owning Canvas's scale so the widget tracks the cursor 1:1
    // even when the canvas is scaling the UI.
    if (g_uiDragTarget) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            UIRect r = GetUIRect(g_uiDragTarget);
            if (r.valid && r.position) {
                float s = UIScaleFor(g_uiDragTarget, canvasSize.x, canvasSize.y);
                if (s < 1e-3f) s = 1.0f;
                float dx = io.MouseDelta.x / s, dy = io.MouseDelta.y / s;
                // World-space canvases project at a distance-dependent scale; when the
                // panel is small/far `s` is tiny and `mouseDelta/s` would fling the
                // widget (it "drops off"). Clamp the per-frame move to keep it sane.
                if (Canvas* dcv = OwningCanvas(g_uiDragTarget); dcv && dcv->worldSpace) {
                    const float maxStep = 60.0f;   // design px / frame
                    dx = Mathf::Clamp(dx, -maxStep, maxStep);
                    dy = Mathf::Clamp(dy, -maxStep, maxStep);
                }
                float grid = g_uiGrid > 0 ? (float)g_uiGrid : 1.0f;
                auto snap = [&](float v) { return g_snap ? Mathf::Round(v / grid) * grid : v; };
                if (g_uiResizeHandle >= 0 && r.sizePtr) {
                    int hdl = g_uiResizeHandle;
                    bool left  = (hdl == 0 || hdl == 6 || hdl == 7);
                    bool right = (hdl == 2 || hdl == 3 || hdl == 4);
                    bool top   = (hdl == 0 || hdl == 1 || hdl == 2);
                    bool bottom= (hdl == 4 || hdl == 5 || hdl == 6);
                    // Resize in SCREEN space so the grabbed edge follows the cursor
                    // for ANY anchor, then invert the anchor to recover position.
                    Vec2 o, sz;
                    GetUIScreenRect(g_uiDragTarget, canvasSize.x, canvasSize.y, o, sz);
                    // Work in true (scroll-applied) screen space so the dragged edges and
                    // the guide candidates below (and the canvas edges) share one frame;
                    // the scroll offset is undone only at the reconstruction step.
                    // The dragged edges follow the cursor from their TRUE (unsnapped)
                    // positions, kept across frames: starting each frame from the snapped
                    // rect meant a guide pulled the edge back every frame and it could
                    // never leave a guide once it had snapped to one.
                    if (!g_uiResizeRawValid) {
                        g_uiResizeRaw[0] = o.x; g_uiResizeRaw[1] = o.y;
                        g_uiResizeRaw[2] = o.x + sz.x; g_uiResizeRaw[3] = o.y + sz.y;
                        g_uiResizeRawValid = true;
                    }
                    float minPx = 8.0f * s;
                    if (left)   g_uiResizeRaw[0] = Mathf::Min(g_uiResizeRaw[0] + io.MouseDelta.x, g_uiResizeRaw[2] - minPx);
                    if (right)  g_uiResizeRaw[2] = Mathf::Max(g_uiResizeRaw[2] + io.MouseDelta.x, g_uiResizeRaw[0] + minPx);
                    if (top)    g_uiResizeRaw[1] = Mathf::Min(g_uiResizeRaw[1] + io.MouseDelta.y, g_uiResizeRaw[3] - minPx);
                    if (bottom) g_uiResizeRaw[3] = Mathf::Max(g_uiResizeRaw[3] + io.MouseDelta.y, g_uiResizeRaw[1] + minPx);
                    float l  = left   ? g_uiResizeRaw[0] : o.x,        t  = top    ? g_uiResizeRaw[1] : o.y;
                    float rr = right  ? g_uiResizeRaw[2] : o.x + sz.x, bb = bottom ? g_uiResizeRaw[3] : o.y + sz.y;
                    // Resize modifiers: Shift = keep the original
                    // aspect ratio, Alt = resize symmetrically about the original center.
                    const float cx0 = o.x + sz.x * 0.5f, cy0 = o.y + sz.y * 0.5f;
                    if (io.KeyShift && sz.x > 1e-3f && sz.y > 1e-3f) {
                        float aspect0 = sz.x / sz.y;
                        if ((left || right) && (top || bottom)) {   // corner: width drives, opposite corner fixed
                            float newH = (rr - l) / aspect0;
                            if (top) t = bb - newH; else bb = t + newH;
                        } else if (left || right) {                 // horizontal edge: height about center
                            float newH = (rr - l) / aspect0; t = cy0 - newH * 0.5f; bb = cy0 + newH * 0.5f;
                        } else if (top || bottom) {                 // vertical edge: width about center
                            float newW = (bb - t) * aspect0; l = cx0 - newW * 0.5f; rr = cx0 + newW * 0.5f;
                        }
                    }
                    if (io.KeyAlt) {                                 // mirror each dragged edge about the center
                        if (left)   rr = 2.0f * cx0 - l;
                        if (right)  l  = 2.0f * cx0 - rr;
                        if (top)    bb = 2.0f * cy0 - t;
                        if (bottom) t  = 2.0f * cy0 - bb;
                    }
                    // Snap the dragged edge to canvas/sibling guide lines — skipped while
                    // Shift/Alt is held so the constrained (aspect / centered) size isn't
                    // broken by a guide pulling one edge on its own.
                    g_uiGuideX = g_uiGuideY = -1.0f;
                    bool gxHit = false, gyHit = false;
                    if ((g_snap || g_uiSmartSnap) && !io.KeyShift && !io.KeyAlt) {
                        // Canvas edges + center, AND the 5% safe-area inset edges, so UI
                        // snaps to the safe area for easy resize (as well as to siblings).
                        std::vector<float> cx{0.0f, canvasSize.x * 0.05f, canvasSize.x * 0.5f, canvasSize.x * 0.95f, canvasSize.x};
                        std::vector<float> cy{0.0f, canvasSize.y * 0.05f, canvasSize.y * 0.5f, canvasSize.y * 0.95f, canvasSize.y};
                        // Subdivision-grid cell lines (when the grid is shown) so UI snaps to it.
                        if (g_uiShowSubdiv) {
                            int snx = g_uiSubdivX < 1 ? 1 : g_uiSubdivX, sny = g_uiSubdivY < 1 ? 1 : g_uiSubdivY;
                            for (int si = 1; si < snx; ++si) cx.push_back(canvasSize.x * ((float)si / snx));
                            for (int sj = 1; sj < sny; ++sj) cy.push_back(canvasSize.y * ((float)sj / sny));
                        }
                        for (const auto& up2 : ed.scene().Objects()) {
                            if (up2.get() == g_uiDragTarget) continue;
                            Vec2 oo, ss;
                            if (GetUIScreenRect(up2.get(), canvasSize.x, canvasSize.y, oo, ss)) {
                                cx.push_back(oo.x); cx.push_back(oo.x + ss.x * 0.5f); cx.push_back(oo.x + ss.x);
                                cy.push_back(oo.y); cy.push_back(oo.y + ss.y * 0.5f); cy.push_back(oo.y + ss.y);
                            }
                        }
                        const float thr = g_uiSnapDist;
                        auto edge = [&](float v, const std::vector<float>& cs, float& guide, bool& hit) {
                            float best = thr, res = v;
                            for (float c : cs) { float d = v > c ? v - c : c - v; if (d < best) { best = d; res = c; guide = c; hit = true; } }
                            return res;
                        };
                        if (left)   l  = edge(l,  cx, g_uiGuideX, gxHit);
                        if (right)  rr = edge(rr, cx, g_uiGuideX, gxHit);
                        if (top)    t  = edge(t,  cy, g_uiGuideY, gyHit);
                        if (bottom) bb = edge(bb, cy, g_uiGuideY, gyHit);
                        // Stickier snap to the OWNING PARENT's edges so you can drag a
                        // child flush to its parent (and so dragging both corners makes
                        // it exactly the parent's size). Parent wins over
                        // the generic guides above, with a slightly larger threshold.
                        if (GameObject* par = OwningUIParent(g_uiDragTarget)) {
                            Vec2 po, ps;
                            if (GetUIScreenRect(par, canvasSize.x, canvasSize.y, po, ps)) {
                                const float pthr = g_uiSnapDist * 1.6f;
                                auto psnap = [&](float v, float lo, float hi, float& guide, bool& hit) {
                                    float dl = v > lo ? v - lo : lo - v, dh = v > hi ? v - hi : hi - v;
                                    if (dl < pthr && dl <= dh) { guide = lo; hit = true; return lo; }
                                    if (dh < pthr)             { guide = hi; hit = true; return hi; }
                                    return v;
                                };
                                if (left)   l  = psnap(l,  po.x, po.x + ps.x, g_uiGuideX, gxHit);
                                if (right)  rr = psnap(rr, po.x, po.x + ps.x, g_uiGuideX, gxHit);
                                if (top)    t  = psnap(t,  po.y, po.y + ps.y, g_uiGuideY, gyHit);
                                if (bottom) bb = psnap(bb, po.y, po.y + ps.y, g_uiGuideY, gyHit);
                            }
                        }
                    }
                    Vec2 newScreen{rr - l, bb - t};
                    // Reconstruct the stored offset by inverting the anchor WITHIN the
                    // frame the widget anchors to: its UI parent's screen rect if it has
                    // one (so a parented widget's offset stays local — otherwise it would
                    // be rebuilt as a screen coordinate and fly to the corner), else the
                    // whole canvas.
                    Vec2 frameOrigin{0.0f, 0.0f}, frameSize{canvasSize.x, canvasSize.y};
                    if (GameObject* par = OwningUIParent(g_uiDragTarget)) {
                        Vec2 po, ps;
                        if (GetUIScreenRect(par, canvasSize.x, canvasSize.y, po, ps)) { frameOrigin = po; frameSize = ps; }
                    }
                    Vec2 term = r.OriginWith(Vec2{0.0f, 0.0f}, newScreen, frameSize.x, frameSize.y);
                    // Grid-snap only on axes that didn't lock onto a guide.
                    auto gsnap = [&](float v, bool guided) { return (g_snap && !guided) ? Mathf::Round(v / grid) * grid : v; };
                    float oldW = r.sizePtr->x, oldH = r.sizePtr->y;   // for proportional child scale
                    r.sizePtr->x  = gsnap(newScreen.x / s, gxHit);
                    r.sizePtr->y  = gsnap(newScreen.y / s, gyHit);
                    // Grow/shrink the widget's children with it (label, icon…) so a button
                    // and its text resize as one group — scale-tool feel.
                    if (oldW > 0.5f && oldH > 0.5f)
                        ScaleUIChildrenBy(g_uiDragTarget, r.sizePtr->x / oldW, r.sizePtr->y / oldH);
                    // Undo the scroll offset here (the stored position is scroll-free).
                    float scrollY = 0.0f;
                    if (UIScrollView* sv = OwningScrollView(g_uiDragTarget)) scrollY = sv->scroll * s;
                    r.position->x = gsnap(((l - frameOrigin.x) - term.x) / s, gxHit);
                    r.position->y = gsnap(((t + scrollY - frameOrigin.y) - term.y) / s, gyHit);
                } else {
                    float beforeX = r.position->x, beforeY = r.position->y;
                    // Accumulate the true (unsnapped) position so grid snapping
                    // doesn't swallow sub-grid motion — the widget tracks the
                    // cursor and snaps crisply at grid lines instead of feeling stuck.
                    if (!g_uiDragRawValid) { g_uiDragRaw = {r.position->x, r.position->y}; g_uiDragRawValid = true; }
                    g_uiDragRaw.x += dx;
                    g_uiDragRaw.y += dy;
                    r.position->x = snap(g_uiDragRaw.x);
                    r.position->y = snap(g_uiDragRaw.y);
                    // smart guides: snap our edges/center to the canvas
                    // edges/center and to sibling widgets, drawing a guide line.
                    g_uiGuideX = g_uiGuideY = -1.0f;
                    if (g_snap || g_uiSmartSnap) {
                        Vec2 o, sz; GetUIScreenRect(g_uiDragTarget, canvasSize.x, canvasSize.y, o, sz);
                        // Canvas edges + center, AND the 5% safe-area inset edges, so UI
                        // snaps to the safe area for easy resize (as well as to siblings).
                        std::vector<float> cx{0.0f, canvasSize.x * 0.05f, canvasSize.x * 0.5f, canvasSize.x * 0.95f, canvasSize.x};
                        std::vector<float> cy{0.0f, canvasSize.y * 0.05f, canvasSize.y * 0.5f, canvasSize.y * 0.95f, canvasSize.y};
                        // Subdivision-grid cell lines (when the grid is shown) so UI snaps to it.
                        if (g_uiShowSubdiv) {
                            int snx = g_uiSubdivX < 1 ? 1 : g_uiSubdivX, sny = g_uiSubdivY < 1 ? 1 : g_uiSubdivY;
                            for (int si = 1; si < snx; ++si) cx.push_back(canvasSize.x * ((float)si / snx));
                            for (int sj = 1; sj < sny; ++sj) cy.push_back(canvasSize.y * ((float)sj / sny));
                        }
                        for (const auto& up2 : ed.scene().Objects()) {
                            if (up2.get() == g_uiDragTarget) continue;
                            Vec2 oo, ss;
                            if (GetUIScreenRect(up2.get(), canvasSize.x, canvasSize.y, oo, ss)) {
                                cx.push_back(oo.x); cx.push_back(oo.x + ss.x * 0.5f); cx.push_back(oo.x + ss.x);
                                cy.push_back(oo.y); cy.push_back(oo.y + ss.y * 0.5f); cy.push_back(oo.y + ss.y);
                            }
                        }
                        const float thr = g_uiSnapDist;
                        auto bestSnap = [&](float lo, float mid, float hi, const std::vector<float>& cands,
                                            float& guide) -> float {
                            float best = thr, adj = 0.0f; bool found = false;
                            for (float m : {lo, mid, hi})
                                for (float c : cands) {
                                    float d = m > c ? m - c : c - m;
                                    if (d < best) { best = d; adj = c - m; guide = c; found = true; }
                                }
                            return found ? adj : 0.0f;
                        };
                        float gx = -1.0f, gy = -1.0f;
                        float adjX = bestSnap(o.x, o.x + sz.x * 0.5f, o.x + sz.x, cx, gx);
                        float adjY = bestSnap(o.y, o.y + sz.y * 0.5f, o.y + sz.y, cy, gy);
                        // Fold the guide pull into the raw accumulator and recompute, so
                        // snap(g_uiDragRaw) == r.position stays true. Otherwise the next
                        // frame rebuilds r.position from the un-pulled accumulator and the
                        // widget jumps back — the stutter you feel near guide lines.
                        // The pull is applied to the SHOWN position only, never folded into
                        // the raw accumulator: folding it in pulled the cursor-tracking
                        // position back onto the guide every frame, so a widget that had
                        // snapped could never be dragged away again. Recomputed from the
                        // raw rect each frame, the snap now lets go once you drag past it.
                        float pullX = adjX, pullY = adjY;
                        // a child clings to its OWNING PARENT. Snap our
                        // edges/center to the parent's edges, center and thirds with a
                        // wider (stickier) threshold so it wins over sibling/canvas guides.
                        if (GameObject* par = OwningUIParent(g_uiDragTarget)) {
                            Vec2 po, ps;
                            if (GetUIScreenRect(par, canvasSize.x, canvasSize.y, po, ps)) {
                                const float pthr = g_uiSnapDist * 1.7f;
                                std::vector<float> px{po.x, po.x + ps.x / 3.0f, po.x + ps.x * 0.5f, po.x + ps.x * 2.0f / 3.0f, po.x + ps.x};
                                std::vector<float> py{po.y, po.y + ps.y / 3.0f, po.y + ps.y * 0.5f, po.y + ps.y * 2.0f / 3.0f, po.y + ps.y};
                                auto stick = [&](float lo, float mid, float hi, const std::vector<float>& cands, float& guide) {
                                    float best = pthr, adj = 0.0f; bool found = false;
                                    for (float m : {lo, mid, hi})
                                        for (float c : cands) { float d = std::fabs(m - c); if (d < best) { best = d; adj = c - m; guide = c; found = true; } }
                                    return found ? adj : 0.0f;
                                };
                                float pgx = -1.0f, pgy = -1.0f;   // measured on the same (raw) rect
                                float pax = stick(o.x, o.x + sz.x * 0.5f, o.x + sz.x, px, pgx);
                                float pay = stick(o.y, o.y + sz.y * 0.5f, o.y + sz.y, py, pgy);
                                if (pax != 0.0f) { pullX = pax; gx = pgx; }   // the parent wins
                                if (pay != 0.0f) { pullY = pay; gy = pgy; }
                            }
                        }
                        if (pullX != 0.0f) { r.position->x = snap(g_uiDragRaw.x) + pullX / s; g_uiGuideX = gx; }
                        if (pullY != 0.0f) { r.position->y = snap(g_uiDragRaw.y) + pullY / s; g_uiGuideY = gy; }
                    }
                    // Carry child widgets (e.g. a button's label) by the same amount
                    // so a parent and its children move together.
                    float movedX = r.position->x - beforeX, movedY = r.position->y - beforeY;
                    MoveUIChildrenBy(g_uiDragTarget, g_uiDragTarget, movedX, movedY);
                    // Group move: shift every OTHER selected widget by the same design-space
                    // delta so a multi-selection drags as one. Skip any widget that's a
                    // descendant of another selected widget (its ancestor already carries it,
                    // via MoveUIChildrenBy) so it isn't double-moved.
                    if (ed.MultiSelection().size() > 1 && (movedX != 0.0f || movedY != 0.0f)) {
                        const auto& sel = ed.MultiSelection();
                        auto selectedAncestor = [&](GameObject* g) {         // g carried by a selected ancestor?
                            for (Transform* p = g->transform ? g->transform->Parent() : nullptr; p; p = p->Parent())
                                if (p->gameObject && std::find(sel.begin(), sel.end(), p->gameObject) != sel.end()) return true;
                            return false;
                        };
                        auto ancestorOfTarget = [&](GameObject* g) {         // g already carries the drag target?
                            for (Transform* p = g_uiDragTarget->transform ? g_uiDragTarget->transform->Parent() : nullptr; p; p = p->Parent())
                                if (p->gameObject == g) return true;         // -> moving it too would double-move the target
                            return false;
                        };
                        // Translate the group RIGIDLY: convert the target's move to a screen
                        // delta, then back into each widget's own design space (scales differ
                        // across canvases/nesting), matching Align/Distribute. Skip widgets
                        // carried by a selected ancestor, and any ancestor of the drag target.
                        float sT = UIScaleFor(g_uiDragTarget, canvasSize.x, canvasSize.y); if (sT < 1e-3f) sT = 1.0f;
                        float screenDX = movedX * sT, screenDY = movedY * sT;
                        for (GameObject* g : sel) {
                            if (!g || g == g_uiDragTarget || selectedAncestor(g) || ancestorOfTarget(g)) continue;
                            UIRect gr = GetUIRect(g);
                            if (gr.valid && gr.position) {
                                float sg = UIScaleFor(g, canvasSize.x, canvasSize.y); if (sg < 1e-3f) sg = 1.0f;
                                float dgx = screenDX / sg, dgy = screenDY / sg;
                                gr.position->x += dgx; gr.position->y += dgy;
                                MoveUIChildrenBy(g, g, dgx, dgy);
                            }
                        }
                    }
                }
                ed.dirty = true;
            }
            g_uiHandled = true;
            return;
        }
        g_uiDragTarget = nullptr;
        g_uiResizeHandle = -1;
        g_uiDragRawValid = false; g_uiResizeRawValid = false;   // reseed the raw accumulators next drag
        g_uiGuideX = g_uiGuideY = -1.0f;   // clear guides when the drag ends
    }

    // Press: first try a resize handle on the current selection, then fall back
    // to picking a widget to select + move.
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        // Resize handles of the selected, sizable widget take priority.
        if (ed.selected()) {
            UIRect sr = GetUIRect(ed.selected());
            Vec2 o, sz;
            if (sr.sizePtr && GetUIScreenRect(ed.selected(), canvasSize.x, canvasSize.y, o, sz)) {
                ImVec2 a(canvasPos.x + o.x, canvasPos.y + o.y);
                ImVec2 b(a.x + sz.x, a.y + sz.y);
                ImVec2 h[8]; UIHandlePositions(a, b, h);
                for (int i = 0; i < 8; ++i) {
                    float dx = io.MousePos.x - h[i].x, dy = io.MousePos.y - h[i].y;
                    if (dx * dx + dy * dy <= 13.0f * 13.0f) {   // generous grab zone
                        ed.PushUndo();                     // checkpoint before a resize
                        g_uiDragTarget = ed.selected(); g_uiDragTargetGuid = g_uiDragTarget ? g_uiDragTarget->Guid() : std::string();
                        g_uiResizeHandle = i;
                        g_uiDragRawValid = false; g_uiResizeRawValid = false;   // fresh drag: reseed accumulators
                        g_uiHandled = true;
                        break;
                    }
                }
            }
        }
        // Anchor pips of the selected widget: click one to re-anchor (keeping its
        // on-screen position). Checked after resize handles, before move-pick.
        if (!g_uiHandled && ed.selected()) {
            UIRect ar = GetUIRect(ed.selected());
            if (ar.anchorPtr && ar.position) {
                ImVec2 ra, rb; UIAnchorRefRect(ed.selected(), canvasPos, canvasSize, ra, rb);
                ImVec2 pips[9]; UIAnchorPips(ra, rb, pips);
                // Design-space reference size for preserving the on-screen position.
                float refW, refH;
                if (GameObject* par = OwningUIParent(ed.selected())) { UIRect pr = GetUIRect(par); refW = pr.size.x; refH = pr.size.y; }
                else { refW = UICanvas::Width(); refH = UICanvas::Height(); }
                for (int i = 0; i < 9; ++i) {
                    float dx = io.MousePos.x - pips[i].x, dy = io.MousePos.y - pips[i].y;
                    if (dx * dx + dy * dy <= 7.0f * 7.0f) {
                        ed.PushUndo();
                        UIAnchor cand = (UIAnchor)i;
                        Vec2 resolved = ResolveAnchor(*ar.anchorPtr, *ar.position, ar.size, refW, refH);
                        *ar.anchorPtr = cand;
                        Vec2 term = ResolveAnchor(cand, Vec2{0, 0}, ar.size, refW, refH);
                        ar.position->x = resolved.x - term.x;
                        ar.position->y = resolved.y - term.y;
                        ed.dirty = true; g_uiHandled = true;
                        break;
                    }
                }
            }
        }
        // Otherwise pick a widget under the cursor and start moving it.
        if (!g_uiHandled) {
            // Pick the SMALLEST widget under the cursor, not the top-most draw-order one
            //. This makes small widgets on top
            // of big panels actually selectable — the old top-most rule made you keep
            // hitting the panel/background. World-space widgets fall back to UIRaycast.
            GameObject* hit = nullptr; float bestArea = 3.4e38f;
            for (const auto& up : ed.scene().Objects()) {
                GameObject* g = up.get();
                if (!g || !g->active || UIHidden(g)) continue;
                UIRect r = GetUIRect(g);
                if (!r.valid) continue;
                Vec2 o, sz;
                if (!GetUIScreenRect(g, canvasSize.x, canvasSize.y, o, sz)) continue;
                if (!UIScreenContains(g, mouseCanvas, canvasSize.x, canvasSize.y)) continue;
                float area = (sz.x < 1 ? 1 : sz.x) * (sz.y < 1 ? 1 : sz.y);
                if (area < bestArea) { bestArea = area; hit = g; }
            }
            if (!hit) hit = UIRaycast(ed.scene(), mouseCanvas, canvasSize.x, canvasSize.y);
            if (hit && hit->editorLocked) hit = nullptr;   // locked: Hierarchy-only selection
            if (hit) {
                // Clicking a button's label text selects the BUTTON so you always grab and
                // move the button (and its text) as one. DOUBLE-click drills into the text
                // child to edit it directly (click selects the object, double-click
                // enters it). This makes "move the whole button" the default, reliably.
                bool drillIn = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                if (!drillIn)
                    if (Transform* pt = hit->transform ? hit->transform->Parent() : nullptr)
                        if (GameObject* par = pt->gameObject)
                            if (par->GetComponent<UIButton>() && UIButtonTextChild(par) == hit)
                                hit = par;
                // Multi-select: Ctrl/Shift-click adds or removes this widget from the set
                // (so you can build up a group). Clicking a widget that's ALREADY in a
                // multi-selection keeps the whole group and drags it together; a plain
                // click on a fresh widget selects just it.
                if (io.KeyCtrl || io.KeyShift) {
                    ed.ToggleSelect(hit);
                } else if (!(ed.MultiSelection().size() > 1 && ed.IsSelected(hit))) {
                    ed.Select(hit);
                }
                ed.PushUndo();                             // checkpoint before a move
                g_uiDragTarget = hit; g_uiDragTargetGuid = hit ? hit->Guid() : std::string();
                g_uiResizeHandle = -1;
                g_uiDragRawValid = false; g_uiResizeRawValid = false;   // fresh drag: reseed accumulators
                g_uiHandled = true;
            } else if (uiOnly && !ImGui::IsKeyDown(ImGuiKey_Space)) {
                // Clicked empty canvas in the UI-Only view: begin a marquee box-select
                // (Ctrl/Shift adds to the selection). NOT in the 3D/2D Scene view, where
                // an empty click must fall through to object picking / the transform gizmo.
                // Space+drag is reserved for panning the canvas, so skip the marquee then.
                g_uiMarquee = true; g_uiMarqueeAdd = (io.KeyCtrl || io.KeyShift);
                g_uiMarqueeA = g_uiMarqueeB = io.MousePos; g_uiHandled = true;
            }
        }
    }
}

} // namespace oked
