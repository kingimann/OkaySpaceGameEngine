// Engine C interface, the editor part (okay/CApi/okay.h okay_editor_open): the editor's own state with no window, wrapped in
// the editor's own Automation host, the way `okay mcp --headless` opens it (tools/okay-cli/Automation.cpp OpenHeadless):
// EditorState with the project folder set and its scene loaded, EditorHost over it, the editor's commands registered. So a
// caller gets the editor's commands (object.create, undo, scene.save, prefab.*, vs.*...) with the editor's undo history,
// through okay_automation_run, and no second copy of any of them. A project's scene is found by the launcher's own rule
// (okayproj::SceneIn). Our own code.
#include "CApiInternal.hpp"

#include "AutomationEditor.hpp"   // editor/: EditorHost, RegisterEditorCommands
#include "EditorState.hpp"
#include "ProjectList.hpp"        // shared/: okayproj::SceneIn, the launcher's "which scene is this project's"

#include <filesystem>
#include <memory>

namespace {

struct EditorSource final : okay::capi::SceneSource {
    okay::editor::EditorState ed;
    std::unique_ptr<oked::automation::EditorHost> editorHost;
    EditorSource() : editorHost(new oked::automation::EditorHost(ed, "capi")) {}
    okay::Scene& scene() override { return ed.scene(); }
    okay::automation::Host& host() override { return *editorHost; }
    bool Load(const std::string& path, std::string& err) override { return ed.Load(path, &err); }
    void Empty(const std::string&) override { ed.NewScene(); }
    bool RunsGame() const override { return false; }
};

}  // namespace

void okay::capi::RegisterEditorCommandsOnce() { oked::automation::RegisterEditorCommands(); }

extern "C" okay_engine* okay_editor_open(const char* project_dir, const char* scene) {
    return okay::capi::GuardPtr<okay_engine>([&]() -> okay_engine* {
        namespace fs = std::filesystem;
        std::unique_ptr<EditorSource> src(new EditorSource());
        std::string root;
        if (project_dir && *project_dir) {
            std::error_code ec;
            if (!fs::is_directory(fs::u8path(project_dir), ec)) { okay::capi::Fail(OKAY_ERR_NOT_FOUND, std::string("no such project folder: ") + project_dir); return nullptr; }
            root = project_dir;
            src->ed.setProjectDir(root);
        }
        std::string start = scene && *scene ? scene : std::string();
        if (!start.empty() && !root.empty()) {   // a scene named inside the project
            std::error_code ec;
            for (const char* sub : {"/", "/Assets/"})
                if (!fs::exists(fs::u8path(start), ec) && fs::exists(fs::u8path(root + sub + start), ec)) start = root + sub + start;
        }
        if (start.empty() && !root.empty()) {
            const std::string own = okayproj::SceneIn(fs::u8path(root));
            std::error_code ec;
            if (!own.empty() && fs::exists(fs::u8path(own), ec)) start = own;
        }
        if (!start.empty()) {
            std::string err;
            if (!src->ed.Load(start, &err)) { okay::capi::Fail(OKAY_ERR, "could not open " + start + ": " + err); return nullptr; }
        }
        okay_engine_desc d{};
        d.title = "OkaySpace editor";
        d.headless = 1;
        return okay::capi::EngineOver(std::move(src), &d);
    });
}
