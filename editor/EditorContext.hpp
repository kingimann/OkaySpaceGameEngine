#pragma once
// What the editor shows for what is selected (docs/design/editor_redesign.md section 4.1, build step 5).
// A pure model: no drawing, no ImGui. From the selection it decides (1) which tools the World view's tool row shows and
// (2) which Object Settings sections are shown. Every tool that is not in the row is listed in `menuOnly`, so the "..."
// button can still reach all of them: nothing is removed, only drawn less.
// One classifier: the kind of an object is decided from the words HierKindWords gives the Hierarchy search (InspectorModel.hpp),
// plus the UI canvas and the tile map, which those words do not name. Written from the plan's table (our own code).
#include "InspectorModel.hpp"
#include "okay/Components/Tilemap.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace oked::ctx {

/// What the selection is, in the plan's words.
enum class Kind {
    Nothing,         ///< no object selected
    Object3D,        ///< a plain 3D object (a mesh, an empty one ...)
    Sprite2D,        ///< a 2D picture
    TileMap,         ///< a 2D tile map
    Light,
    Camera,
    Character,       ///< a character or a player
    UiElement,       ///< a screen widget (text, picture, button ...)
    Terrain,
    Several,         ///< more than one object
};

/// Where the person is working, apart from what is selected.
struct Mode {
    bool playing = false;        ///< the game is running
    bool shapeEditing = false;   ///< editing a mesh's shape (the Modeling bar has its own tools)
    bool fileSelected = false;   ///< a file picked in Files, no object
};

/// The World view's tools. The first seven are the ones the row has; the rest are named by the plan.
enum class Tool { Add, Move, Turn, Size, Snap, Pose, Axes, ZoomTo, LookThrough, Group, SwitchView2D3D, Guides };
inline const std::vector<Tool>& AllTools() {
    static const std::vector<Tool> all = {Tool::Add, Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::Pose, Tool::Axes,
                                          Tool::ZoomTo, Tool::LookThrough, Tool::Group, Tool::SwitchView2D3D, Tool::Guides};
    return all;
}
/// The plain word of a tool (the owner's words: Turn, Size, Zoom To).
inline const char* ToolWord(Tool t) {
    switch (t) {
        case Tool::Add: return "Add";
        case Tool::Move: return "Move";
        case Tool::Turn: return "Turn";
        case Tool::Size: return "Size";
        case Tool::Snap: return "Snap";
        case Tool::Pose: return "Pose";
        case Tool::Axes: return "World / Object axes";
        case Tool::ZoomTo: return "Zoom To";
        case Tool::LookThrough: return "Look through";
        case Tool::Group: return "Group";
        case Tool::SwitchView2D3D: return "2D / 3D";
        case Tool::Guides: return "Guides";
    }
    return "";
}

/// The Object Settings sections.
enum class Section {
    SceneSkyAndLight,   ///< the scene's Sky and Light settings
    SceneName,
    EmptyHint,          ///< "Click an object, or press + to add one"
    ObjectHeader,       ///< Show, Name, Tag (Layer, Fixed Object, Lock, Object Template under the header's "...")
    PositionRotationSize,
    PartsBasic,         ///< each Part's basic settings
    AddPart,
    SpritePartFirst,
    PaintTiles,
    LightPartFirst,
    CameraPartFirst,
    CameraDirectors,
    CharacterPartFirst,
    WidgetPartFirst,
    SharedParts,        ///< several objects: only the Parts they share
    DifferentNote,      ///< "Different on the selected objects"
    ShapeTools,
    PlayNote,
    ImportSettings,     ///< a file in Files
};

struct Context {
    Kind kind = Kind::Nothing;
    Mode mode;
    std::vector<Tool> tools;      ///< shown in the row, in order
    std::vector<Tool> menuOnly;   ///< every other tool: reachable through the "..." button
    std::vector<Section> sections;
    bool dimTools = false;        ///< playing: the row is dimmed (keys still work)
    bool HasTool(Tool t) const { return std::find(tools.begin(), tools.end(), t) != tools.end(); }
    bool HasSection(Section s) const { return std::find(sections.begin(), sections.end(), s) != sections.end(); }
};

/// The kind of one object. Order: camera, light, screen widget, character or player, terrain, tile map, sprite, else 3D.
inline Kind KindOf(const okay::GameObject& go) {
    const std::string w = HierKindWords(go);
    auto has = [&](const char* word) { return w.find(word) != std::string::npos; };
    if (has("camera")) return Kind::Camera;
    if (has("light")) return Kind::Light;
    if (has("ui widget") || go.GetComponent<okay::Canvas>()) return Kind::UiElement;
    if (has("character") || has("player controller")) return Kind::Character;
    if (has("terrain")) return Kind::Terrain;
    if (go.GetComponent<okay::Tilemap>()) return Kind::TileMap;
    if (has("sprite 2d")) return Kind::Sprite2D;
    return Kind::Object3D;
}

inline Kind KindOf(const std::vector<const okay::GameObject*>& selection) {
    const okay::GameObject* one = nullptr;
    int n = 0;
    for (const okay::GameObject* g : selection) if (g) { ++n; if (!one) one = g; }
    if (n == 0) return Kind::Nothing;
    if (n > 1) return Kind::Several;
    return KindOf(*one);
}

/// Decide the context. `selection` may hold nulls (ignored).
inline Context Decide(const std::vector<const okay::GameObject*>& selection, const Mode& mode = {}) {
    Context c;
    c.mode = mode;
    c.kind = KindOf(selection);
    auto S = [&](std::initializer_list<Section> l) { c.sections.assign(l); };
    auto T = [&](std::initializer_list<Tool> l) { c.tools.assign(l); };
    if (mode.fileSelected && c.kind == Kind::Nothing) {   // a file in Files: no tools, its import settings
        c.tools.clear();
        S({Section::ImportSettings});
    } else if (mode.shapeEditing) {                      // the Modeling window has its own bar
        c.tools.clear();
        S({Section::ObjectHeader, Section::ShapeTools});
    } else {
        switch (c.kind) {
            case Kind::Nothing:
                T({Tool::Add, Tool::ZoomTo, Tool::SwitchView2D3D});
                S({Section::SceneName, Section::SceneSkyAndLight, Section::EmptyHint});
                break;
            case Kind::Object3D: case Kind::Terrain:
                T({Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::ZoomTo});
                S({Section::ObjectHeader, Section::PositionRotationSize, Section::PartsBasic, Section::AddPart});
                break;
            case Kind::Sprite2D:
                T({Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::ZoomTo});
                S({Section::ObjectHeader, Section::PositionRotationSize, Section::SpritePartFirst, Section::PartsBasic, Section::AddPart});
                break;
            case Kind::TileMap:
                T({Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::ZoomTo});
                S({Section::ObjectHeader, Section::PositionRotationSize, Section::SpritePartFirst, Section::PaintTiles, Section::PartsBasic, Section::AddPart});
                break;
            case Kind::Light:
                T({Tool::Move, Tool::Turn, Tool::ZoomTo});
                S({Section::ObjectHeader, Section::PositionRotationSize, Section::LightPartFirst, Section::PartsBasic, Section::AddPart});
                break;
            case Kind::Camera:
                T({Tool::Move, Tool::Turn, Tool::ZoomTo, Tool::LookThrough});
                S({Section::ObjectHeader, Section::PositionRotationSize, Section::CameraPartFirst, Section::CameraDirectors, Section::PartsBasic, Section::AddPart});
                break;
            case Kind::Character:
                T({Tool::Move, Tool::Turn, Tool::Pose, Tool::ZoomTo});
                S({Section::ObjectHeader, Section::PositionRotationSize, Section::CharacterPartFirst, Section::PartsBasic, Section::AddPart});
                break;
            case Kind::UiElement:
                T({Tool::Move, Tool::Size, Tool::Snap, Tool::Guides});
                S({Section::ObjectHeader, Section::WidgetPartFirst, Section::PartsBasic, Section::AddPart});
                break;
            case Kind::Several:
                T({Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::ZoomTo, Tool::Group});
                S({Section::ObjectHeader, Section::SharedParts, Section::DifferentNote});
                break;
        }
    }
    if (mode.playing && !(mode.fileSelected && c.kind == Kind::Nothing)) {
        c.dimTools = true;
        c.sections.insert(c.sections.begin(), Section::PlayNote);
    }
    for (Tool t : AllTools()) if (!c.HasTool(t)) c.menuOnly.push_back(t);
    return c;
}

} // namespace oked::ctx
