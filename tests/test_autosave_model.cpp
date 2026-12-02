// The editor's autosave model (editor/AutosaveModel.hpp, in okay_editor_core): the File > Autosave settings, the recovery
// copy written after N seconds of unsaved edits, nothing written for a clean scene, the copy dropped once the work is saved,
// a simulated crash (the session's lock left behind) offering the copy at the next start, Restore putting the scene back,
// Discard deleting it, and "Also save the real file". No window and no ImGui: the desktop editor and the mobile app run this.
#include "test_framework.hpp"
#include "AutosaveModel.hpp"
#include "EditorState.hpp"
#include "okay/Scene/SceneSerializer.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace okay;
using okay::editor::EditorState;
namespace as = okay::editor::autosave;
namespace docrec = okay::editor::docrec;

namespace {

std::string Fresh(const std::string& name) {
    const fs::path p = fs::temp_directory_path() / ("okay_autosave_model_" + name);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p.string();
}

// One run of the editor on the recovery folder `dir`. `previousAlive` answers "is the previous run's process still there?".
std::unique_ptr<as::Model> Editor(const std::string& dir, const std::string& session, bool previousAlive) {
    okay::RecoveryManager::Config cfg = as::DefaultConfig(dir);
    cfg.sessionId = session;   // one process plays every run here, so each gets its own name
    auto m = std::make_unique<as::Model>(cfg);
    m->Recovery().SetProcessProbe([previousAlive](long) { return previousAlive; });
    return m;
}

}  // namespace

int main() {
    RUN_SUITE("settings: the frozen keys of okay_settings.txt");
    {
        as::Settings s;
        CHECK(s.enabled && s.intervalSec == 30.0f && !s.alsoSaveRealFile);
        CHECK(s.Apply("docautosave", 2) && s.intervalSec == 5.0f);       // clamped to 5..600
        CHECK(s.Apply("docautosave", 9000) && s.intervalSec == 600.0f);
        CHECK(s.Apply("docautosave", 45) && s.intervalSec == 45.0f);
        CHECK(s.Apply("autosavetofile", 1) && s.alsoSaveRealFile);
        CHECK(!s.Apply("showgrid", 1));                                  // not ours
        CHECK(s.Write() == "docautosave 45\nautosavetofile 1\n");
        as::Settings back;
        CHECK(back.Apply("docautosave", 45) && back.Apply("autosavetofile", 1));
        CHECK(back.Write() == s.Write());
    }

    RUN_SUITE("a copy after N seconds of unsaved edits, none for a clean scene");
    const std::string dir = Fresh("crash");
    std::string crashedText;
    {
        EditorState ed;
        ed.NewScene();
        auto m = Editor(dir, "first", true);
        m->hooks.collectDocs = [](std::vector<docrec::Buffer>& docs) { docs.push_back({"script", "Assets/Scripts/a.okayscript", "print(1)"}); };
        CHECK(m->Start(ed));
        CHECK(m->Offers().empty());                                      // a first run: nothing to offer
        as::Settings s;
        s.intervalSec = 10.0f;
        ed.dirty = false;
        m->hooks.collectDocs = nullptr;
        for (int i = 0; i < 30; ++i) CHECK(!m->Tick(1.0f, 100.0 + i, s));   // clean scene, no documents: nothing is written
        CHECK(m->Recovery().AutosaveCount() == 0);
        CHECK(m->LastAutosave() == 0.0);

        ed.CreateEmpty("Edited Crate");                                  // an edit: the scene is unsaved now
        CHECK(ed.dirty);
        crashedText = SceneSerializer::Serialize(ed.scene());
        m->hooks.collectDocs = [](std::vector<docrec::Buffer>& docs) { docs.push_back({"script", "Assets/Scripts/a.okayscript", "print(1)"}); };
        int written = 0;
        for (int i = 0; i < 9; ++i) written += m->Tick(1.0f, 200.0 + i, s) ? 1 : 0;
        CHECK(written == 0);                                             // 9 s: not yet
        CHECK(m->Tick(1.0f, 209.0, s));                                  // 10 s: written
        CHECK(m->Recovery().AutosaveCount() == 1);
        CHECK(m->LastAutosave() == 209.0);

        as::Settings off = s;
        off.enabled = false;
        for (int i = 0; i < 30; ++i) CHECK(!m->Tick(1.0f, 300.0 + i, off));   // File > Autosave > Enabled off: nothing
        m->FocusLost(off);
        CHECK(m->Recovery().AutosaveCount() == 1);
        // The editor is killed here: no End(), so the session's lock stays behind.
    }

    RUN_SUITE("after a simulated crash the copy is offered; Restore brings the scene back");
    {
        EditorState ed;
        ed.NewScene();
        CHECK(ed.scene().Find("Edited Crate") == nullptr);
        auto m = Editor(dir, "second", false);                           // the crashed run's process is gone
        CHECK(m->Start(ed));
        CHECK(m->Offers().size() == 1);
        const docrec::Offer& o = m->Offers().front();
        CHECK(o.readable);
        CHECK(o.docs.size() == 2);                                       // the scene and the script
        int scripts = 0;
        docrec::RestoreSinks sinks;
        sinks.script = [&scripts](const docrec::Buffer& b, std::string&) { scripts += b.text == "print(1)" ? 1 : 0; return true; };
        const docrec::RestoreOutcome r = m->RestoreFront(ed, sinks);
        CHECK(r.Ok());
        CHECK(r.restored == 2 && scripts == 1);
        CHECK(ed.scene().Find("Edited Crate") != nullptr);               // the unsaved edit is back
        CHECK(ed.dirty);                                                 // and still unsaved
        CHECK(m->Offers().size() == 1);                                  // still there until the host answers it
        CHECK(m->DiscardFront() == 0);                                   // restored: the copy goes
        CHECK(m->Offers().empty());
        m->End(true);
    }

    RUN_SUITE("Discard deletes the copy; a clean exit leaves nothing to offer");
    {
        const std::string d2 = Fresh("discard");
        {
            EditorState ed;
            ed.NewScene();
            auto m = Editor(d2, "a", true);
            CHECK(m->Start(ed));
            ed.CreateEmpty("Lost");
            as::Settings s;
            m->FocusLost(s);                                             // alt-tab writes at once
            CHECK(m->Recovery().AutosaveCount() == 1);
        }
        {
            EditorState ed;
            ed.NewScene();
            auto m = Editor(d2, "b", false);
            CHECK(m->Start(ed));
            CHECK(m->Offers().size() == 1);
            CHECK(m->DiscardFront() == 0);
            CHECK(m->Offers().empty());
            m->End(true);
        }
        {
            EditorState ed;
            ed.NewScene();
            auto m = Editor(d2, "c", false);
            CHECK(m->Start(ed));
            CHECK(m->Offers().empty());                                  // discarded and cleanly closed: nothing comes back
            m->End(true);
        }
    }

    RUN_SUITE("saved work drops the copies; Also save the real file asks the host");
    {
        const std::string d3 = Fresh("saved");
        EditorState ed;
        ed.NewScene();
        auto m = Editor(d3, "a", true);
        bool unsaved = true;
        int realSaves = 0;
        m->hooks.anyUnsaved = [&unsaved] { return unsaved; };
        m->hooks.saveRealFiles = [&realSaves] { ++realSaves; };
        CHECK(m->Start(ed));
        ed.CreateEmpty("Box");
        as::Settings s;
        s.intervalSec = 5.0f;
        s.alsoSaveRealFile = true;
        for (int i = 0; i < 5; ++i) m->Tick(1.0f, 10.0 + i, s);
        CHECK(m->Recovery().AutosaveCount() == 1 && realSaves == 1);
        CHECK(!m->Recovery().FindRecoverable(true).empty());
        unsaved = false;                                                 // the person saved
        for (int i = 0; i < 20; ++i) m->UnsavedCheck();                  // checked every 20th frame
        CHECK(m->Recovery().FindRecoverable(true).empty());              // OnSaved: this session's copies are gone
        m->End(true);
    }

    RUN_SUITE("the scene buffer: none while playing or in prefab mode");
    {
        EditorState ed;
        ed.NewScene();
        docrec::Buffer b;
        ed.dirty = false;
        CHECK(!as::Model::SceneBuffer(ed, b));
        ed.CreateEmpty("X");
        CHECK(as::Model::SceneBuffer(ed, b) && b.kind == "scene" && b.key == "untitled-scene");
        CHECK(b.text.find("X") != std::string::npos);
    }

    TEST_MAIN_RESULT();
}
