// The editor's context model (editor/EditorContext.hpp, editor redesign step 5): from what is selected, which tools the
// World view's row shows and which Object Settings sections are shown. One check per row of the plan's table
// (docs/design/editor_redesign.md section 4.1), and "nothing lost": every tool is in the row or in the "..." list.
#include "test_framework.hpp"
#include "EditorContext.hpp"

using namespace okay;
using namespace oked::ctx;

static GameObject* Make(Scene& s, const char* name) { return s.CreateGameObject(name); }
static Context Of(std::vector<const GameObject*> sel, Mode m = {}) { return Decide(sel, m); }
static std::vector<Tool> Row(const Context& c) { return c.tools; }

int main() {
    RUN_SUITE("editor_context");
    Scene s("ctx");
    GameObject* cube = Make(s, "Cube");   cube->AddComponent<MeshRenderer>();
    GameObject* empty = Make(s, "Empty");
    GameObject* sprite = Make(s, "Sprite"); sprite->AddComponent<SpriteRenderer>();
    GameObject* tiles = Make(s, "Tiles");  tiles->AddComponent<Tilemap>();
    GameObject* lamp = Make(s, "Lamp");   lamp->AddComponent<Light>();
    GameObject* cam = Make(s, "Eye");     cam->AddComponent<Camera>();
    GameObject* hero = Make(s, "Hero");   hero->AddComponent<Character>();
    GameObject* player = Make(s, "Player"); player->AddComponent<FirstPersonController>();
    GameObject* button = Make(s, "Button"); button->AddComponent<UIButton>();

    {   // Nothing selected: Add, Zoom To, 2D/3D; the scene's Sky and Light, name and a hint.
        const Context c = Of({});
        CHECK(c.kind == Kind::Nothing);
        CHECK(Row(c) == (std::vector<Tool>{Tool::Add, Tool::ZoomTo, Tool::SwitchView2D3D}));
        CHECK(c.HasSection(Section::SceneSkyAndLight) && c.HasSection(Section::SceneName) && c.HasSection(Section::EmptyHint));
        CHECK(!c.HasSection(Section::ObjectHeader) && !c.HasSection(Section::AddPart));
        CHECK(Of({nullptr}).kind == Kind::Nothing);   // a null entry is not a selection
    }
    {   // A 3D object (also an empty one).
        for (const GameObject* g : {cube, empty}) {
            const Context c = Of({g});
            CHECK(c.kind == Kind::Object3D);
            CHECK(Row(c) == (std::vector<Tool>{Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::ZoomTo}));
            CHECK(!c.HasTool(Tool::Axes));   // World / Object axes live in "..."
            CHECK(c.HasSection(Section::ObjectHeader) && c.HasSection(Section::PositionRotationSize));
            CHECK(c.HasSection(Section::PartsBasic) && c.HasSection(Section::AddPart));
            CHECK(!c.HasSection(Section::SceneSkyAndLight));
        }
    }
    {   // A 2D sprite and a tile map.
        const Context c = Of({sprite});
        CHECK(c.kind == Kind::Sprite2D);
        CHECK(Row(c) == (std::vector<Tool>{Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::ZoomTo}));
        CHECK(c.HasSection(Section::SpritePartFirst) && !c.HasSection(Section::PaintTiles));
        const Context t = Of({tiles});
        CHECK(t.kind == Kind::TileMap && t.HasSection(Section::PaintTiles) && t.HasSection(Section::SpritePartFirst));
    }
    {   // A light: Move, Turn, Zoom To; the Light Part first.
        const Context c = Of({lamp});
        CHECK(c.kind == Kind::Light);
        CHECK(Row(c) == (std::vector<Tool>{Tool::Move, Tool::Turn, Tool::ZoomTo}));
        CHECK(c.HasSection(Section::LightPartFirst) && !c.HasTool(Tool::Size) && !c.HasTool(Tool::Snap));
    }
    {   // A camera: Look through; the Camera Part and the camera directors.
        const Context c = Of({cam});
        CHECK(c.kind == Kind::Camera);
        CHECK(Row(c) == (std::vector<Tool>{Tool::Move, Tool::Turn, Tool::ZoomTo, Tool::LookThrough}));
        CHECK(c.HasSection(Section::CameraPartFirst) && c.HasSection(Section::CameraDirectors));
    }
    {   // A character or a player: Pose.
        for (const GameObject* g : {hero, player}) {
            const Context c = Of({g});
            CHECK(c.kind == Kind::Character);
            CHECK(Row(c) == (std::vector<Tool>{Tool::Move, Tool::Turn, Tool::Pose, Tool::ZoomTo}));
            CHECK(c.HasSection(Section::CharacterPartFirst));
        }
    }
    {   // A screen widget: Move, Size, Snap, guides; no Turn, no Position / Rotation / Size block.
        const Context c = Of({button});
        CHECK(c.kind == Kind::UiElement);
        CHECK(Row(c) == (std::vector<Tool>{Tool::Move, Tool::Size, Tool::Snap, Tool::Guides}));
        CHECK(c.HasSection(Section::WidgetPartFirst) && !c.HasSection(Section::PositionRotationSize));
    }
    {   // Several objects: the shared Parts and the "different" note; Group joins the row.
        const Context c = Of({cube, lamp, cam});
        CHECK(c.kind == Kind::Several);
        CHECK(Row(c) == (std::vector<Tool>{Tool::Move, Tool::Turn, Tool::Size, Tool::Snap, Tool::ZoomTo, Tool::Group}));
        CHECK(c.HasSection(Section::SharedParts) && c.HasSection(Section::DifferentNote) && !c.HasSection(Section::AddPart));
    }
    {   // Shape editing: the Modeling window's own bar, no row tools.
        Mode m; m.shapeEditing = true;
        const Context c = Of({cube}, m);
        CHECK(c.tools.empty() && c.HasSection(Section::ShapeTools));
    }
    {   // Playing: the same tools, dimmed, with the play note first.
        Mode m; m.playing = true;
        const Context c = Of({cube}, m);
        CHECK(c.dimTools && c.HasTool(Tool::Move) && c.sections.front() == Section::PlayNote);
        CHECK(!Of({cube}).dimTools);
    }
    {   // A file selected in Files: no tools, its import settings.
        Mode m; m.fileSelected = true;
        const Context c = Of({}, m);
        CHECK(c.tools.empty() && c.HasSection(Section::ImportSettings) && !c.HasSection(Section::SceneSkyAndLight));
    }
    {   // Nothing lost: for every context each tool is in the row or in the "..." list, exactly once.
        std::vector<Context> all = {Of({}), Of({cube}), Of({sprite}), Of({tiles}), Of({lamp}), Of({cam}), Of({hero}), Of({button}), Of({cube, lamp})};
        Mode m1; m1.shapeEditing = true; all.push_back(Of({cube}, m1));
        Mode m2; m2.fileSelected = true; all.push_back(Of({}, m2));
        for (const Context& c : all) {
            for (Tool t : AllTools()) CHECK(c.HasTool(t) != (std::find(c.menuOnly.begin(), c.menuOnly.end(), t) != c.menuOnly.end()));
            CHECK(c.tools.size() + c.menuOnly.size() == AllTools().size());
        }
    }
    {   // Plain words (rule 19f).
        CHECK(std::string(ToolWord(Tool::Turn)) == "Turn" && std::string(ToolWord(Tool::Size)) == "Size" && std::string(ToolWord(Tool::ZoomTo)) == "Zoom To");
    }
    return 0;
}
