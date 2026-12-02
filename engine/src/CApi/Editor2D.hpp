// The touch editor's 2D part (engine/src/CApi/Editor2D.cpp, okay/CApi/okay.h "2D in the touch editor"): what Editor.cpp's
// Scene view needs from it (the sprites and tile maps drawn with their pictures, picking that skips hidden and locked
// layers, the selected tile map's outline) and what the 2D calls keep between calls (the layers' switches, the animation
// preview's clock, a paint stroke in progress). Editor.cpp keeps one View2D in each editor and hands it over with the
// editor's state through Editor2DOf; nothing here is a second copy of the Scene view.
#pragma once

#include "SceneViewCore.hpp"   // editor/: the Scene view's frame (sv::Frame), projection and rays

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

struct okay_engine;

namespace okay {
namespace editor { class EditorState; }
namespace automation { class Host; }
namespace capi {

/// The 2D state of one editor between calls.
struct View2D {
    /// Each sorting layer's switches (OKAY_LAYER_HIDDEN | OKAY_LAYER_LOCKED); tile maps are OKAY_LAYER_TILE_MAPS.
    std::map<int, int> layers;
    /// The animation preview's clock in seconds (< 0: off, sprites show their own picture region).
    float previewSeconds = -1.0f;
    /// A paint stroke on a tile map: the map's object id and its cells when the stroke began (put back on a cancel).
    bool painting = false;
    std::string paintObject;
    std::vector<int> paintBefore;
    std::vector<unsigned char> paintBeforeFlags;
    /// What the stroke grew the map by (left, down, right, up), so a cancel can shrink it back.
    int paintGrown[4] = {0, 0, 0, 0};
    /// Tile maps hidden one by one in the editor (their object ids; not saved, the game draws every map).
    std::set<std::string> hiddenMaps;
    /// Picture names resolved to a file in the project (a sprite's "Assets/hero.png" read from the project folder).
    std::map<std::string, std::string> resolved;
};

/// What a 2D call works on: the editor, its Automation host (undo steps), its 2D state, and the editor camera's frame at the
/// Scene view's last size.
struct Editor2D {
    okay::editor::EditorState* ed = nullptr;
    okay::automation::Host* host = nullptr;
    View2D* v2d = nullptr;
    oked::sceneview::Frame frame;
};

/// The editor behind `e` (Editor.cpp), or false (an error set) when `e` is not one.
bool Editor2DOf(okay_engine* e, Editor2D& out);

/// Draw the tile maps (behind) and the sprites (back to front) into a `w` x `h` picture (0xAABBGGRR, Editor.cpp's own
/// pixels) seen through `f`: each with its picture (a sprite sheet's region, flips, its tint), a flat tint without one;
/// hidden layers are left out. Over them in the editor (not `game`): the selected tile map's cell grid and, with snap on in
/// a 2D scene, the snap grid.
void DrawFlat(okay::editor::EditorState& ed, View2D& v, const oked::sceneview::Frame& f, std::vector<std::uint32_t>& px, int w, int h, bool game);

/// The sprite or tile map under the picture point (x, y), topmost first, skipping hidden and locked layers; null when none.
okay::GameObject* PickFlat(okay::editor::EditorState& ed, View2D& v, const oked::sceneview::Frame& f, float x, float y);

/// The selected tile map's outline on the screen, as line segments (x0, y0, x1, y1), for the overlay.
void Outline2D(okay::editor::EditorState& ed, const oked::sceneview::Frame& f, std::vector<float>& segs);

}  // namespace capi
}  // namespace okay
