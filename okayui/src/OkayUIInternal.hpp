#pragma once
// Private shared state and helpers of the OkayUI toolkit (okayui/src/OkayUI*.cpp). The toolkit keeps its state in file-scope
// variables; the families that were split out of OkayUI.cpp (tooltips, tables, draw list; O1 in docs/engine/modularization_plan.md) reach it through these
// declarations. Not part of the public API (that is okay/UI/OkayUI.hpp). Definitions stay in OkayUI.cpp.
#include <cmath>
#include <cstdint>
#include <functional>
#include "okay/UI/OkayUI.hpp"
#include "okay/Graphics/Font.hpp"
#include "OkayUI_FontAtlas.hpp"
#include "okay/Graphics/TtfFont.hpp"   // okay::TtfFont: the fallback fonts g_fbFonts

namespace OkayUI {

// The batch's own vertex, colour and rectangle types (the public DrawVertex has the same 20-byte layout; see the
// static_asserts in OkayUI.cpp).
struct VtxPoint { float x, y; };
struct VtxColor { unsigned char r, g, b, a; };
struct BatchVertex { VtxPoint position; VtxColor color; VtxPoint tex_coord; };
struct PxRect { int x, y, w, h; };

namespace ui_core {

// Fixed-capacity geometry batch. Text is drawn as one small quad per lit font
// pixel, so size generously for several labelled buttons per frame; on overflow we
// silently drop further geometry rather than grow/allocate.
constexpr int kMaxVerts = 262144;   // per batch (main and overlay): about 5 MB of vertices each
constexpr int kMaxIdx   = 393216;
// Geometry that did not fit is counted, not hidden: DrawData::dropped, DroppedGeometry() and a message on stderr.
extern int g_dropped;
extern bool g_rowClipper;
extern bool g_cullRow;
inline void noteDrop() { ++g_dropped; }
extern BatchVertex g_verts[kMaxVerts];
extern int g_nv;
extern int g_idx[kMaxIdx];
extern int g_ni;
// Overlay batch: popups (Combo lists) and tooltips draw here, then it's appended
// AFTER the main batch each frame so it composites on top of later widgets.
extern BatchVertex g_ovVerts[kMaxVerts];
extern int g_onv;
extern int g_ovIdx[kMaxIdx];
extern int g_oni;
extern bool g_toOverlay;
// The launcher look: text comes from a TrueType atlas, and flat shapes sample its
// solid-white patch, so shapes + text share one texture (and one draw call). Spans
// carry kAtlasTex as a placeholder; EndFrame swaps in the renderer's real texture.
extern bool g_look;
extern Tex g_defTex;
extern float g_whiteU, g_whiteV;
// Texture changes inside the overlay batch (fallback-font text in toasts and
// popups): the overlay index each starts at. mergeOverlay turns them into spans.
// An overlay span carries its texture and, since popups may hold clipped child regions (a scrolling list in a modal), its clip rectangle.
struct OverlaySpan { int startIdx; Tex tex; bool clipOn = false; int clipX = 0, clipY = 0, clipW = 0, clipH = 0; };
constexpr int kMaxOvSpans = 128;
extern OverlaySpan g_ovSpans[kMaxOvSpans];
extern int g_clipBase;
void overlayClipOff();       // OkayUI.cpp: the overlay batch is not clipped from here on
void overlayClipToStack();   // OkayUI.cpp: the overlay batch is clipped to the innermost clip above g_clipBase (none: not clipped)   // clip rectangles below this stack depth belong to what a popup was opened over: they do not clip the popup
extern int g_novSpans;
// Draw spans: the main batch is split into contiguous index ranges, each carrying a
// clip state and a texture, so scrolling child regions can clip and Image() can bind a
// texture. A span records the index where a state begins; EndFrame draws each range
// with the matching clip rect + texture. The overlay batch is never clipped.
struct DrawSpan { int startIdx; bool on; PxRect rect; Tex tex; };
constexpr int kMaxSpans = 8192;   // 128 before window z-order, then 256, then 1024: reordering adds a span per window segment, and every run of text
                                  // drawn from a font's own texture adds two (round 10: a browser page and the launcher look's sharp text went past 1024)
// What the frame's drawing and the window reordering may use; the rest is kept for merging the overlay (popups, tooltips) on top.
constexpr int kMainSpans = kMaxSpans - kMaxOvSpans - 2;
extern DrawSpan g_spans[kMaxSpans];
extern int g_nspans;
// The first index drawn after the span table ran out with a different clip or texture than the last span's (-1: none this frame).
// Everything from there on would be drawn with the wrong texture (garbled glyphs, round 10) or clip, so finalizeFrame drops it and
// counts it in DrawData::dropped instead.
extern int g_spanLostAt;
inline void noteSpanLost(int at) { if (g_spanLostAt < 0 || at < g_spanLostAt) g_spanLostAt = at; }
inline void spanLostRewind(int ni) { if (g_spanLostAt >= ni) g_spanLostAt = -1; }   // indices from `ni` on were taken back
extern PxRect g_clipStack[16];
extern int g_clipTop;
// Current draw state; a span is emitted whenever clip or texture changes.
extern bool g_curClipOn;
extern PxRect g_curClipRect;
extern Tex g_curTex;
// Record a span at the current index position (coalescing if no geometry was added
// since the previous span). `cap`: how many spans the table may hold for this call (the overlay merge may use the reserve).
void pushSpan(int cap = kMainSpans);
// Switch the bound texture for subsequent geometry (nullptr = untextured/flat color).
void setTexture(Tex t);
extern Input g_in;
// Item state for the IsItem* queries: the id of the last widget that registered itself, and which id was
// active when the frame began (so "activated" and "deactivated" are edges). place() clears g_lastId.
extern int g_lastId;
extern int g_disCount;
extern bool g_rawDraw;
extern bool g_pressed;
extern bool g_released;
extern bool g_rPressed;
// Popup/context-menu registry. Each open popup remembers where it opened and its
// measured height (so the background can be drawn before the content next frame).
struct PopupSlot { int id = 0; bool open = false; bool used = false; float x = 0, y = 0; float w = 0; bool modal = false; bool fixedW = false;   // w <= 0: the default width; modal: a click outside does not close it
                   unsigned long long touched = 0;   // the last frame it was asked for (a closed slot not asked for longest is reused)
                   unsigned long long opened = 0, drawn = 0;   // the frame it was last opened, and the last frame its body was begun (ListOpenPopups)
                   char name[48] = {0};              // the name it was opened or begun with (empty when opened by id only)
                   bool combo = false; float boxTop = 0, boxRight = 0;
                   bool atPointer = false;           // opened at the pointer (x, y): placed below and right of it, flipped at the display's edges
                   float fixedH = 0.0f;
                   bool leastW = false; float shownW = 0.0f;
                   unsigned long long defFocusFor = ~0ull; };   // defFocusFor: the opening (its `opened` frame) SetItemDefaultFocus already gave the focus for   // shownW: the width it was drawn at last frame   // an auto-resizing modal given a width: that width is its least (BeginPopupModal, beginPopupBody)   // a modal given a height (SetNextWindowSize): its box is that tall and GetContentRegionAvail ends at it   // a combo's list: placed around its box as Dear ImGui places one
// Every combo box and menu keeps a slot. When all are taken (an editor with many hosted panels has more combos than slots), the closed
// slot that was asked for longest ago is given to the new id: a closed popup has nothing worth keeping but its last place.
PopupSlot* popupSlot(int id, bool create);
// Open `p` at the pointer as a plain popup (a right-click menu): its place is worked out from the pointer when it is drawn
// (popfit::PlaceAtPointer). OkayUI_Menus.cpp.
void openPopupAtPointer(PopupSlot& p);
// Move the overlay batch's triangles [i0, i1) to its end, each keeping its texture and clip, so they are drawn over everything drawn
// after them so far (a sub-menu's list over the later rows of the menu it was opened from). OkayUI.cpp.
void overlayRaise(int i0, int i1);
extern int g_openPopupThisFrame;
extern int g_hot, g_active;
extern float g_dispW, g_dispH;
extern bool g_focusClaimed;
extern Theme g_theme;
// Map a Col enum to the theme's 4-byte color field.
inline unsigned char* themeColor(int which) {
    switch (which) {
        case 0: return g_theme.bg;      case 1: return g_theme.bgHover;
        case 2: return g_theme.bgDown;  case 3: return g_theme.border;
        case 4: return g_theme.text;    case 5: return g_theme.panel;
        case 6: return g_theme.track;   case 7: return g_theme.accent;
        default: return g_theme.text;
    }
}
// The colours beyond the original eight: set (Theme::colorSet) or following the base theme.
inline bool colorIsSet(int id) { return id >= 8 && id < 64 && ((g_theme.colorSet >> id) & 1ull) != 0; }
// `dflt` unless the colour was set: how a widget honours an override while keeping its own default look.
inline const unsigned char* pick(int id, const unsigned char* dflt) { return colorIsSet(id) ? g_theme.colors[id] : dflt; }
// The base-theme value of a colour that was never set (what GetStyleColorVec4 answers; the classic look's default).
void deriveColor(int id, unsigned char out[4]);
// Any colour as bytes: the original eight, a set one, or the derived default (valid until the next call with `tmp`).
inline const unsigned char* styleColor(int id, unsigned char tmp[4]) {
    if (id >= 0 && id < 8) return themeColor(id);
    if (id < 8 || id >= Col_COUNT) { tmp[0] = tmp[1] = tmp[2] = tmp[3] = 0; return tmp; }
    if (colorIsSet(id)) return g_theme.colors[id];
    deriveColor(id, tmp);
    return tmp;
}
// ---- Auto-layout state (ImGui-style window + cursor) ---------------------------
struct LayoutState {
    bool  active   = false;
    bool  winClip  = false;           // Begin() clipped the content to the window (launcher look)
    float ox = 0, oy = 0;            // content origin (top-left of the content area)
    float cx = 0, cy = 0;            // cursor: top-left where the next item goes
    float contentW = 0;             // usable content width
    float spacingX = 8.0f, spacingY = 6.0f;
    float prevX = 0, prevY = 0, prevW = 0, prevH = 0;   // last placed item
    // a text centred on the taller item before it on its line (textLine) keeps the line's top here: the next SameLine item starts at
    // the line's top as in Dear ImGui, not at the text's lowered top (a drag after a labelled drag sat 8 px low, section 19)
    bool hasLineTop = false; float lineTopY = 0;
    bool  pendingSameLine = false;
    float sameLineSpacing = -1.0f;
    bool  sameLineAbs = false; float sameLineX = 0;   // SameLine(offsetFromStartX): the next item starts exactly at sameLineX (left of the last item too)
    float indent = 0.0f;            // TreeNode indentation of the content's left edge
    // StyleVar_LabelColumn: the row a field with its label in the column started (window seed and frame too), so a labelled field put
    // after it with SameLine goes to a row of its own with its label in the column as well (LabelColumn)
    float colRowY = 0.0f; int colRowSeed = 0; long long colRowFrame = -1;
    float bottom = 0.0f;            // bottom of the visible content area (GetContentRegionAvail)
    float maxRight = 0.0f;          // right edge of the furthest item placed (window auto-resize measures it)
    int   seed = 0;                 // window id, mixed into label->id hashing
    // The innermost window, child or popup being laid out, for Dear ImGui's coordinate rules (UseImGuiCoordinates): its rectangle and the
    // point GetCursorPos counts from (its top-left corner, moved up by its scroll).
    float winX = 0, winY = 0, winW = 0, winH = 0, baseX = 0, baseY = 0;
};
extern LayoutState g_lay;
extern bool g_imguiCoords;   // UseImGuiCoordinates (OkayUICompat.hpp)
// BeginGroup / EndGroup: the bounding box of the items placed since BeginGroup (nested up to 8 deep).
struct GroupBox {
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f; bool any = false;
    // Dear ImGui's documented group rule: a group locks the horizontal start. Lines inside it start at the group's left edge (its first item's
    // x), not the window's; EndGroup gives the indent and the line below back. Saved here by BeginGroup.
    bool locked = false; float savedIndent = 0.0f, savedCy = 0.0f;
};
extern GroupBox g_grp[8];
extern int g_grpTop;
extern bool g_posOverride;
// Multi-column layout state (Columns/NextColumn/EndColumns).
struct ColumnState {
    bool  active = false;
    int   count = 1, index = 0;
    float x0 = 0, fullW = 0;   // content origin + full width when Columns() began
    float rowTop = 0, rowBottom = 0;
};
extern ColumnState g_col;
// Table layout state (BeginTable/TableNextRow/TableNextColumn/EndTable).
// Per-table memory that outlives a frame: the sort keys and the row heights of the last frame (for row backgrounds).
constexpr int kTblRows = 256, kTblSortKeys = 4;
struct TblStore {
    int id = 0; bool used = false; unsigned long long lastFrame = 0;
    float rowH[kTblRows] = {};
    int sortN = 0; int sortCol[kTblSortKeys] = {}; bool sortDesc[kTblSortKeys] = {};
    bool dirty = false, inited = false;
};
TblStore* tblStoreFor(int id);
struct TableState {
    bool  active = false;
    int   id = 0, count = 0, index = -1;
    float x0 = 0, fullW = 0;
    float rowTop = 0, rowBottom = 0, rowStart = 0;
    float minRowH = 0;          // TableNextRow(flags, minRowHeight): the row being built is at least this tall
    float* w[16] = {nullptr};   // persisted per-column widths (pixels)
    float headerBottom = 0;     // y below the header row (for the resize handles)
    float topY = 0;             // y of the table's top edge (borders and resize handles start here)
    // The flag-style API (BeginTable(id, n, flags) + TableSetupColumn): columns are described after Begin and sized on first use.
    int   flags = 0, rowIndex = -1, nSetup = 0;
    bool  setupDone = true;
    const char* sLabel[16] = {nullptr};
    int   sFlags[16] = {0};
    float sVal[16] = {0};
    unsigned sUser[16] = {0};
    TblStore* store = nullptr;
    // scrolling boxes (Table_ScrollX / Table_ScrollY): the outer rectangle, the scroll offsets and the frozen part
    bool  scrollX = false, scrollY = false, needV = false, needH = false;
    float ox = 0, oy = 0, ow = 0, oh = 0, viewW = 0, contentW = 0, innerWidth = 0;
    float* pSX = nullptr; float* pSY = nullptr; float* pMaxY = nullptr; float* pH = nullptr;
    float sx = 0, sy = 0;                 // this frame's scroll
    int   freezeCols = 0, freezeRows = 0, rowsDone = 0;
    float frozenW = 0, frozenBottom = 0;
    bool  bodyStarted = false, rowFrozen = true, headerDrawn = false;
    float shiftY = 0;                     // added to the logical row top to get the screen y (minus the scroll, for body rows)
    bool  clipOn = false; float clipR[4] = {0, 0, 0, 0};   // the clip rectangle in force (nothing changes when the next one is the same)
    float rowBgH = 0;                     // height of the band the current row's background got
    bool  rowCulled = false;              // the current row is wholly outside the visible clip: its geometry is skipped (the row clipper)
    LayoutState saved;                    // the parent layout, restored by EndTable of a scrolling box
    unsigned hidden = 0;                  // bit i: column i is hidden (flag-style tables: Col_DefaultHide, the header menu, TableSetColumnEnabled)
    float*   pHidden = nullptr;           // its persisted copy (a float holding the mask; negative before the first frame)
    float    zeroW[16] = {0};             // what a hidden column's width points at, so no layout loop touches its remembered width
};
extern TableState g_tbl;
extern int g_sortSpecsFor;
extern TableSortSpecs* g_sortSpecsOut;
float* floatState(int id, float dflt);
extern unsigned long long g_frameCount;
extern IO g_io;
extern float g_mouseDX, g_mouseDY;
// ID stack: an extra seed mixed into label hashing so same-labelled widgets in a
// loop stay distinct. PushID/PopID adjust g_idSeed; a small stack remembers prior
// seeds to restore on pop.
extern unsigned g_idSeed;
// FNV-1a hash of a label -> stable nonzero widget id (so callers needn't pass ids).
int hashLabel(const char* s);
extern const Font kFontBold;
extern const Font* g_font;
inline int  fH() { return g_font->height; }
// Width of `s` in font-cell units (multiply by textScale for pixels). With the
// launcher look it's the TrueType width at the 8-unit cell height (proportional).
float fMeasure(const char* s);
// StyleVar_FramePadding (y): -1 = OkayUI's frames (a text line + 15, or + 12 without the launcher look); 0 or more: a text line plus
// twice that (Dear ImGui's frame height). Checkbox and RadioButton boxes follow it too (boxSize).
extern float g_framePadY;
extern float g_framePadX;   // a pushed StyleVar_FramePadding (x), < 0: none
float framePadXNow();         // FramePadding.x as GetStyle() reports it: the pushed one, else 8
float styleIndentSpacing();   // IndentSpacing as GetStyle() reports it (a write to it is kept): the tree nodes' indent in Dear ImGui's look
extern float g_styleIndent;
// StyleVar_ScrollbarSize (< 0 = none pushed: OkayUI's own 10-pixel bars): the width of the scroll bars of children and scrolling tables.
// A pushed size also gives Dear ImGui's proportions: the bar inside a framed child's outline and its grab 2 pixels in on every side.
extern float g_sbSize;
inline float rowH() { return fH() * g_theme.textScale + (g_framePadY >= 0.0f ? 2.0f * g_framePadY : (float)(int)((g_look ? 15.0f : 12.0f) * g_theme.spacing + 0.5f)); }   // spacing: the density
inline float textH() { return fH() * g_theme.textScale; }
inline float labelW(const char* s) { return s && *s ? fMeasure(s) * g_theme.textScale : 0.0f; }
// Item-width override: SetNextItemWidth (one-shot) / PushItemWidth (scoped). availW()
// returns this instead of the full remaining width when set, so callers can size a
// widget explicitly. Always clamped to what actually remains on the line.
// SetNextItemWidth's one-shot width; kItemWUnset when none was set (not -1: SetNextItemWidth(-1) is Dear ImGui's "to the right edge",
// round 7: it read as unset and a pushed item width applied instead, the Inspector's object name stopped short of the edge)
constexpr float kItemWUnset = -3.0e38f;
extern float g_nextItemW;
// Remaining width from the next item's left edge to the content's right edge.
float availW();
void place(float w, float h, float& x, float& y);
extern bool g_prevInOverlay;   // the last item is a row of an open menu list: IsItemHovered asks the overlay rule (place() clears it)
inline VtxColor toColor(const unsigned char c[4]) {
    VtxColor sc; sc.r = c[0]; sc.g = c[1]; sc.b = c[2]; sc.a = c[3];
    if (g_disCount > 0 && !g_rawDraw) {   // inside BeginDisabled: halfway to the panel colour, alpha kept
        const unsigned char* p = g_theme.panel;   // (so stacked layers of one widget do not blend through each other)
        sc.r = (unsigned char)((sc.r + p[0]) / 2); sc.g = (unsigned char)((sc.g + p[1]) / 2); sc.b = (unsigned char)((sc.b + p[2]) / 2);
    }
    return sc;
}
void quad(float x, float y, float w, float h, const unsigned char c[4]);
// A textured quad: binds `tex`, samples uv [u0,v0]..[u1,v1], modulated by `tint`
// (use white for the raw image). Reverts to the untextured state afterward so the
// next flat quad starts a new span. Textured geometry always goes to the main batch.
void texQuad(float x, float y, float w, float h, Tex tex, float u0, float v0, float u1, float v1, const unsigned char tint[4]);
void texPoly(Tex tex, const Vec2* p, const Vec2* uv, int n, const unsigned char tint[4]);   // a textured convex fan, in the active batch
// A quad from four arbitrary corners (for rotated/skewed shapes and thick lines).
void quadPts(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy, const unsigned char c[4]);
// An axis-aligned quad whose four corners each have their own color; the GPU
// interpolates between them (for gradients: hue bars, SV squares, fades).
void gradQuad(float x, float y, float w, float h, const unsigned char tl[4], const unsigned char tr[4], const unsigned char br[4], const unsigned char bl[4]);
// A straight line of thickness `th` between two points, as a thin rotated quad.
void line(float x0, float y0, float x1, float y1, float th, const unsigned char c[4]);
// A convex polygon filled with a one-pixel anti-aliasing ramp on its edge (either winding), and a polyline stroked the same way
// (no repeated points). See the note above `line` in OkayUI.cpp.
void fillConvexAA(const Vec2* p, int n, const unsigned char c[4]);
// Any simple polygon cut into the triangles `tris` (ntri x 3 corner numbers; null = a fan from corner 0), with the ramp on its outline
// only (no seams between its triangles).
void fillPolyAA(const Vec2* p, int n, const int* tris, int ntri, const unsigned char c[4]);
void strokePathAA(const Vec2* p, int m, bool closed, float th, const unsigned char c[4]);
// A single filled triangle.
void tri(float ax, float ay, float bx, float by, float cx, float cy, const unsigned char c[4]);
// The rim of a unit circle cut into n wedges: (cos, sin) of step * i for i = 1..n, worked out once per n (the same float
// angles fillCircle always used, so the geometry is unchanged). n is 3..128.
const float* unitCircle(int n);
// A filled circle as a triangle fan of `segments` wedges that share the centre and rim vertices (the same triangles as one
// tri() per wedge, with a third of the vertices).
// `smooth`: more wedges when the count is too coarse for the radius (OkayUI's own circles); a draw-list caller's own count is kept.
void fillCircle(float cx, float cy, float radius, const unsigned char c[4], int segments = 24, bool smooth = true);
int smoothSegments(float radius, int segments);   // at least `segments`, enough that the rim sags at most 0.2 px, at most 128
// A filled rounded rectangle (falls back to a plain quad when rad <= 0). Decomposed
// into three bars + four quarter-circle corners so translucent fills never overlap.
void rrect(float x, float y, float w, float h, float rad, const unsigned char c[4]);
// Text with characters the atlas lacks: every glyph from the engine font `f`, bound
// to its atlas (a span of its own; in the overlay, an overlay span).
void bindTexture(Tex t);
// Draw a C string from the 8x8 bitmap font, each lit pixel a `s`x`s` quad.
void drawText(float x, float y, const char* str, float s, const unsigned char c[4]);
// `c` with its alpha scaled (0..1), into `out`.
const unsigned char* withAlpha(const unsigned char c[4], float a, unsigned char out[4]);
inline bool pointIn(float px, float py, float x, float y, float w, float h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}
extern bool g_wheelUsed;
bool hit(float x, float y, float w, float h);
// A scroll bar's track (classic look, or when ScrollbarBg is set) and thumb in the Col_Scrollbar* colours.
// With a pushed StyleVar_ScrollbarSize the bar is that wide and the grab sits 2 pixels inside it on every side, fully rounded.
void scrollbarThumb(float sbx, float top, float trackH, float thumbY, float thumbH, bool active, bool over, bool track = true);
// StyleVar_CellPadding: the gap inside a cell, across (default 4) and above and below (default -1: none, and the row ends after the
// last item's spacing, as it always did; 0 or more: that much above the first item and below the last one, without its spacing).
extern float g_cellPadX, g_cellPadY;
void flushTooltip();
void dropTooltip();
// Shared popup body setup: redirect layout into a floating overlay box at (px,py),
// drawing the background using last frame's measured height. Returns true if open.
bool beginPopupBody(int id);
constexpr int kMaxPath = 256;
extern Vec2 g_path[kMaxPath];
extern int g_pathN;
inline bool finite1(float v) { return v == v && v > -1.0e7f && v < 1.0e7f; }
inline bool finite2(Vec2 p) { return finite1(p.x) && finite1(p.y); }
extern const DrawListHandle g_windowList;
extern const DrawListHandle g_foregroundList;
extern const DrawListHandle g_dockHostList;   // the dock host's list: drawn under the floating windows (DrawList::bottomHost)

extern const fontatlas::Atlas* g_ttf;
extern int g_itemWTop;
extern float g_itemWStack[16];
extern int g_winItemWDepth;
extern int g_focusAtFrameStart;
extern int g_editId;
extern bool g_inMenuBar;
extern int g_popupSubOpen;
extern float g_barX, g_barY, g_barH;
void menuBarReset(bool newFrame = true);   // newFrame false: a context reset (nothing from before is kept)
void regionReset();   // OkayUI_Windows.cpp: regions left open are forgotten (BeginFrame, ResetState)   // a BeginMenuBar left without EndMenuBar is forgotten (BeginFrame, ResetState)
extern int g_menuDepth;
extern bool g_framedWidgets;
extern float g_labelCol;
extern bool g_frameBorder;   // StyleVar_FrameBorderSize above 0 (controlBox and text fields draw an outline)
extern bool g_alignFrameNext;   // AlignTextToFramePadding: the next text line is a frame tall (cleared by place())
// StyleVar_LabelColumn (see OkayUI.hpp): made at the start of a labelled field, before its place(). When the column applies (`on`) the
// field is placed after the column and draws no label of its own; placed(y, h), called right after place(), draws the label in the
// column; at the end of the field the item's rectangle is widened over the label.
struct LabelColumn {
    bool on = false;
    explicit LabelColumn(const char* label);
    void placed(float y, float h);
    void finish();   // widen the item's rectangle now (before a popup body begins, which has its own layout); the destructor then does nothing
    ~LabelColumn();
    LabelColumn(const LabelColumn&) = delete;
    LabelColumn& operator=(const LabelColumn&) = delete;
private:
    bool done = false;
    float left = 0.0f, col = 0.0f, savedIndent = 0.0f;
    char text[128] = {0};
};
extern bool g_escapeUsed;
extern bool g_dblClick;
extern float g_popupPadX, g_popupPadY, g_popupW, g_innerX;
extern float g_childPadY;
extern PopupSlot g_popups[32];
extern unsigned long long g_zCounter;
extern float g_winBaseScale;
extern bool g_ptrOverWindow, g_ptrOverWindowPrev;
extern bool g_nextWinFocus;
extern float g_nextBgAlpha;
extern float g_bgAlphaCore;
extern bool g_hitWinOn; extern int g_hitWinId; extern unsigned long long g_hitWinZ;
extern int g_childTop;
void panelColored(float x, float y, float w, float h, const unsigned char* fill);
void framedComboBox(float x, float y, float w, float h, bool hovered, const char* text);
void chevron(float cx, float cy, float sz, bool down, const unsigned char c[4]);
void chevronDir(float cx, float cy, float sz, int dir, const unsigned char c[4]);   // 0 right, 1 down, 2 left, 3 up
void xMark(float cx, float cy, float sz, const unsigned char c[4]);
void softShadow(float x, float y, float w, float h, float rad);
// Design shapes (OkayUI.cpp): a shadow of a given depth, an outline ring, the keyboard focus ring, a control's box (outline when
// the design has one, then the fill), a colour blend, and per-widget motion (0..1 toward `on`; see anim in OkayUI.cpp).
void elevation(float x, float y, float w, float h, float rad, int depth);
void ringRect(float x, float y, float w, float h, float rad, float t, const unsigned char c[4]);
void focusRing(float x, float y, float w, float h, float rad);
// Keyboard focus moved with Tab and Shift+Tab (docs/ui/own_ui_toolkit.md section 35). Each focusable control calls navItem with its box
// every frame it is drawn; the list of one frame is the Tab order of the next (submission order, one window or popup at a time). The
// control with the keyboard focus gets the focus ring while the keyboard was used last; Space or Enter acts on it (navItem returns true).
// A text field reached with Tab takes the keyboard (g_focus) with its text selected.
// Round 6: sliders and drags (NavKind::Value: Left / Right step the value), selectable rows, menu rows in popups and tree rows (NavKind::Row
// and NavKind::Tree: Up / Down move along the rows of the window, Left / Right close and open a tree row) are in it too. A run of rows next
// to each other is one Tab stop (a list is reached with Tab, walked with the arrows); in an open popup with nothing focused, Down and Up
// go to its first and last row.
enum class NavKind : unsigned char { Control, Text, Value, Row, Tree };
struct NavEntry { int id = 0, win = 0; float wx = 0, wy = 0, ww = 0, wh = 0; bool text = false; NavKind kind = NavKind::Control; bool popup = false;
                  float x = 0, y = 0, w = 0, h = 0; };   // x..h: the control's own box (gamepad navigation picks by position)
struct NavState {
    static constexpr int kMax = 512;
    int id = 0, activate = 0, selectAll = 0;
    int step = 0;          // -1 / +1: Left / Right on the focused value control or tree row this frame
    int reveal = 0;        // the row the arrows just moved to: scrolled into view when it is drawn
    int back = 0;          // what had the focus before the arrows went into a popup: it gets the focus back when the popup closes
    int fromDefault = 0;   // the control SetItemDefaultFocus gave the focus to in a modal: let go of when it is no longer drawn (the modal closed)
    bool visible = false;
    int nPrev = 0, nNow = 0;
    NavEntry prev[kMax], now[kMax];
    bool childOff[8] = {};   // per open child region (g_childStack): begun with Window_NoNav / Window_NoNavInputs
    // Gamepad navigation (okay/UI/OkayUIGamepadNav.hpp): on/off, the presses submitted for the next frame, and this frame's.
    bool padOn = false;
    bool padPend[8] = {}, padNow[8] = {};   // up, down, left, right, accept, back, prevTab, nextTab
    int tabStep = 0;                        // this frame's prevTab / nextTab, until a tab bar uses it
};
extern NavState g_nav;
bool navItem(int id, float x, float y, float w, float h, float rad, bool text = false);
// A value control (slider, drag) in the Tab order: -1 / +1 when Left / Right is pressed on it (held: repeats), else 0.
int navValue(int id, float x, float y, float w, float h, float rad);
// A row (kind Row or Tree) in the Tab order and the arrow-key walk: true when Space or Enter acts on it; *step is Left / Right on it.
bool navRow(int id, float x, float y, float w, float h, float rad, NavKind kind, int* step = nullptr);
// The ring of a focused row, drawn by the row after its own fill (inside its edge: rows touch).
void navRowRing(int id, float x, float y, float w, float h, float rad);
void navFrameStart();
// SetItemDefaultFocus (OkayUICompat.hpp): in a modal that is appearing, the last item gets the keyboard focus and its ring, once per opening,
// unless a text field has the keyboard; Enter or Space then presses it (round 8: the editor's Save / Cancel dialogs had no default button).
void defaultFocusHere();
void controlBox(float x, float y, float w, float h, float rad, const unsigned char* fill);
const unsigned char* mixColor(const unsigned char a[4], const unsigned char b[4], float t, unsigned char out[4]);
void animFrame(double now);
void tabBarBackground(float x, float y, float w, float h);   // OkayUI_Tabs.cpp
void treeGuidesReset();   // OkayUI_Trees.cpp
void comboBox(int id, float x, float y, float w, float h, bool hovered, bool open, const char* text);   // OkayUI.cpp
void popoverBox(float x, float y, float w, float h, const unsigned char* fill);
float anim(int id, int channel, bool on);
// The hover / press colour of a control, eased by motion: `rest`, `hover` and `down` blended by anim(id).
inline const unsigned char* stateColor(int id, bool over, bool down, const unsigned char* rest, const unsigned char* hoverC,
                                       const unsigned char* downC, unsigned char out[4]) {
    const float h = anim(id, 0, over || down);
    mixColor(rest, hoverC, h, out);
    if (down) { unsigned char t[4] = {out[0], out[1], out[2], out[3]}; mixColor(t, downC, anim(id, 1, true), out); }
    else anim(id, 1, false);
    return out;
}
bool* openState(int id, bool dflt);
struct MenuKb { int id = 0; int count = 0; unsigned long long mask = 0; int idx = -1; bool childOpen = false, childOpenNext = false;
                bool keyMoved = false; };   // keyMoved: the arrows moved the highlight this frame (a scrolling list brings it into view)
MenuKb* kbSlot(int id);
struct CurMenu {
    bool  active = false;
    int   menuId = 0;
    float x = 0, w = 0;                          // dropdown left + width
    float bx = 0, by = 0, bw = 0, bh = 0;        // the menu's button on the bar
    float itemStartY = 0, itemY = 0;             // dropdown item cursor
    float subX = 0, subY = 0, subW = 0, subH = 0;   // the open sub-menu's list this frame (a press inside it is not "outside")
    struct MenuKb* kb = nullptr;                 // keyboard highlight state of this menu
    int   n = 0;                                 // items seen so far this frame (the next item's ordinal)
    unsigned long long mask = 0;                 // which of them are enabled
    bool  activate = false;                      // Enter pressed for the highlighted item this frame
    int   popupId = 0;                           // a sub-menu opened from a popup's row: that popup (picking an item closes it too)
    // The list's rows: their height (0: rowH()) and where the label starts. A chain of sub-menus opened from a popup's row uses the
    // popup's row height and padding (Dear ImGui's menu rows: one text line plus the item spacing), so it matches the popup.
    float rowH = 0.0f, textInset = 10.0f;
    bool  fromPopup = false;
    // Where a sub-menu's list goes (popfit::PlaceSubMenu): beside its own parent list, on the right when it fits, else flipped to the left
    // of that list (`leftward`: the chain turned left for want of room, and keeps going left while that fits). `parentX0`: the parent
    // list's left edge. `anchorR`: a list placed to the left ends there (it keeps that edge when it widens). A list may then lie on an
    // older list of the chain (a third list flipped left of the second lies on the first), so it is raised over that list's later rows
    // (raiseI0 / raiseI1) and the rows under it do not take the pointer (a deeper list covers them).
    bool  leftward = false;
    float parentX0 = 0.0f, anchorR = 0.0f;
    // The overlay triangles of the sub-menu list opened from one of this list's rows ([raiseI0, raiseI1), -1: none this frame): raised
    // over this list's later rows when this list ends, so a list that lies on it is drawn on top (overlayRaise).
    int   raiseI0 = -1, raiseI1 = -1;
    // Kept inside the display: the list starts higher when last frame's height would run past the bottom; when it is taller than the
    // display it shows the band [clipY0, clipY1) and scrolls by whole rows (the wheel over it, or the keyboard highlight).
    float clipY0 = 0.0f, clipY1 = 0.0f;
    // A sub-menu taller than the display (UI round 10, audit item 38) is 10 px wider than its content: its scroll bar's own room at the
    // right, so the bar never covers a row's end or a widget. Rows and widgets stop `barRoom` short of the list's right edge.
    float barRoom = 0.0f;
    float virtTop = 0.0f;                        // where row 0 would be (itemStartY minus the scroll)
    float* heightSlot = nullptr;                 // the list's full height last frame
    float* scrollSlot = nullptr;                 // its scroll offset in pixels
    bool boxed = false;                          // the list's popover box was drawn (from last frame's height): rows draw only their highlight
    // The list is a popup window of any widgets, as Dear ImGui's menus are: while it is open the layout is the list's (a PopupCtx with
    // `menu` set), so Text, sliders, a child ... drawn between BeginMenu and EndMenu go into the list under the rows before them.
    bool body = false;
    float* widthSlot = nullptr;                  // the width the list needed last frame (its widest row or widget): it grows to fit
    float wantW = 0.0f;                          // this frame's widest row (label, shortcut, arrow)
};
extern CurMenu g_curMenu;
extern CurMenu g_menuStack[4];
struct ChildSave {
    LayoutState lay;      // parent layout to restore
    float rx, ry, rw, rh; // child region rect
    float top;            // unscrolled content top (ry + pad)
    float* scroll;        // persisted scroll offset
    float* maxSlot;       // persisted max scroll from last frame (clamps this frame)
    float* autoH = nullptr;   // Child_AutoResizeY: where EndChild leaves the content height for the next frame
    float* autoSlot = nullptr;   // main's flags form with Child_AutoResizeY: where EndChild stores the measured height plus the padding
    float pad;            // above and below the content
    float padX;           // left and right
    bool  hovered;        // mouse over the region this frame
    float setScroll;      // SetScrollY's request, applied once the content has been measured (< 0: none)
    float sbW = 10.0f;    // the scroll bar's width (StyleVar_ScrollbarSize when pushed)
    bool sbPushed = false;    // ScrollbarSize was pushed when the child began (Dear ImGui's proportions)
    bool sbInside = false;    // the bar sits inside the child's one-pixel outline (a pushed ScrollbarSize and Child_Borders)
    bool  trim = false;          // the child began through BeginChild(id, size, childFlags): the gap after its last item does not count as content (no scroll bar for a few pixels)
};
extern ChildSave g_childStack[8];
constexpr float kScrollbarW = 10.0f;
struct PopupCtx { LayoutState lay; int id; float x, y, w; float* hSlot; float* wSlot; float padX, padY; bool exact;
                  bool scrolls = false; float boxH = 0, scroll = 0;   // a modal taller than the display: the content height shown and how far it is scrolled
                  float subX0 = 0, subY0 = 0, subX1 = 0, subY1 = 0;
                  int clipBase = 0;      // (clipBase: g_clipBase before the popup began) the sub-menu lists opened from its rows this frame (a press there is inside)
                  bool menu = false, wasOverlay = false;   // menu: the body of an open menu's list (CurMenu::body); wasOverlay: g_toOverlay before it
                  int childTop = 0;      // g_childTop when it began: a child region begun inside it is deeper
                  bool capped = false;   // a modal as wide as the display allows: a text line too long for it wraps
                  bool natural = false; int tblId = 0;
                  int raiseI0 = -1, raiseI1 = -1;   // the overlay triangles of a sub-menu list opened from its rows (CurMenu::raiseI0)
                  bool appearing = false; };   // appearing: its body was not begun in the frame before (IsWindowAppearing inside it)   // a list that fits its rows (not a modal): a Selectable right in it (not in a table begun in it; tblId: the table it was opened in) measures its label, not the whole row
constexpr int kPopupStackMax = 8;   // popups and open menu lists, nested
extern PopupCtx g_popupStack[kPopupStackMax];
extern int g_popupTop;
struct WinSlot { int id = 0; float x = 0, y = 0; bool used = false; float w = 0, h = 0; bool sized = false;
                 bool posInit = false, sizeInit = false, collInit = false; unsigned long long lastFrame = 0; char title[64] = {0};   // title: for WindowRef::Name
                 unsigned long long z = 0;          // stacking order: higher is in front, 0 is the bottom (docked content, NoBringToFront)
                 float scroll = 0, maxScroll = 0;   // content scroll and the most it could scroll last frame
                 float autoW = 0, autoH = 0; bool measured = false;   // AlwaysAutoResize: the content's size from last frame
                 int fitAxes = 0; float fitW = 0, fitH = 0;  // SetNextWindowSize with a 0 axis: 1 = fit the width, 2 = the height, to the content once (the other axis is fitW / fitH)
                 bool pivPending = false; float pivAtX = 0, pivAtY = 0, pivX = 0, pivY = 0;   // a pivot position kept once, taken while the window was still being measured: placed again with the measured size
                 bool fitPending = false;           // SetKeepWindowsOnDisplay: opened, or placed or sized by SetNextWindow*, and not yet held inside the display
               };
extern WinSlot g_wins[64];
struct NextCollapse { bool set = false; bool value = false; int cond = 0; };
extern NextCollapse g_nextCollapse;
inline int  fW() { return g_font->width; }
inline float fCharW() { return (g_ttf || g_font->ttf) ? fMeasure("n") : (float)fW(); }
struct VisLabel {
    char b[128];
    explicit VisLabel(const char* s) {
        int n = 0;
        for (; s && s[n] && n < 127; ++n) if (s[n] == '#' && s[n + 1] == '#') break;
        for (int i = 0; i < n; ++i) b[i] = s[i];
        b[n] = 0;
    }
};

inline float visW(const char* s) { return s && *s ? labelW(VisLabel(s).b) : 0.0f; }
/// `text` into `out` (cap bytes), cut on whole UTF-8 characters and ended with "..." so that it is at most `room` wide (labelW); the whole
/// text when it fits, "..." alone when nothing else does. One rule for buttons, the label column and dock tabs.
void fitWithDots(const char* text, float room, char* out, std::size_t cap);
inline float leftEdge() { return g_lay.ox + g_lay.indent; }
inline float fullW()    { return g_lay.contentW - g_lay.indent; }
// Where the next item's left edge will land (honors a pending SameLine).
inline float cursorX() {
    if (g_lay.pendingSameLine) {
        if (g_lay.sameLineAbs) return g_lay.sameLineX;
        float sp = g_lay.sameLineSpacing >= 0.0f ? g_lay.sameLineSpacing : g_lay.spacingX;
        return g_lay.prevX + g_lay.prevW + sp;
    }
    return leftEdge();
}
inline bool widthOverridden() { return g_nextItemW > 0.0f || g_itemWTop > 0; }
inline float realAvailW() { return g_lay.ox + g_lay.contentW - cursorX(); }
inline float rnd() { return g_theme.rounding; }
extern float g_childRounding;
extern bool g_focusNextField, g_focusSelectAll;   // SetKeyboardFocusHere: the next text widget takes the keyboard (OkayUI.cpp)
/// Dear ImGui's text wrapping (OkayUI.cpp): each line of `text` broken at `maxW` pixels at text scale `scale`; `line` answers the next width.
void imguiWrap(const char* text, float maxW, float scale, const std::function<float(const char*)>& line);
/// The size of `text` at `scale` wrapped at `wrapW` (<= 0: only at line breaks): the widest line by the number of lines.
Vec2 wrappedTextSize(const char* text, float wrapW, float scale);
inline float childRnd() { return g_childRounding >= 0.0f ? g_childRounding : rnd(); }   // a child's corners (StyleVar_ChildRounding)
struct OvRect { float x, y, w, h; bool modal; };
extern OvRect g_ovCur[16];  extern int g_ovCurN;
extern OvRect g_ovPrev[16]; extern int g_ovPrevN;
inline void registerOverlay(float x, float y, float w, float h, bool modal) {
    if (g_ovCurN < 16) g_ovCur[g_ovCurN++] = OvRect{ x, y, w, h, modal };
}
struct PopRect { float x, y, w, h; int depth; };
extern PopRect g_popCur[8], g_popPrev[8]; extern int g_popCurN, g_popPrevN;
struct WinRect { int id; unsigned long long z; float x, y, w, h; };
extern WinRect g_wCur[64], g_wPrev[64]; extern int g_wCurN, g_wPrevN;
inline bool coveredByHigher(float px, float py, unsigned long long z, int selfId) {
    for (int i = 0; i < g_wCurN; ++i) {
        const WinRect& e = g_wCur[i];
        if (e.id != selfId && e.z > z && pointIn(px, py, e.x, e.y, e.w, e.h)) return true;
    }
    for (int i = 0; i < g_wPrevN; ++i) {
        const WinRect& e = g_wPrev[i];
        if (e.id == selfId || e.z <= z || !pointIn(px, py, e.x, e.y, e.w, e.h)) continue;
        bool replaced = false;
        for (int j = 0; j < g_wCurN; ++j) if (g_wCur[j].id == e.id) { replaced = true; break; }
        if (!replaced) return true;
    }
    return false;
}
inline void registerWindowRect(int id, unsigned long long z, float x, float y, float w, float h) {
    for (int i = 0; i < g_wCurN; ++i) if (g_wCur[i].id == id) { g_wCur[i] = WinRect{id, z, x, y, w, h}; return; }
    if (g_wCurN < 64) g_wCur[g_wCurN++] = WinRect{id, z, x, y, w, h};
}
// Geometry of each window of the frame: its index range, and what is needed to drop it again (a hidden measuring frame).
struct WinRec { int id; unsigned long long z; int i0, i1, v0, ns0; bool clipOn; PxRect clip; Tex tex; };
constexpr int kMaxWinRecs = 256;   // windows' geometry runs of a frame (a window drawn in pieces, the dock host's late drawing, has several)
constexpr int kDockHostRecId = 0x0d0c4057;   // the record id of geometry drawn on the dock host's list
extern WinRec g_wrec[kMaxWinRecs]; extern int g_nwrec; extern int g_wrecOpen;
inline void wrecEnd() { if (g_wrecOpen >= 0) { g_wrec[g_wrecOpen].i1 = g_ni; g_wrecOpen = -1; } }
inline void wrecBegin(int id, unsigned long long z) {
    wrecEnd();
    if (g_nwrec >= kMaxWinRecs) return;
    g_wrecOpen = g_nwrec++;
    g_wrec[g_wrecOpen] = WinRec{id, z, g_ni, g_ni, g_nv, g_nspans, g_curClipOn, g_curClipRect, g_curTex};
}
// The windows' geometry in stamp order. Free geometry between windows keeps its place in the call order; only the windows
inline bool hitOverlay(float x, float y, float w, float h) {
    return !g_in.blocked && pointIn(g_in.mouseX, g_in.mouseY, x, y, w, h);
}
inline bool inClip() {
    if (g_clipTop <= g_clipBase) return true;   // no clip of its own (none at all, or a popup body with no clipped child in it)
    if (g_toOverlay && g_popupTop == 0) return true;   // an overlay drawn outside any popup body (a tooltip, a menu list): never clipped
    const PxRect& c = g_clipStack[g_clipTop - 1];
    return pointIn(g_in.mouseX, g_in.mouseY, (float)c.x, (float)c.y, (float)c.w, (float)c.h);
}
inline int clampPx(float v, int nan) {
    if (v != v) return nan;
    if (v > 1.0e7f) return 10000000;
    if (v < -1.0e7f) return -10000000;
    return (int)v;
}

struct CurWin { bool valid = false; int id = 0; float x = 0, y = 0, w = 0, h = 0; bool appearing = false; unsigned long long z = 0; char title[96] = {0};
                bool noNav = false; };   // noNav: begun with Window_NoNav or Window_NoNavInputs (its controls are not in the Tab order)
extern CurWin g_curWin;
struct WinEnd { bool open = false, laid = false, scrolls = false, showBar = false, autoSize = false, hidden = false;
                int slot = -1, id = 0; float x = 0, y = 0, w = 0, h = 0, titleH = 0, pad = 0, ox = 0, oy = 0;
                float menuBarH = 0;
                float safeV = 0;   // the safe-area insets the content keeps clear of, top plus bottom (the scroll view is that much shorter)
                int region = 0; };   // region: a bare window begun inside an open window (a region of it, see BeginRegion in OkayUI_Windows.cpp); menuBarH, Window_MenuBar: the row kept under the title bar, where BeginMenuBar draws wherever the window calls it
extern WinEnd g_we;
constexpr int kWinFlagStyle = 1 << 30;   // set by Begin(title, p_open, flags): the window is an ImGui-style one
struct NextWin { bool set = false; float x = 0, y = 0; int cond = 0; float pivX = 0, pivY = 0; };
extern NextWin g_nextWinPos, g_nextWinSize;
// Drops what the SetNextWindow* calls left for the next window (position, size, focus, collapse, background alpha). Called by a Begin
// that does not open a window this frame (a popup or modal that is not open, a null title), as Dear ImGui documents: what was set
// before it is used up there and must not move or size the window begun after it.
void clearNextWindowData();
extern int g_wflagsNext;
extern int g_focusWin;
extern bool g_pinNext, g_bareNext, g_noTitleNext, g_resizeNext;
extern bool g_dockAware, g_dockRouted;
struct TabSel { int bar = 0; int sel = 0; };
// The remembered order and widths of a Reorderable tab bar's tabs (the tabs are placed from last frame's widths, so a drag can swap them).
// A reorderable bar's order (ids and widths by place) and where each tab was drawn last frame (shown, by place; shownFrame: that frame),
// so tabs that make room for a dragged one slide (tabSlideX); grab: where in the held tab the pointer took it.
struct TabOrder { int bar = 0; int n = 0; int ids[32] = {}; float w[32] = {}; unsigned long long lastFrame = 0;
                  float shown[32] = {}; unsigned long long shownFrame[32] = {}; float grab = 0; };
// heldX / heldW: the dragged tab of a reorderable bar, once drawn this frame (the tabs drawn after it leave its place uncovered).
struct TabBarCtx { bool active = false; int id = 0; float x = 0, y = 0, w = 0, h = 0, cx = 0, tr = 0; int* sel = nullptr; bool seenSel = false; int firstId = 0;
                   int flags = 0; TabOrder* ord = nullptr; int seen[32] = {}; int nSeen = 0; bool fresh = false; bool held = false; float heldX = 0, heldW = 0;
                   int padStep = 0; };   // padStep: a controller's LB / RB taken by this bar (EndTabBar picks the tab before / after)
// Tabs moved along their strip (the dock's strips and reorderable tab bars share these): a tab whose slot moved eases from where it was
// drawn last frame to the slot, about 90% of the way in 0.13 s, and is at the slot once within half a pixel; a held tab follows the
// pointer where it was grabbed, kept inside its strip.
float tabSlideX(float lastX, float slotX);
float tabHeldX(float mouseX, float grab, float stripX, float stripW, float tabW);
struct ColorSave { unsigned char* field; unsigned char prev[4]; int ext = -1; bool prevSet = false; };   // ext >= 0: a colour of Theme::colors
struct DragDrop {
    bool  active = false;
    int   payload = 0;
    bool  armed = false;
    int   armPayload = 0;
    float armX = 0, armY = 0;
};
struct TypedDrag {
    bool active = false, armed = false, hasPayload = false; int srcId = 0; float armX = 0, armY = 0;
    DragPayload pay; char preview[64] = {0};
};
inline float clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }   // NaN -> 0
extern TabSel g_tabSel[16];
extern TabOrder g_tabOrders[16];
void tabBarsReset();   // OkayUI_Tabs.cpp: no tab bar open (frame start)
extern TabBarCtx g_tabBar;
extern DragDrop g_dd;
extern TypedDrag g_tdd;
extern bool g_tddExt, g_tddExtSeen, g_tddExtReleased;
extern int g_nextOpen;
extern int g_toggledId;
extern bool g_mPressed;
extern float g_pressX, g_pressY;
extern Tex const kAtlasTex;
extern int g_nfb;
constexpr int kMaxFallbackFonts = 1024;   // fonts and sized faces text has been drawn with in this run (a face is one font at one drawn size: okay::TtfFont::ForDeviceSize keeps about 130 per font; round 10: 32 filled up after a few zoom steps or web pages and new sizes drew no text)
extern okay::TtfFont* g_fbFonts[kMaxFallbackFonts];
void fontRunsRewind(bool overlay, int nv);   // the vertex batch was taken back to `nv` (main or overlay layer)
void fontRunsReset();
int fontRunsCount();   // the text runs noted this frame (OkayUI_Capture.cpp copies those it cuts out)
void fontRunAt(int i, const okay::TtfFont*& face, int& v0, int& v1, float& aw, float& ah, bool& overlay);
extern unsigned g_frame;
extern ColorSave g_colStack[64];
extern int g_colTop;
extern float g_btnAlignX;
void wrapLines(const char* text, float maxW, const unsigned char* col, float maxRest = -1.0f);
void captureFrameEnd();
void tickMark(float x, float y, float sz, const unsigned char c[4]);
void framedTick(float x, float y, float sz, const unsigned char c[4]);
// ---- Phones and tablets (OkayUI_Touch.cpp) ----
extern int g_focus;
extern ImeRect g_ime;
/// BeginFrame: the frame's input with the pointer driven by the fingers (Input::touches). Returns `raw` itself when touch plays no part
/// (a desktop: the host's input untouched), else `out` filled from it.
const Input& touchFrameStart(const Input& raw, Input& out);
/// End of the frame: the on-screen keyboard's show / hide callback, and the end of a pending scroll-above-the-keyboard.
void touchFrameEnd();
void touchReset();
/// A scrolling region (a child, a window that scrolls) at (x, y, w, h) with the id `id`: returns its scroll offset after the finger or
/// the fling moved it this frame (clamped to 0 .. maxScroll), and notes it as the region under a new press.
float touchScroll(int id, float x, float y, float w, float h, float scroll, float maxScroll);
/// The same region after its content was laid out: scrolls it so the caret of the text field with the keyboard is above the keyboard.
void touchReveal(float x, float y, float w, float h, float* scroll, float maxScroll);
/// hit() for a button-like widget: while a finger is the pointer, a widget smaller than TouchSettings::minTargetSize takes it this close.
bool hitTouch(float x, float y, float w, float h);
/// How far a window's content area (x, y, w, h) reaches into the safe-area insets on each side (0 where it does not).
void safeContentInsets(float x, float y, float w, float h, float& l, float& t, float& r, float& b);
/// Screen pixels per point (SetDisplayScale): TrueType text is baked at its size times this.
float displayScale();
} // namespace ui_core
} // namespace OkayUI
