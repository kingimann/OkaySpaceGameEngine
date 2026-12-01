// The Engine C interface (okay/CApi/okay.h, engine/src/CApi): every call through the C header only, as a C or Rust program
// makes them. The engine headless (a scene file loaded, objects made, found, moved and destroyed, keys fed and read, the frame
// loop, a picture), Automation commands by name with JSON (scene.hierarchy on this host; object.create is the editor's and is
// not in this program, which is what round 2's editor library adds), the launcher's data on a temporary folder (an exported
// game played with a stand-in player and the play recorded, a project, an installed version checked by Verify files and
// found changed, news, launcher.cfg settings kept line by line, the download queue), and the header compiled as C.
// No window is opened (the OkayUI part is run by the Rust launcher's screenshot under Xvfb, not here).
#define OKAYUI_HOST_PLATFORM 1
#include "test_framework.hpp"
#include "OkayUIHost.hpp"            // the touch feed the Rust launcher's window gets on a phone
#include "okay/CApi/okay.h"

#include "InstallVerify.hpp"            // okayverify::HashFile: the record's checksums
#include "okayinstall/Manifest.hpp"     // okayinstall::WriteRecord: an install record as the Versions page leaves one
#include "okay/Platform/Platform.hpp"    // okay::platform::DelayMs

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

extern "C" int okay_capi_c_check(void);

namespace fs = std::filesystem;

namespace {

void Write(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << text;
}
std::string Read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
std::string Take(char* s) {
    std::string r = s ? s : "";
    okay_string_free(s);
    return r;
}

void TestCHeader() {
    RUN_SUITE("the header compiles as C and a C function runs the engine");
    CHECK(okay_capi_c_check() == 1);
    CHECK(okay_capi_version() == OKAY_CAPI_VERSION);
}

void TestEngine(const fs::path& tmp) {
    RUN_SUITE("engine: scene file, objects, transforms, input, frame loop, picture, Automation");
    okay_engine_desc d{};
    d.headless = 1;
    d.width = 160;
    d.height = 90;
    okay_engine* e = okay_engine_create(&d);
    CHECK(e != nullptr);
    if (!e) return;

    // A real scene file from the repository loads (and keeps its objects); a missing one fails with a reason.
    CHECK(okay_engine_load_scene(e, OKAY_SOURCE_DIR "/examples/input/input_playground.okayscene") == OKAY_OK);
    CHECK(okay_object_count(e) > 1);
    CHECK(okay_engine_load_scene(e, (tmp / "missing.okayscene").string().c_str()) == OKAY_ERR);
    CHECK(std::strstr(okay_last_error(), "missing.okayscene") != nullptr);

    CHECK(okay_engine_empty_scene(e, "Test") == OKAY_OK);
    const okay_object cube = okay_object_create(e, "Cube");
    CHECK(cube != 0);
    CHECK(okay_object_find(e, "Cube") == cube);
    CHECK(okay_object_find(e, "Nobody") == 0 && std::strstr(okay_last_error(), "Nobody") != nullptr);
    char name[3];
    CHECK(okay_object_name(e, cube, name, sizeof name) == 4 && std::string(name) == "Cu");   // cut, NUL-terminated, full length back
    const float pos[3] = {1.5f, -2.0f, 3.25f}, rot[3] = {0.0f, 90.0f, 0.0f}, scl[3] = {2.0f, 2.0f, 2.0f};
    float got[3] = {0, 0, 0};
    CHECK(okay_object_set_position(e, cube, pos) == OKAY_OK && okay_object_get_position(e, cube, got) == OKAY_OK);
    CHECK_NEAR(got[0], 1.5f, 1e-5f); CHECK_NEAR(got[1], -2.0f, 1e-5f); CHECK_NEAR(got[2], 3.25f, 1e-5f);
    CHECK(okay_object_set_rotation(e, cube, rot) == OKAY_OK && okay_object_get_rotation(e, cube, got) == OKAY_OK);
    CHECK_NEAR(got[1], 90.0f, 1e-3f);
    CHECK(okay_object_set_scale(e, cube, scl) == OKAY_OK && okay_object_get_scale(e, cube, got) == OKAY_OK);
    CHECK_NEAR(got[0], 2.0f, 1e-6f);
    CHECK(okay_object_get_position(e, 0, got) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_object_set_position(nullptr, cube, pos) == OKAY_ERR_NOT_FOUND);

    // Keys fed headless: down on the first frame, held, then released.
    CHECK(okay_input_set_keys(e, "w shift") == OKAY_OK);
    CHECK(okay_engine_step(e, 1.0f / 60.0f) == 1);
    CHECK(okay_key_held(e, "w") == 1 && okay_key_pressed(e, "w") == 1 && okay_key_held(e, "shift") == 1);
    CHECK(okay_engine_step(e, 1.0f / 60.0f) == 1);
    CHECK(okay_key_held(e, "w") == 1 && okay_key_pressed(e, "w") == 0);
    CHECK(okay_input_set_keys(e, "") == OKAY_OK && okay_engine_step(e, 1.0f / 60.0f) == 1);
    CHECK(okay_key_held(e, "w") == 0 && okay_key_released(e, "w") == 1);
    CHECK(okay_input_set_keys(e, "w notakey") == OKAY_ERR_ARGUMENT);
    CHECK(okay_key_held(e, "notakey") == 0 && std::strstr(okay_last_error(), "notakey") != nullptr);
    float mx = -1, my = -1;
    CHECK(okay_mouse_position(e, &mx, &my) == OKAY_OK);

    // The frame loop with a per-frame function: it moves the cube one unit a frame and stops after 5 frames.
    struct Ctx { okay_object obj; int calls; } ctx{cube, 0};
    const float zero[3] = {0, 0, 0};
    okay_object_set_position(e, cube, zero);
    const int frames = okay_engine_run(e, [](okay_engine* en, float, void* user) -> int {
        Ctx* c = static_cast<Ctx*>(user);
        float p[3];
        okay_object_get_position(en, c->obj, p);
        p[0] += 1.0f;
        okay_object_set_position(en, c->obj, p);
        return ++c->calls < 6 ? 1 : 0;
    }, &ctx, 0);
    CHECK(frames == 5 && ctx.calls == 6);
    okay_object_get_position(e, cube, got);
    CHECK_NEAR(got[0], 6.0f, 1e-5f);
    CHECK(okay_engine_run(e, nullptr, nullptr, 3) == 3);

    // A picture of the scene from its camera, as a PNG.
    const fs::path png = tmp / "scene.png";
    CHECK(okay_engine_capture_png(e, png.string().c_str(), 64, 36) == OKAY_OK);
    CHECK(Read(png).compare(0, 4, "\x89PNG") == 0);

    // Automation by name with JSON: the engine's commands run on this scene.
    const std::string h = Take(okay_automation_run(e, "scene.hierarchy", "{}"));
    CHECK(h.find("\"ok\":true") != std::string::npos && h.find("Cube") != std::string::npos);
    const std::string c = Take(okay_automation_run(e, "object.create", "{\"kind\":\"cube\",\"name\":\"Made\"}"));
    CHECK(c.find("\"ok\":false") != std::string::npos);   // the editor's command: not in a program without the editor (round 2)
    CHECK(okay_automation_run(e, "scene.hierarchy", "{not json") == nullptr && std::strstr(okay_last_error(), "JSON") != nullptr);
    const std::string list = Take(okay_automation_list("scene."));
    CHECK(list.find("\"scene.hierarchy\"") != std::string::npos && list.find("\"transform.get\"") == std::string::npos);

    CHECK(okay_object_destroy(e, cube) == OKAY_OK);
    CHECK(okay_engine_step(e, 1.0f / 60.0f) == 1);
    CHECK(okay_object_find(e, "Cube") == 0);
    okay_engine_quit(e);
    CHECK(okay_engine_step(e, 1.0f / 60.0f) == 0);
    okay_engine_destroy(e);
    okay_engine_destroy(nullptr);
}

void TestLauncher(const fs::path& tmp) {
    RUN_SUITE("launcher: library and Play, projects, versions and Verify files, news, settings, downloads");
    const fs::path dir = tmp / "launcher";
    // An exported game (program + Data/game.okayconfig + scene) under games/, as the editor's Build writes one.
    const fs::path game = dir / "games" / "Starfall";
    Write(game / "Starfall", "MZ");
    fs::permissions(game / "Starfall", fs::perms::owner_exec, fs::perm_options::add);
    Write(game / "Data" / "game.okayconfig", "title=Starfall\n");
    Write(game / "Data" / "Main.okayscene", "{}");
    // A project in Projects/.
    Write(dir / "Projects" / "Moss" / "Assets" / "Moss.okayscene", "{}");
    Write(dir / "Projects" / "Moss" / "project.okayproj", "engine_version=2.900.0\n");
    // news.cfg as the launcher records release notes.
    Write(dir / "news.cfg", "v\tv2.910.0\nl\t- Faster start\nl\tNew Versions page\nv\tv2.909.0\nl\tFixes\n");
    Write(dir / "launcher.cfg", "theme=2\n# a comment\nfav=x\n");
#if !defined(_WIN32)
    // A stand-in player that writes down what it was asked to play.
    Write(dir / "okay-player", "#!/bin/sh\necho \"$1\" > \"" + (dir / "played.txt").string() + "\"\n");
    fs::permissions(dir / "okay-player", fs::perms::owner_exec, fs::perm_options::add);
#endif
    // An installed editor version with the install record the Versions page leaves.
    const fs::path vdir = dir / "Versions" / "2.900.0";
#if defined(_WIN32)
    const std::string editorRel = "Tools/OkayEngine.exe";
#else
    const std::string editorRel = "Tools/OkayEngine";
#endif
    Write(vdir / editorRel, "editor bytes");
    {
        okayinstall::Record r;
        r.manifest.product = "okayspace";
        r.manifest.displayName = "OkaySpace";
        r.manifest.version = "2.900.0";
        okayinstall::Component comp;
        comp.id = "editor";
        comp.name = "Editor";
        comp.required = true;
        r.manifest.components.push_back(comp);
        okayinstall::FileEntry f;
        f.path = editorRel;
        f.size = 12;
        f.component = "editor";
        CHECK(okayverify::HashFile(vdir / editorRel, f.sha256, {}, {}));
        r.manifest.files.push_back(f);
        r.selected.insert("editor");
        r.installedAt = "2026-12-01T00:00:00Z";
        Write(vdir / ".okayinstall" / "record.json", okayinstall::WriteRecord(r));
    }

    CHECK(okay_launcher_open((tmp / "nowhere").string().c_str()) == nullptr && okay_last_error()[0] != '\0');
    okay_launcher* l = okay_launcher_open(dir.string().c_str());
    CHECK(l != nullptr);
    if (!l) return;
    CHECK(std::string(okay_launcher_data_dir(l)) == dir.u8string());

    // The library holds the exported game (not the project).
    CHECK(okay_launcher_game_count(l) == 1);
    okay_game_info g{};
    CHECK(okay_launcher_game(l, 0, &g) == OKAY_OK && std::string(g.title) == "Starfall" && g.web == 0 && g.plays == 0);
    CHECK(okay_launcher_game(l, 1, &g) == OKAY_ERR_ARGUMENT);
#if !defined(_WIN32)
    CHECK(okay_launcher_play(l, 0) == OKAY_OK);
    CHECK(std::string(okay_launcher_message(l)).find("Starfall") != std::string::npos);
    CHECK(Read(dir / "launcher.cfg").find("recent=") != std::string::npos);   // the play is in the launcher's history
    CHECK(okay_launcher_game(l, 0, &g) == OKAY_OK && g.plays == 1 && g.last_played > 0);
    for (int i = 0; i < 300 && !fs::exists(dir / "played.txt"); ++i) okay::platform::DelayMs(10);   // the stand-in starts on its own
    CHECK(Read(dir / "played.txt").find("Main.okayscene") != std::string::npos);
#endif

    // Projects with their editor version.
    CHECK(okay_launcher_project_count(l) == 1);
    okay_project_info p{};
    CHECK(okay_launcher_project(l, 0, &p) == OKAY_OK && std::string(p.name) == "Moss" && std::string(p.version) == "2.900.0");
    CHECK(std::string(p.scene).find("Moss.okayscene") != std::string::npos);
    CHECK(okay_launcher_open_project(l, 0) == OKAY_ERR_NOT_FOUND);   // no editor beside this launcher: said so, nothing started
    CHECK(std::string(okay_launcher_message(l)).find("editor") != std::string::npos);

    // Installed versions and Verify files: fine, then a changed file is found.
    CHECK(okay_launcher_version_count(l) == 1);
    okay_version_info v{};
    CHECK(okay_launcher_version(l, 0, &v) == OKAY_OK && std::string(v.version) == "2.900.0");
    CHECK(okay_launcher_verify_version(l, 0) == OKAY_OK);
    const std::string okSummary = okay_launcher_message(l);
    CHECK(okSummary.find("2.900.0") == 0);
    Write(vdir / editorRel, "editor BYTES");   // same size, other bytes
    CHECK(okay_launcher_verify_version(l, 0) == OKAY_ERR);
    CHECK(std::string(okay_launcher_message(l)) != okSummary);
    std::printf("  verify summaries: [%s] / [%s]\n", okSummary.c_str(), okay_launcher_message(l));

    // News cards, newest release first, the "- " dropped.
    CHECK(okay_launcher_news_count(l) == 3);
    okay_news_info n{};
    CHECK(okay_launcher_news(l, 0, &n) == OKAY_OK && std::string(n.title) == "Faster start" && std::string(n.line) == "What's new in v2.910.0");

    // Settings: read, written under the shared lock, every other line kept.
    CHECK(Take(okay_launcher_setting_get(l, "theme")) == "2");
    CHECK(okay_launcher_setting_get(l, "nothing") == nullptr);
    CHECK(okay_launcher_setting_set(l, "theme", "3") == OKAY_OK && okay_launcher_setting_set(l, "projects_dir", (dir / "Projects").string().c_str()) == OKAY_OK);
    const std::string cfg = Read(dir / "launcher.cfg");
    CHECK(cfg.find("theme=3\n# a comment\nfav=x\n") == 0 && cfg.find("projects_dir=") != std::string::npos);
    CHECK(okay_launcher_setting_set(l, "bad\nkey", "1") == OKAY_ERR_ARGUMENT);
    CHECK(okay_launcher_refresh(l) == OKAY_OK && okay_launcher_project_count(l) == 1);

    // The download queue: added, listed, cancelled (nothing is fetched: no Pump).
    const int id = okay_launcher_download_add(l, "http://127.0.0.1:9/pack.zip", "Pack");
    CHECK(id > 0 && okay_launcher_download_count(l) >= 1);
    okay_download_info di{};
    CHECK(okay_launcher_download(l, okay_launcher_download_count(l) - 1, &di) == OKAY_OK && std::string(di.title) == "Pack");
    CHECK(okay_launcher_download_cancel(l, id) == OKAY_OK);

    // Sign-in and the single-instance lock answer (their values depend on the machine).
    const int s = okay_launcher_signed_in(l);
    CHECK(s == 0 || s == 1);
    okay_launcher_close(l);
    okay_launcher_close(nullptr);
}


void TestTouch() {
    RUN_SUITE("OkayUI host: a finger is the left button (a tap clicks), a drag scrolls, a second finger is ignored");
    okayuihost::platform::EventCollector c;
    okay::platform::Event e;
    e.type = okay::platform::EventType::FingerDown; e.fingerId = 7; e.fx = 0.25f; e.fy = 0.5f;
    c.Feed(e);
    e.type = okay::platform::EventType::FingerUp;   // up before the frame: still one click
    c.Feed(e);
    OkayUI::Input in = c.Build(400.0f, 800.0f);
    CHECK(in.mouseDown && in.mouseX == 100.0f && in.mouseY == 400.0f);
    in = c.Build(400.0f, 800.0f);
    CHECK(!in.mouseDown);
    e.type = okay::platform::EventType::FingerDown; e.fingerId = 8; e.fx = 0.5f; e.fy = 0.5f; c.Feed(e);
    okay::platform::Event other = e; other.fingerId = 9; other.fx = 0.9f; c.Feed(other);   // a second finger moves nothing
    e.type = okay::platform::EventType::FingerMotion; e.fy = 0.55f; c.Feed(e);           // dragged down 40 px on an 800 px screen
    in = c.Build(400.0f, 800.0f);
    CHECK(in.mouseDown && in.mouseX == 200.0f);
    CHECK_NEAR(in.wheel, 1.0f, 1e-4f);
    e.type = okay::platform::EventType::FingerUp; c.Feed(e);
    CHECK(!c.Build(400.0f, 800.0f).mouseDown);
}

}  // namespace

int main() {
    const fs::path tmp = fs::temp_directory_path() / ("okay_capi_test_" + std::to_string((long long)std::time(nullptr)));
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);
    TestCHeader();
    TestTouch();
    TestEngine(tmp);
    TestLauncher(tmp);
    fs::remove_all(tmp, ec);
    TEST_MAIN_RESULT();
}
