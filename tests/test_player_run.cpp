// The player as a function (player/PlayerRun.hpp, okay_player_run): what the mobile app's in-app player calls. A project made
// from a template (shared/ProjectCreate.hpp's list, built by the editor's own CreateProject) runs headless for N frames from its
// project folder, not an exported game; every frame's numbers arrive (the F3 overlay text and milliseconds per system); a script
// forced to fail shows in the error list with its line; a scene that is not there shows as a load error; the debug views
// toggle without F keys; the frame callback can stop the run.
#include "test_framework.hpp"
#include "EditorState.hpp"
#include "PlayerRun.hpp"
#include "ProjectCreate.hpp"
#include "TemplateTable.hpp"
#include "okay/Components/ScriptComponent.hpp"
#include "okay/Scene/SceneSerializer.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using okay::editor::EditorState;
namespace pl = okay::player;

namespace {

// A project from the "3D Scene" template, with one object whose script fails every frame at line 4.
fs::path MakeProject(const std::string& name, bool failingScript) {
    const fs::path where = fs::temp_directory_path() / "okay_player_run";
    std::error_code ec;
    fs::remove_all(where / name, ec);
    fs::create_directories(where, ec);
    const okayproj::Plan plan = okayproj::PlanProject(where.string(), name);
    CHECK(plan.ok());
    CHECK(okayproj::FindTemplate("3D Scene") != nullptr);
    EditorState ed;
    const EditorState::NewProjectResult made = ed.CreateProject(plan.root.string(), plan.folder, oked::FindBuilder("3D Scene"),
        [](const std::string& root, std::string& err) {   // a project.okayproj, so the player sees a project folder
            return okayproj::WriteTextAtomic(okayproj::SettingsPath(root), "engine_version 2.0.0\n", &err);
        });
    CHECK(made.ok);
    if (failingScript) {
        okay::GameObject* go = ed.CreateEmpty("Broken Script");
        auto* sc = go->AddComponent<okay::ScriptComponent>("okayscript");
        sc->LoadSource("var n = 0\nfunction on_update(dt) {\n  n = n + 1\n  no_such_function(n)\n}\n");
        CHECK(ed.Save(made.scene));
    }
    return fs::path(made.root);
}

}  // namespace

int main() {
    RUN_SUITE("a template project runs headless from its folder; stats arrive every frame");
    const fs::path root = MakeProject("RunMe", true);
    CHECK(okayproj::HasSettingsFile(root));
    CHECK(!okayproj::MainScene(root.string()).empty());
    std::vector<pl::FrameStats> seen;
    pl::RunOptions o;
    o.gameDir = root.string();
    o.headless = true;
    o.frames = 30;
    o.args = {"--save-dir", (root / "Saves").string()};
    o.onFrame = [&seen](const pl::FrameStats& s) { seen.push_back(s); return true; };
    CHECK(pl::Run(o) == 0);
    CHECK(seen.size() == 30);
    CHECK(!seen.empty() && seen.front().frame == 1 && seen.back().frame == 30);
    CHECK(!seen.empty() && seen.back().dt > 0.016f && seen.back().dt < 0.017f);
    CHECK(!seen.empty() && !seen.back().overlayLines.empty());   // the F3 frame page's text
    bool fps = false;
    for (const std::string& l : seen.empty() ? std::vector<std::string>() : seen.back().overlayLines) fps = fps || l.find("FPS") != std::string::npos || l.find("fps") != std::string::npos;
    CHECK(fps);
    CHECK(!seen.empty() && !seen.back().systems.empty());       // ms per system
    CHECK(pl::LastStats().frame == 30);

    RUN_SUITE("the forced script error is in the list, with its line, once with a count");
    {
        const std::vector<pl::ErrorItem> errs = pl::Errors();
        const pl::ErrorItem* script = nullptr;
        for (const pl::ErrorItem& e : errs) if (e.kind == pl::ErrorItem::Kind::Script && !e.warning) { script = &e; break; }
        CHECK(script != nullptr);
        if (script) {
            std::cout << "  script error: " << script->message << " (line " << script->line << ", x" << script->repeat << ")\n";
            CHECK(script->line == 4);
            CHECK(script->repeat > 1);   // every frame logs it; the list shows it once
        }
        pl::ClearErrors();
        CHECK(pl::Errors().empty());
    }

    RUN_SUITE("a scene that is not there: a load error; the callback stops the run");
    {
        int frames = 0;
        pl::RunOptions o2;
        o2.gameDir = root.string();
        o2.scene = (root / "Assets" / "Scenes" / "Nope.okayscene").string();
        o2.headless = true;
        o2.frames = 100;
        o2.args = {"--save-dir", (root / "Saves").string()};
        o2.onFrame = [&frames](const pl::FrameStats&) { return ++frames < 5; };
        CHECK(pl::Run(o2) == 0);
        CHECK(frames == 5);
        bool load = false;
        for (const pl::ErrorItem& e : pl::Errors()) load = load || e.kind == pl::ErrorItem::Kind::Load;
        CHECK(load);
    }

    RUN_SUITE("the error kinds");
    {
        CHECK(pl::ClassifyError("OkayScript update(): line 4: no function") == pl::ErrorItem::Kind::Script);
        CHECK(pl::ClassifyError("[script] boom") == pl::ErrorItem::Kind::Script);
        CHECK(pl::ClassifyError("[scene] could not load 'a.okayscene': cannot open a.okayscene") == pl::ErrorItem::Kind::Load);
        CHECK(pl::ClassifyError("Audio Source: can't read Assets/a.wav") == pl::ErrorItem::Kind::MissingAsset);
        CHECK(pl::ClassifyError("texture not found: Assets/x.png") == pl::ErrorItem::Kind::MissingAsset);
        CHECK(pl::ClassifyError("something else") == pl::ErrorItem::Kind::Other);
        CHECK(std::string(pl::KindName(pl::ErrorItem::Kind::MissingAsset)) == "Missing file");
    }

    RUN_SUITE("the debug views without F keys");
    {
        pl::SetOverlay(pl::Overlay::Off);
        CHECK(pl::CycleOverlay() == pl::Overlay::Frame);
        CHECK(pl::CycleOverlay() == pl::Overlay::Systems);
        CHECK(pl::CycleOverlay() == pl::Overlay::Off);
        pl::SetErrorListOpen(true);
        CHECK(pl::ErrorListOpen());
        pl::SetErrorListOpen(false);
        // The headless run allowed the console (nothing draws it there): the toggle opens and closes it.
        CHECK(pl::ToggleConsole());
        CHECK(pl::ConsoleOpen());
        CHECK(!pl::ToggleConsole());
    }

    std::error_code ec;
    fs::remove_all(fs::temp_directory_path() / "okay_player_run", ec);
    TEST_MAIN_RESULT();
}
