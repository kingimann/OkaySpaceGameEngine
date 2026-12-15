// The Engine C interface (okay/CApi/okay.h, engine/src/CApi): every call through the C header only, as a C or Rust program
// makes them. The engine headless (a scene file loaded, objects and transforms read and changed through Automation, keys fed
// and read, the frame loop, a picture), the editor's state through okay_editor_open (object.create, undo, redo, scene.save,
// a phone's logic editor: vs.attach, blocks and wires, details, the Add Block list, a recipe run in Play),
// the JSON readers, the account against a fake server (sign-in, profile, a friend request, notifications, deleting),
// the launcher's data on a temporary folder (an exported game played with a stand-in player and the play
// recorded, a project, an installed version checked by Verify files and found changed, news, launcher.cfg settings kept line
// by line, the download queue), the touch feed, and the header compiled as C. No window is opened (the OkayUI part is run
// by the Rust launcher's screenshots under Xvfb, not here).
#define OKAYUI_HOST_PLATFORM 1
#include "test_framework.hpp"
#include "OkayUIHost.hpp"            // the touch feed the Rust launcher's window gets on a phone
#include "AppIcon.hpp"               // okay::AppIconRgba / AppLaunchRgba: the app icon and the launch screen
#include "okay/CApi/okay.h"
#include <Okay.hpp>                  // a Scene with a NetworkManager: a real server in this process answers the pings
#include <algorithm>
#include "okay/Platform/Account/AccountDetail.hpp"   // Sha256Hex: the fake server names stored contents by it
#include "fake_cloud_rows.hpp"         // the cloud tables' rows, as the fake answers them

#include "InstallVerify.hpp"            // okayverify::HashFile: the record's checksums
#include "okayinstall/Manifest.hpp"     // okayinstall::WriteRecord: an install record as the Versions page leaves one
#include "okay/Platform/Platform.hpp"    // okay::platform::DelayMs
#include "okay/Platform/Mobile.hpp"      // okay::mobile::Desktop: the fake phone services (the photo picker, the app updater's installer and links)
#include "ContentManifest.hpp"           // shared/: the app content's signed manifest (Live Updates)
#include "ContentPublish.hpp"            // shared/: ScanFolder (a publisher's folder)
#include "UpdateSignature.hpp"           // shared/: the app versions list's signature (the launcher's format)

#include <map>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <functional>
#include <string>
#include <tuple>
#include <vector>

extern "C" int okay_capi_c_check(void);
void TestProfileSettings(const std::filesystem::path& tmp);   // test_capi_profile.cpp
void TestEditor2D(const std::filesystem::path& tmp);          // test_capi_2d.cpp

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

double Num(const std::string& json, const char* path) {
    double v = -12345.0;
    okay_json_number(json.c_str(), path, &v);
    return v;
}
std::string Run(okay_engine* e, const char* command, const std::string& args) { return Take(okay_automation_run(e, command, args.c_str())); }

void TestJson() {
    RUN_SUITE("JSON readers: the engine's own parser, paths of keys and indexes");
    const char* j = "{\"ok\":true,\"data\":{\"position\":{\"x\":1.5,\"y\":-2},\"objects\":[{\"id\":\"ab\"},{\"id\":\"cd\"}],\"name\":\"Lamp\"}}";
    double v = 0;
    CHECK(okay_json_number(j, "data.position.x", &v) == OKAY_OK && v == 1.5);
    CHECK(okay_json_number(j, "ok", &v) == OKAY_OK && v == 1.0);
    CHECK(okay_json_number(j, "data.name", &v) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_json_number(j, "data.nothing.x", &v) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_json_number("{oops", "a", &v) == OKAY_ERR_ARGUMENT);
    CHECK(Take(okay_json_text(j, "data.objects.1.id")) == "cd");
    CHECK(Take(okay_json_text(j, "data.position")) == "{\"x\":1.5,\"y\":-2}");
    CHECK(okay_json_text(j, "data.objects.7") == nullptr);
    CHECK(okay_json_text(j, "data.objects.x") == nullptr);
}

void TestEngine(const fs::path& tmp) {
    RUN_SUITE("engine: a scene file, Automation as the one route to objects and transforms, input, frame loop, picture");
    okay_engine_desc d{};
    d.headless = 1;
    d.width = 160;
    d.height = 90;
    okay_engine* e = okay_engine_create(&d);
    CHECK(e != nullptr);
    if (!e) return;

    // A real scene file from the repository loads; a missing one fails with a reason.
    CHECK(okay_engine_load_scene(e, OKAY_SOURCE_DIR "/examples/input/input_playground.okayscene") == OKAY_OK);
    CHECK(Num(Run(e, "scene.info", "{}"), "data.objects") > 1);
    CHECK(okay_engine_load_scene(e, (tmp / "missing.okayscene").string().c_str()) == OKAY_ERR);
    CHECK(std::strstr(okay_last_error(), "missing.okayscene") != nullptr);
    CHECK(okay_engine_load_scene(e, OKAY_SOURCE_DIR "/examples/input/input_playground.okayscene") == OKAY_OK);

    // Objects and transforms through the engine's Automation commands.
    const std::string h = Run(e, "scene.hierarchy", "{}");
    CHECK(h.find("\"ok\":true") != std::string::npos && h.find("Main Camera") != std::string::npos);
    CHECK(Num(Run(e, "transform.set", "{\"object\":\"Main Camera\",\"position\":[1.5,-2,3.25],\"rotation\":[0,90,0]}"), "ok") == 1.0);
    const std::string t = Run(e, "transform.get", "{\"object\":\"Main Camera\"}");
    CHECK_NEAR(Num(t, "data.position.x"), 1.5, 1e-5); CHECK_NEAR(Num(t, "data.position.z"), 3.25, 1e-5);
    CHECK_NEAR(Num(t, "data.rotation.y"), 90.0, 1e-3);
    CHECK(Take(okay_json_text(Run(e, "transform.get", "{\"object\":\"Nobody\"}").c_str(), "error.code")) == "not_found");
    // object.create is the editor's command: a plain engine has no editor state.
    CHECK(Num(Run(e, "object.create", "{\"kind\":\"cube\",\"name\":\"Made\"}"), "ok") == 0.0);
    CHECK(okay_automation_run(e, "scene.hierarchy", "{not json") == nullptr && std::strstr(okay_last_error(), "JSON") != nullptr);
    const std::string list = Take(okay_automation_list("scene."));
    CHECK(list.find("\"scene.hierarchy\"") != std::string::npos && list.find("\"transform.get\"") == std::string::npos);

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

    // The frame loop with a per-frame function that moves the camera one unit a frame through transform.set, 5 frames.
    Run(e, "transform.set", "{\"object\":\"Main Camera\",\"position\":[0,0,0]}");
    int calls = 0;
    const int frames = okay_engine_run(e, [](okay_engine* en, float, void* user) -> int {
        int* c = static_cast<int*>(user);
        double x = 0;
        char* got = okay_automation_run(en, "transform.get", "{\"object\":\"Main Camera\"}");
        okay_json_number(got, "data.position.x", &x);
        okay_string_free(got);
        const std::string set = "{\"object\":\"Main Camera\",\"position\":[" + std::to_string(x + 1.0) + ",0,0]}";
        okay_string_free(okay_automation_run(en, "transform.set", set.c_str()));
        return ++*c < 6 ? 1 : 0;
    }, &calls, 0);
    CHECK(frames == 5 && calls == 6);
    CHECK_NEAR(Num(Run(e, "transform.get", "{\"object\":\"Main Camera\"}"), "data.position.x"), 6.0, 1e-5);
    CHECK(okay_engine_run(e, nullptr, nullptr, 3) == 3);

    // A picture of the scene from its camera, as a PNG.
    const fs::path png = tmp / "scene.png";
    CHECK(okay_engine_capture_png(e, png.string().c_str(), 64, 36) == OKAY_OK);
    CHECK(Read(png).compare(0, 4, "\x89PNG") == 0);

    CHECK(okay_engine_empty_scene(e, "Empty") == OKAY_OK);
    CHECK(Run(e, "scene.hierarchy", "{}").find("Main Camera") != std::string::npos);   // an empty game scene gets a camera
    okay_engine_quit(e);
    CHECK(okay_engine_step(e, 1.0f / 60.0f) == 0);
    okay_engine_destroy(e);
    okay_engine_destroy(nullptr);
}

void TestEditor(const fs::path& tmp) {
    RUN_SUITE("editor: okay_editor_open, the editor's commands with undo and save through Automation");
    const fs::path proj = tmp / "EditProj";
    std::error_code ec;
    fs::create_directories(proj / "Assets", ec);
    Write(proj / "project.okayproj", "engine_version=2.900.0\n");
    CHECK(okay_editor_open((tmp / "nope").string().c_str(), nullptr) == nullptr);
    okay_engine* ed = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(ed != nullptr);
    if (!ed) return;
    const std::string made = Run(ed, "object.create", "{\"kind\":\"cube\",\"name\":\"Made\",\"position\":[1,2,3]}");
    CHECK(Num(made, "ok") == 1.0);
    const std::string id = Take(okay_json_text(made.c_str(), "data.id"));
    CHECK(!id.empty());
    CHECK(Run(ed, "scene.hierarchy", "{}").find("Made") != std::string::npos);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"" + id + "\"}"), "data.position.y"), 2.0, 1e-5);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Run(ed, "scene.hierarchy", "{}").find("Made") == std::string::npos);
    CHECK(Num(Run(ed, "undo.redo", "{}"), "ok") == 1.0);
    CHECK(Run(ed, "scene.hierarchy", "{}").find("Made") != std::string::npos);
    CHECK(okay_engine_step(ed, 1.0f / 60.0f) == 1);   // an editor step reads input and draws; it does not play the scene
    const fs::path saved = proj / "Assets" / "EditProj.okayscene";
    CHECK(Num(Run(ed, "scene.save", "{\"path\":\"" + saved.generic_string() + "\"}"), "ok") == 1.0);
    CHECK(Read(saved).find("Made") != std::string::npos);
    okay_engine_destroy(ed);
    // Opened again: the project's own scene (the launcher's rule) with the saved cube.
    okay_engine* again = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(again != nullptr && Run(again, "scene.hierarchy", "{}").find("Made") != std::string::npos);
    okay_engine_destroy(again);
}

/// The pixel at (x, y) of a w-wide picture.
std::uint32_t Px(const std::uint32_t* p, int w, int x, int y) { return p[(std::size_t)y * w + x]; }
/// How many records of `kind` an overlay holds.
int CountKind(const std::vector<float>& v, int n, int kind) {
    int c = 0;
    for (int i = 0; i + OKAY_VIEW_RECORD <= n; i += OKAY_VIEW_RECORD) if ((int)v[(std::size_t)i] == kind) ++c;
    return c;
}

void TestSceneView(const fs::path& tmp) {
    RUN_SUITE("the editor's Scene view: picture, touch camera, picking, handles that drag as one undo step, Play and back");
    const fs::path proj = tmp / "ViewProj";
    std::error_code ec;
    fs::create_directories(proj / "Assets", ec);
    Write(proj / "project.okayproj", "engine_version=2.900.0\n");
    okay_engine* plain = okay_engine_create(nullptr);
    CHECK(okay_view_render(plain, 32, 32, OKAY_VIEW_EDITOR) == nullptr && std::strstr(okay_last_error(), "editor") != nullptr);
    CHECK(okay_view_orbit(plain, 1, 1) == OKAY_ERR_ARGUMENT && okay_view_handle_at(plain, 0, 90, 1, 1) == -1);
    okay_engine_destroy(plain);
    CHECK(okay_view_zoom(nullptr, 2) == OKAY_ERR_ARGUMENT);
    okay_engine* ed = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(ed != nullptr);
    if (!ed) return;
    const int W = 160, H = 120;
    // an empty scene: sky only, the same colour along a row
    const std::uint32_t* sky = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(sky != nullptr);
    if (!sky) { okay_engine_destroy(ed); return; }
    CHECK((Px(sky, W, 0, 0) >> 24) == 255u && Px(sky, W, 0, 0) == Px(sky, W, W - 1, 0) && Px(sky, W, 0, 0) != Px(sky, W, 0, H - 1));
    CHECK(okay_view_render(ed, 0, 10, OKAY_VIEW_EDITOR) == nullptr);
    // a cube at the middle of the world, the camera on it
    const std::string made = Run(ed, "object.create", "{\"kind\":\"cube\",\"name\":\"Box\",\"position\":[0,0,0]}");
    const std::string id = Take(okay_json_text(made.c_str(), "data.id"));
    CHECK(!id.empty());
    CHECK(okay_view_frame_selected(ed) == OKAY_OK);
    const std::uint32_t* px = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    CHECK(px != nullptr && Px(px, W, W / 2, H / 2) != Px(px, W, 2, H / 2));   // the cube covers the middle, not the edge
    // tap the middle: the cube; tap the corner: nothing, and the selection is cleared
    CHECK(okay_view_pick(ed, 3, 3) == OKAY_ERR_NOT_FOUND);
    CHECK(Run(ed, "editor.selection", "{}").find(id) == std::string::npos);
    CHECK(okay_view_pick(ed, W / 2.0f, H / 2.0f) == OKAY_OK);
    CHECK(Take(okay_json_text(Run(ed, "editor.selection", "{}").c_str(), "data.primary")) == id);
    // the overlay: the box around the selection, three handles and their ends, the centre
    std::vector<float> ov(4000);
    int n = okay_view_overlay(ed, OKAY_TOOL_MOVE, 40.0f, ov.data(), (int)ov.size());
    CHECK(n > 0 && n % OKAY_VIEW_RECORD == 0 && n <= (int)ov.size());
    CHECK(CountKind(ov, n, OKAY_VIEW_OUTLINE) == 12);
    CHECK(CountKind(ov, n, OKAY_VIEW_HANDLE_X) == 1 && CountKind(ov, n, OKAY_VIEW_TIP_Y) == 1 && CountKind(ov, n, OKAY_VIEW_CENTRE) == 1);
    CHECK(okay_view_overlay(ed, OKAY_TOOL_ROTATE, 40.0f, nullptr, 0) > n);   // rings are many segments
    // the X handle's end: found there, nothing far away
    float tx = 0, ty = 0;
    for (int i = 0; i + OKAY_VIEW_RECORD <= n; i += OKAY_VIEW_RECORD)
        if ((int)ov[(std::size_t)i] == OKAY_VIEW_TIP_X) { tx = ov[(std::size_t)i + 1]; ty = ov[(std::size_t)i + 2]; }
    CHECK(okay_view_handle_at(ed, OKAY_TOOL_MOVE, 40.0f, tx, ty) == 0);
    CHECK(okay_view_handle_at(ed, OKAY_TOOL_MOVE, 40.0f, 1, H - 1) == -1);
    // drag it to the right: the cube moves along X only; lifting makes one undo step
    CHECK(okay_view_drag_begin(ed, OKAY_TOOL_MOVE, 0, tx, ty) == OKAY_OK);
    CHECK(okay_view_drag_move(ed, tx + 30, ty) == OKAY_OK);
    const double midX = Num(Run(ed, "transform.get", "{\"object\":\"" + id + "\"}"), "data.position.x");
    CHECK(midX > 0.05);
    CHECK(okay_view_drag_end(ed, 1) == OKAY_OK);
    const std::string t1 = Run(ed, "transform.get", "{\"object\":\"" + id + "\"}");
    CHECK_NEAR(Num(t1, "data.position.x"), midX, 1e-4);
    CHECK_NEAR(Num(t1, "data.position.y"), 0.0, 1e-4);
    CHECK_NEAR(Num(t1, "data.position.z"), 0.0, 1e-4);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"" + id + "\"}"), "data.position.x"), 0.0, 1e-4);
    CHECK(Num(Run(ed, "undo.redo", "{}"), "ok") == 1.0);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"" + id + "\"}"), "data.position.x"), midX, 1e-4);
    // a drag let go of with keep = 0 puts it back and adds no step
    CHECK(okay_view_drag_begin(ed, OKAY_TOOL_SIZE, 1, tx, ty) == OKAY_OK);
    okay_view_drag_move(ed, tx, ty - 40);
    CHECK(okay_view_drag_end(ed, 0) == OKAY_OK);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"" + id + "\"}"), "data.scale.y"), 1.0, 1e-4);
    CHECK(okay_view_drag_move(ed, 1, 1) == OKAY_ERR_ARGUMENT && okay_view_drag_end(ed, 1) == OKAY_ERR_ARGUMENT);
    CHECK(okay_view_drag_begin(ed, OKAY_TOOL_MOVE, 5, 1, 1) == OKAY_ERR_ARGUMENT);
    // turning: the rotate tool's ring turns the cube about Y
    okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    n = okay_view_overlay(ed, OKAY_TOOL_ROTATE, 40.0f, ov.data(), (int)ov.size());
    float rx = 0, ry = 0;
    for (int i = 0; i + OKAY_VIEW_RECORD <= n; i += OKAY_VIEW_RECORD)
        if ((int)ov[(std::size_t)i] == OKAY_VIEW_TIP_Y) { rx = ov[(std::size_t)i + 1]; ry = ov[(std::size_t)i + 2]; }
    CHECK(okay_view_drag_begin(ed, OKAY_TOOL_ROTATE, 1, rx, ry) == OKAY_OK);
    okay_view_drag_move(ed, rx - 25, ry + 8);
    CHECK(okay_view_drag_end(ed, 1) == OKAY_OK);
    CHECK(std::fabs(Num(Run(ed, "transform.get", "{\"object\":\"" + id + "\"}"), "data.rotation.y")) > 1.0);
    // the camera: orbit, pan and zoom change the picture; zoom refuses a bad factor
    okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    const std::uint32_t mid = Px(okay_view_render(ed, W, H, OKAY_VIEW_EDITOR), W, W / 2, H / 2);
    CHECK(okay_view_zoom(ed, 0.0f) == OKAY_ERR_ARGUMENT && okay_view_zoom(ed, 0.05f) == OKAY_OK);
    CHECK(okay_view_orbit(ed, 30, 10) == OKAY_OK && okay_view_pan(ed, 40, 0) == OKAY_OK);
    CHECK(Px(okay_view_render(ed, W, H, OKAY_VIEW_EDITOR), W, W / 2, H / 2) != mid);
    // Sharp on a phone (okay_view_render_scaled): W x H points at 3 pixels per point. A still view is drawn at the screen's
    // pixels; while the camera moves it is drawn with fewer (here a fixed 1 per point) and comes back sharp once it is still;
    // an unchanged view is not drawn again; picking and the overlay stay in points.
    {
        CHECK(okay_view_quality(ed, 0.1f, 0.1f, 20.0f) == OKAY_ERR_ARGUMENT && okay_view_quality(ed, 0.0f, 9.0f, 20.0f) == OKAY_ERR_ARGUMENT);
        CHECK(okay_view_quality(ed, 1.0f, 0.3f, 20.0f) == OKAY_OK);
        okay_view_picture p{};
        CHECK(okay_view_render_scaled(ed, W, H, 0.1f, OKAY_VIEW_EDITOR, &p) == OKAY_ERR_ARGUMENT && p.pixels == nullptr);
        CHECK(okay_view_frame_selected(ed) == OKAY_OK);   // the cube in the middle again
        okay::platform::DelayMs(400);   // still for longer than the settle time
        CHECK(okay_view_render_scaled(ed, W, H, 3.0f, OKAY_VIEW_EDITOR, &p) == OKAY_OK);
        CHECK(p.pixels != nullptr && p.width == W * 3 && p.height == H * 3 && p.scale == 3.0f);
        CHECK(p.flags == (OKAY_VIEW_SHARP | OKAY_VIEW_NEW));
        const std::uint32_t* sharp = p.pixels;
        CHECK(Px(sharp, p.width, p.width / 2, p.height / 2) != Px(sharp, p.width, 3, p.height / 2));   // the cube in the middle
        okay_view_picture q{};
        CHECK(okay_view_render_scaled(ed, W, H, 3.0f, OKAY_VIEW_EDITOR, &q) == OKAY_OK);
        CHECK(q.flags == OKAY_VIEW_SHARP && q.pixels == sharp && q.width == W * 3);   // nothing changed: not drawn again
        CHECK(okay_view_orbit(ed, 4, 0) == OKAY_OK);
        CHECK(okay_view_render_scaled(ed, W, H, 3.0f, OKAY_VIEW_EDITOR, &q) == OKAY_OK);
        CHECK(q.flags == OKAY_VIEW_NEW && q.width == W && q.height == H && q.scale == 1.0f);   // moving: 1 pixel per point
        okay_view_picture r{};
        CHECK(okay_view_render_scaled(ed, W, H, 3.0f, OKAY_VIEW_EDITOR, &r) == OKAY_OK);
        CHECK(r.flags == 0 && r.width == W);   // still settling, nothing moved: the same rough picture, not drawn again
        okay::platform::DelayMs(400);
        CHECK(okay_view_render_scaled(ed, W, H, 3.0f, OKAY_VIEW_EDITOR, &r) == OKAY_OK);
        CHECK(r.flags == (OKAY_VIEW_SHARP | OKAY_VIEW_NEW) && r.width == W * 3 && r.height == H * 3);   // refined to full
        // a command may change the scene: drawn again even though the camera did not move
        Run(ed, "editor.selection", "{}");
        CHECK(okay_view_render_scaled(ed, W, H, 3.0f, OKAY_VIEW_EDITOR, &r) == OKAY_OK && (r.flags & OKAY_VIEW_NEW) != 0);
        // the sharp picture at 1 pixel per point is the plain one, pixel for pixel
        okay_view_picture one{};
        CHECK(okay_view_render_scaled(ed, W, H, 1.0f, OKAY_VIEW_EDITOR, &one) == OKAY_OK && one.width == W);
        const std::vector<std::uint32_t> a(one.pixels, one.pixels + W * H);
        const std::uint32_t* plain = okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
        CHECK(plain != nullptr && std::vector<std::uint32_t>(plain, plain + W * H) == a);
        // picking still measures in points after a 3x picture
        CHECK(okay_view_render_scaled(ed, W, H, 3.0f, OKAY_VIEW_EDITOR, &r) == OKAY_OK);
        CHECK(okay_view_pick(ed, W / 2.0f, H / 2.0f) == OKAY_OK && okay_view_pick(ed, 2, 2) == OKAY_ERR_NOT_FOUND);
        CHECK(okay_view_quality(ed, 0.0f, 0.15f, 20.0f) == OKAY_OK);   // back to the defaults
    }
    // object.kinds and object.create's add-menu ids: a point light is a Light
    const std::string kinds = Run(ed, "object.kinds", "{}");
    CHECK(kinds.find("\"light:point\"") != std::string::npos && kinds.find("\"mesh:Torus\"") != std::string::npos);
    const std::string lamp = Run(ed, "object.create", "{\"kind\":\"light:point\"}");
    CHECK(Num(lamp, "ok") == 1.0 && lamp.find("Light") != std::string::npos);
    CHECK(Take(okay_json_text(Run(ed, "object.create", "{\"kind\":\"mesh:Nope\"}").c_str(), "error.code")) == "invalid_params");
    // Play from the game's camera and back: the scene is as it was
    Run(ed, "object.create", "{\"kind\":\"camera\",\"name\":\"Cam\",\"position\":[0,1,8]}");
    const std::string before = Run(ed, "scene.hierarchy", "{}");
    CHECK(Num(Run(ed, "play.start", "{}"), "ok") == 1.0);
    CHECK(okay_view_render(ed, W, H, OKAY_VIEW_GAME) != nullptr);
    CHECK(okay_view_pick(ed, 1, 1) == OKAY_ERR_REFUSED);
    CHECK(Num(Run(ed, "play.step", "{\"frames\":3,\"mouse\":{\"x\":10,\"y\":10,\"buttons\":[0]}}"), "ok") == 1.0);
    CHECK(Num(Run(ed, "play.stop", "{}"), "ok") == 1.0);
    CHECK(Run(ed, "scene.hierarchy", "{}") == before);
    okay_engine_destroy(ed);

    // Autosave: a copy of unsaved work, closed without saving, offered at the next start and brought back
    const fs::path rec = tmp / "recovery";
    okay_engine* a = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(okay_editor_autosave_start(a, rec.string().c_str(), 30.0f) == 0);
    CHECK(okay_editor_autosave_answer(a, 1) == OKAY_ERR_NOT_FOUND);
    CHECK(Num(Run(a, "object.create", "{\"kind\":\"sphere\",\"name\":\"Keep Me\"}"), "ok") == 1.0);
    CHECK(okay_editor_autosave_tick(a, 0.1f) == 0);   // not yet: the interval has not passed
    CHECK(okay_editor_autosave_now(a) == OKAY_OK);
    okay_engine_destroy(a);   // closed with the work unsaved: the copy stays
    okay_engine* b = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(Run(b, "scene.hierarchy", "{}").find("Keep Me") == std::string::npos);
    CHECK(okay_editor_autosave_start(b, rec.string().c_str(), 30.0f) == 1);
    CHECK(okay_editor_autosave_answer(b, 1) == OKAY_OK);
    CHECK(Run(b, "scene.hierarchy", "{}").find("Keep Me") != std::string::npos);
    CHECK(Num(Run(b, "undo.history", "{}"), "data.unsaved") == 1.0);
    CHECK(okay_editor_autosave_answer(b, 0) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_editor_autosave_start(nullptr, rec.string().c_str(), 30.0f) == -1);
    okay_engine_destroy(b);
}

/// A JSON string for `s` (paths with backslashes on Windows).
std::string Quoted(const std::string& s) {
    std::string o = "\"";
    for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
    return o + "\"";
}
/// How many items the array at `path` holds.
int Count(const std::string& json, const std::string& path) {
    int n = 0;
    while (true) {
        char* t = okay_json_text(json.c_str(), (path + "." + std::to_string(n)).c_str());
        if (!t) return n;
        okay_string_free(t);
        ++n;
    }
}

void TestLogic(const fs::path& tmp) {
    RUN_SUITE("logic on a phone: vs.attach gives an object its graph, blocks added, wired, unwired, copied with undo, details to draw, the Add Block list, a recipe that runs in Play");
    const fs::path proj = tmp / "LogicProj";
    std::error_code ec;
    fs::create_directories(proj / "Assets", ec);
    Write(proj / "project.okayproj", "engine_version=2.900.0\n");
    okay_engine* ed = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(ed != nullptr);
    if (!ed) return;
    const std::string hero = Take(okay_json_text(Run(ed, "object.create", "{\"kind\":\"cube\",\"name\":\"Hero\",\"position\":[0,0,0]}").c_str(), "data.id"));
    CHECK(!hero.empty());
    // "Add logic": a new graph in Assets/Logic named after the object, and a Visual Script part that runs it, one undo step
    const std::string att = Run(ed, "vs.attach", "{\"object\":\"Hero\"}");
    CHECK(Num(att, "ok") == 1.0 && Num(att, "data.created") == 1.0);
    const std::string graph = Take(okay_json_text(att.c_str(), "data.graph"));
    CHECK(fs::path(graph).filename() == "Hero.okayvs" && fs::exists(proj / "Assets" / "Logic" / "Hero.okayvs"));
    CHECK(Run(ed, "object.inspect", "{\"object\":\"Hero\"}").find("VisualScriptComponent") != std::string::npos);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Run(ed, "object.inspect", "{\"object\":\"Hero\"}").find("VisualScriptComponent") == std::string::npos);
    CHECK(!fs::exists(proj / "Assets" / "Logic" / "Hero.okayvs"));
    CHECK(Num(Run(ed, "undo.redo", "{}"), "ok") == 1.0);
    CHECK(fs::exists(proj / "Assets" / "Logic" / "Hero.okayvs"));
    // the second time: the graph it already runs
    const std::string again = Run(ed, "vs.attach", "{\"object\":\"Hero\"}");
    CHECK(Num(again, "data.created") == 0.0 && Take(okay_json_text(again.c_str(), "data.graph")) == graph);
    const std::string g = "\"graph\":" + Quoted(graph);
    // blocks: On Start, then Print joined to it (placed beside it and wired, as the Add Block list does)
    const double start = Num(Run(ed, "vs.add_node", "{" + g + ",\"type\":\"OnStart\",\"x\":40,\"y\":40}"), "data.node");
    const std::string pr = Run(ed, "vs.add_node", "{" + g + ",\"type\":\"Print\",\"after\":" + std::to_string((int)start) + "}");
    CHECK(Num(pr, "ok") == 1.0 && Num(pr, "data.wired") == 1.0);
    const int print = (int)Num(pr, "data.node");
    std::string ins = Run(ed, "vs.inspect", "{" + g + "}");
    CHECK(Count(ins, "data.nodes") == 2 && Count(ins, "data.exec") == 1);
    CHECK(Num(ins, "data.nodes.1.x") > Num(ins, "data.nodes.0.x"));
    // take the wire away, Undo puts it back
    CHECK(Num(Run(ed, "vs.disconnect", "{" + g + ",\"kind\":\"exec\",\"from\":" + std::to_string((int)start) + ",\"pin\":0,\"to\":" + std::to_string(print) + "}"), "ok") == 1.0);
    CHECK(Count(Run(ed, "vs.inspect", "{" + g + "}"), "data.exec") == 0);
    CHECK(Take(okay_json_text(Run(ed, "vs.disconnect", "{" + g + ",\"kind\":\"exec\",\"from\":1,\"pin\":0,\"to\":2}").c_str(), "error.code")) == "not_found");
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Count(Run(ed, "vs.inspect", "{" + g + "}"), "data.exec") == 1);
    // a block's menu: Disconnect takes every wire of the block in one step
    CHECK(Num(Run(ed, "vs.disconnect", "{" + g + ",\"kind\":\"all\",\"node\":" + std::to_string(print) + "}"), "ok") == 1.0);
    CHECK(Count(Run(ed, "vs.inspect", "{" + g + "}"), "data.exec") == 0);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Count(Run(ed, "vs.inspect", "{" + g + "}"), "data.exec") == 1);
    // a typed value, then Duplicate copies the block with it
    CHECK(Num(Run(ed, "vs.set_node", "{" + g + ",\"node\":" + std::to_string(print) + ",\"input\":0,\"value\":\"Hi\"}"), "ok") == 1.0);
    const std::string dup = Run(ed, "vs.duplicate", "{" + g + ",\"node\":" + std::to_string(print) + "}");
    CHECK(Num(dup, "ok") == 1.0 && Num(dup, "data.node") > print);
    ins = Run(ed, "vs.inspect", "{" + g + ",\"details\":true}");
    CHECK(Count(ins, "data.nodes") == 3);
    CHECK(Take(okay_json_text(ins.c_str(), "data.nodes.2.inputs.0.value")) == "Hi");
    CHECK(!Take(okay_json_text(ins.c_str(), "data.nodes.1.title")).empty());   // the plain title ("Say Text")
    CHECK(Num(ins, "data.nodes.1.execIn") == 1.0 && Num(ins, "data.nodes.0.execIn") == 0.0 && Count(ins, "data.nodes.0.execOut") == 1);
    CHECK(Num(ins, "data.nodes.1.color") > 0.0 && !Take(okay_json_text(ins.c_str(), "data.nodes.1.sentence")).empty());
    CHECK(Take(okay_json_text(ins.c_str(), "data.nodes.1.badge")) == "Ready");
    // a block that needs something says so, in words, on the block
    const int branch = (int)Num(Run(ed, "vs.add_node", "{" + g + ",\"type\":\"Branch\",\"x\":40,\"y\":400}"), "data.node");
    ins = Run(ed, "vs.inspect", "{" + g + ",\"details\":true}");
    const std::string badge = Take(okay_json_text(ins.c_str(), "data.nodes.3.badge"));
    CHECK(Num(ins, "data.nodes.3.id") == branch && badge != "Ready" && !Take(okay_json_text(ins.c_str(), "data.nodes.3.sentence")).empty());
    CHECK(Num(Run(ed, "vs.remove_node", "{" + g + ",\"node\":" + std::to_string(branch) + "}"), "ok") == 1.0);
    // the Add Block list: topics, a topic's blocks, a search, the starter blocks first
    const std::string pal = Run(ed, "vs.palette", "{}");
    CHECK(Count(pal, "data.topics") > 10 && Count(pal, "data.blocks") > 5);
    CHECK(Run(ed, "vs.palette", "{\"query\":\"jump\"}").find("\"QbJumpOnKey\"") != std::string::npos);
    const std::string quick = Run(ed, "vs.palette", "{\"topic\":\"Quick blocks\"}");
    CHECK(Count(quick, "data.blocks") > 5 && Take(okay_json_text(quick.c_str(), "data.blocks.0.topic")) == "Quick blocks");
    CHECK(!Take(okay_json_text(quick.c_str(), "data.blocks.0.help")).empty());
    CHECK(Take(okay_json_text(Run(ed, "vs.palette", "{\"topic\":\"Nope\"}").c_str(), "error.code")) == "not_found");
    // a recipe on another object: its graph, the part it needs, and it runs in Play (held arrow keys move it)
    Run(ed, "object.create", "{\"kind\":\"cube\",\"name\":\"Runner\",\"position\":[0,0,0]}");
    const std::string rg = Take(okay_json_text(Run(ed, "vs.attach", "{\"object\":\"Runner\"}").c_str(), "data.graph"));
    const std::string recipes = Run(ed, "vs.recipes", "{}");
    CHECK(recipes.find("Restart when falling") != std::string::npos && recipes.find("Move with arrow keys") != std::string::npos);
    const std::string added = Run(ed, "vs.add_recipe", "{\"graph\":" + Quoted(rg) + ",\"recipe\":\"Move with arrow keys\",\"object\":\"Runner\"}");
    // the recipe's blocks (one or more), all in the graph, no errors
    const int recipeNodes = Count(added, "data.nodes");
    CHECK(Num(added, "ok") == 1.0 && recipeNodes >= 1 && Num(added, "data.errors") == 0.0);
    CHECK(Count(Run(ed, "vs.inspect", "{\"graph\":" + Quoted(rg) + "}"), "data.nodes") == recipeNodes);
    CHECK(Num(Run(ed, "play.start", "{}"), "ok") == 1.0);
    CHECK(Num(Run(ed, "play.step", "{\"frames\":30,\"dt\":0.0166667,\"keys\":[\"right\"]}"), "ok") == 1.0);
    const double ran = Num(Run(ed, "transform.get", "{\"object\":\"Runner\"}"), "data.position.x");
    CHECK(ran > 1.0);
    CHECK(Num(Run(ed, "play.stop", "{}"), "ok") == 1.0);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"Runner\"}"), "data.position.x"), 0.0, 1e-4);
    // a recipe that needs a part adds it (Jump: a physics body); Undo takes the recipe and the part back
    CHECK(Run(ed, "object.inspect", "{\"object\":\"Runner\"}").find("Rigidbody") == std::string::npos);
    const std::string jump = Run(ed, "vs.add_recipe", "{\"graph\":" + Quoted(rg) + ",\"recipe\":\"Jump with Space\",\"object\":\"Runner\"}");
    CHECK(Num(jump, "ok") == 1.0 && Count(jump, "data.nodes") >= 1);
    CHECK(Run(ed, "object.inspect", "{\"object\":\"Runner\"}").find("Rigidbody") != std::string::npos);
    CHECK(Count(Run(ed, "vs.inspect", "{\"graph\":" + Quoted(rg) + "}"), "data.nodes") == recipeNodes + Count(jump, "data.nodes"));
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Run(ed, "object.inspect", "{\"object\":\"Runner\"}").find("Rigidbody") == std::string::npos);
    // Undo again takes the first recipe back: the graph empty again; Play then does not move it
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Count(Run(ed, "vs.inspect", "{\"graph\":" + Quoted(rg) + "}"), "data.nodes") == 0);
    CHECK(Num(Run(ed, "undo.redo", "{}"), "ok") == 1.0 && Count(Run(ed, "vs.inspect", "{\"graph\":" + Quoted(rg) + "}"), "data.nodes") == recipeNodes);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK(Num(Run(ed, "play.start", "{}"), "ok") == 1.0);
    Run(ed, "play.step", "{\"frames\":10,\"keys\":[\"right\"]}");
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"Runner\"}"), "data.position.x"), 0.0, 1e-4);
    Run(ed, "play.stop", "{}");
    CHECK(Take(okay_json_text(Run(ed, "vs.add_recipe", "{\"graph\":" + Quoted(rg) + ",\"recipe\":\"Nope\"}").c_str(), "error.code")) == "not_found");
    okay_engine_destroy(ed);
}

void TestSceneViewEasy(const fs::path& tmp) {
    RUN_SUITE("the touch editor's helpers: the camera read back, Object Templates placed where the camera looks, drop to ground, snapping, a thumbnail");
    const fs::path proj = tmp / "EasyProj";
    std::error_code ec;
    fs::create_directories(proj / "Assets", ec);
    Write(proj / "project.okayproj", "engine_version=2.900.0\n");
    okay_engine* ed = okay_editor_open(proj.string().c_str(), nullptr);
    CHECK(ed != nullptr);
    if (!ed) return;
    const int W = 160, H = 120;
    CHECK(okay_view_render(ed, W, H, OKAY_VIEW_EDITOR) != nullptr);
    // the camera: what it looks at, its angles and distance; orbit turns it by what was asked
    float cam[6] = {0, 0, 0, 0, 0, 0};
    CHECK(okay_view_camera(ed, cam) == OKAY_OK && cam[5] > 0.0f);
    CHECK(okay_view_camera(ed, nullptr) == OKAY_ERR_ARGUMENT && okay_view_camera(nullptr, cam) == OKAY_ERR_ARGUMENT);
    const float yaw0 = cam[3];
    CHECK(okay_view_orbit(ed, 10, 0) == OKAY_OK && okay_view_camera(ed, cam) == OKAY_OK);
    CHECK(std::fabs(std::fmod(cam[3] - yaw0 + 360.0f, 360.0f) - 10.0f) < 1e-3f);
    CHECK(okay_view_pan(ed, 60, 0) == OKAY_OK && okay_view_camera(ed, cam) == OKAY_OK);
    const float tx = cam[0], tz = cam[2];
    CHECK(std::fabs(tx) + std::fabs(tz) > 0.1f);   // the camera looks somewhere else than the world's middle now
    // an Object Template placed with no position goes where the camera looks too, as a new shape does (EditorState::SettleSpawn)
    Write(proj / "Assets" / "Box.okayprefab",
          "okayscene 3\ngameobject 0 \"Crate\"\n  active 1\n  parent -1\n  transform 0 0 0 0 0 0 1 1 1 1\n  mesh \"Cube\" 0.9 0.6 0.3 1 0 \"\" 0\nend\n");
    const std::string placed = Run(ed, "prefab.instantiate", "{\"path\":\"Assets/Box.okayprefab\"}");
    CHECK(Num(placed, "ok") == 1.0);
    std::string t = Run(ed, "transform.get", "{\"object\":\"" + Take(okay_json_text(placed.c_str(), "data.id")) + "\"}");
    CHECK_NEAR(Num(t, "data.position.x"), tx, 1e-3);
    CHECK_NEAR(Num(t, "data.position.z"), tz, 1e-3);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);   // one step, as before
    // a player (the desktop's GameObject > Player Controller) can be made too, and is listed for the Add menu
    CHECK(Run(ed, "object.kinds", "{}").find("\"player:controller\"") != std::string::npos);
    CHECK(Num(Run(ed, "object.create", "{\"kind\":\"player:controller\"}"), "ok") == 1.0);
    CHECK(Run(ed, "scene.hierarchy", "{}").find("Player") != std::string::npos);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    // two cubes made there: the first where the camera looks, on the ground; the second beside it
    const std::string a = Run(ed, "object.create", "{\"kind\":\"cube\",\"name\":\"A\"}");
    const std::string idA = Take(okay_json_text(a.c_str(), "data.id"));
    t = Run(ed, "transform.get", "{\"object\":\"" + idA + "\"}");
    CHECK_NEAR(Num(t, "data.position.x"), tx, 1e-3);
    CHECK_NEAR(Num(t, "data.position.y"), 0.5, 1e-3);
    const std::string b = Run(ed, "object.create", "{\"kind\":\"cube\",\"name\":\"B\"}");
    const std::string idB = Take(okay_json_text(b.c_str(), "data.id"));
    // Drop to ground: from high up onto the cube under it; moved aside, onto the ground; one undo step each
    Run(ed, "transform.set", "{\"object\":\"" + idB + "\",\"position\":[" + std::to_string(tx) + ",5," + std::to_string(tz) + "]}");
    CHECK(okay_view_drop(ed) == OKAY_OK);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"" + idB + "\"}"), "data.position.y"), 1.5, 1e-3);
    Run(ed, "transform.set", "{\"object\":\"" + idB + "\",\"position\":[" + std::to_string(tx + 3.0f) + ",5," + std::to_string(tz) + "]}");
    CHECK(okay_view_drop(ed) == OKAY_OK);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"" + idB + "\"}"), "data.position.y"), 0.5, 1e-3);
    CHECK(Num(Run(ed, "undo.undo", "{}"), "ok") == 1.0);
    CHECK_NEAR(Num(Run(ed, "transform.get", "{\"object\":\"" + idB + "\"}"), "data.position.y"), 5.0, 1e-3);
    // already resting: nothing to do, no step
    CHECK(Num(Run(ed, "undo.redo", "{}"), "ok") == 1.0);
    const std::string steps = Run(ed, "undo.history", "{}");
    CHECK(okay_view_drop(ed) == OKAY_OK);
    CHECK(Run(ed, "undo.history", "{}") == steps);
    Run(ed, "editor.select", "{\"objects\":[]}");
    CHECK(okay_view_drop(ed) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_view_drop(nullptr) == OKAY_ERR_ARGUMENT);
    // snapping (editor.tools' snap, the desktop toolbar's switch): a moved handle lands on the grid
    Run(ed, "editor.select", "{\"objects\":[\"" + idA + "\"]}");
    CHECK(Num(Run(ed, "editor.tools", "{\"snap\":true,\"snapSize\":1}"), "ok") == 1.0);
    CHECK(okay_view_frame_selected(ed) == OKAY_OK && okay_view_render(ed, W, H, OKAY_VIEW_EDITOR) != nullptr);
    std::vector<float> ov(4000);
    int n = okay_view_overlay(ed, OKAY_TOOL_MOVE, 40.0f, ov.data(), (int)ov.size());
    float hx = 0, hy = 0, cx = 0, cy = 0;
    for (int i = 0; i + OKAY_VIEW_RECORD <= n; i += OKAY_VIEW_RECORD) {
        if ((int)ov[(std::size_t)i] == OKAY_VIEW_TIP_X) { hx = ov[(std::size_t)i + 1]; hy = ov[(std::size_t)i + 2]; }
        if ((int)ov[(std::size_t)i] == OKAY_VIEW_CENTRE) { cx = ov[(std::size_t)i + 1]; cy = ov[(std::size_t)i + 2]; }
    }
    CHECK(okay_view_drag_begin(ed, OKAY_TOOL_MOVE, 0, hx, hy) == OKAY_OK);
    CHECK(okay_view_drag_move(ed, hx + 37, hy) == OKAY_OK);
    CHECK(okay_view_drag_end(ed, 1) == OKAY_OK);
    const double sx = Num(Run(ed, "transform.get", "{\"object\":\"" + idA + "\"}"), "data.position.x");
    CHECK(std::fabs(sx - std::round(sx)) < 1e-3 && std::fabs(sx - tx) > 0.5);
    Run(ed, "editor.tools", "{\"snap\":false}");
    // a thumbnail: a PNG of the view, and the view's own size is kept for the taps that follow
    okay_view_render(ed, W, H, OKAY_VIEW_EDITOR);
    n = okay_view_overlay(ed, OKAY_TOOL_MOVE, 40.0f, ov.data(), (int)ov.size());
    for (int i = 0; i + OKAY_VIEW_RECORD <= n; i += OKAY_VIEW_RECORD)
        if ((int)ov[(std::size_t)i] == OKAY_VIEW_CENTRE) { cx = ov[(std::size_t)i + 1]; cy = ov[(std::size_t)i + 2]; }
    const fs::path png = tmp / "thumb" / "view.png";
    CHECK(okay_view_save_png(ed, png.string().c_str(), 64, 40) == OKAY_OK);
    CHECK(Read(png).compare(0, 4, "\x89PNG") == 0);
    n = okay_view_overlay(ed, OKAY_TOOL_MOVE, 40.0f, ov.data(), (int)ov.size());
    for (int i = 0; i + OKAY_VIEW_RECORD <= n; i += OKAY_VIEW_RECORD)
        if ((int)ov[(std::size_t)i] == OKAY_VIEW_CENTRE) { CHECK_NEAR(ov[(std::size_t)i + 1], cx, 1e-3); CHECK_NEAR(ov[(std::size_t)i + 2], cy, 1e-3); }
    CHECK(okay_view_save_png(ed, nullptr, 64, 40) == OKAY_ERR_ARGUMENT && okay_view_save_png(ed, png.string().c_str(), 0, 40) == OKAY_ERR_ARGUMENT);
    // while the game plays: no drop
    Run(ed, "object.create", "{\"kind\":\"camera\",\"name\":\"Cam\",\"position\":[0,1,8]}");
    Run(ed, "editor.select", "{\"objects\":[\"" + idA + "\"]}");
    CHECK(Num(Run(ed, "play.start", "{}"), "ok") == 1.0);
    CHECK(okay_view_drop(ed) == OKAY_ERR_REFUSED);
    Run(ed, "play.stop", "{}");
    okay_engine_destroy(ed);
}

void TestCreateProject(const fs::path& tmp) {
    RUN_SUITE("a new project from a template, in this program, in the projects folder");
    CHECK(okay_project_template_count() >= 3);
    okay_template_info ti{};
    CHECK(okay_project_template(0, &ti) == OKAY_OK && std::string(ti.title) == "3D Scene" && ti.starter == 1);
    CHECK(okay_project_template(-1, &ti) == OKAY_ERR_ARGUMENT && okay_project_template(0, nullptr) == OKAY_ERR_ARGUMENT);
    const fs::path data = tmp / "newproj_data";
    std::error_code ec;
    fs::create_directories(data, ec);
    okay_launcher* l = okay_launcher_open(data.string().c_str());
    CHECK(l != nullptr);
    if (!l) return;
    CHECK(okay_launcher_project_count(l) == 0);
    char* dir = okay_launcher_create_project(l, "My Game", "3D Scene");
    const std::string root = dir ? dir : "";
    okay_string_free(dir);
    CHECK(!root.empty() && fs::is_directory(fs::u8path(root) / "Assets", ec));
    CHECK(Read(fs::u8path(root) / "ProjectSettings" / "project.okayproj").find("engine_version=") != std::string::npos);
    CHECK(fs::exists(fs::u8path(root) / "Assets" / "Scenes" / "My Game.okayscene", ec));
    CHECK(okay_launcher_project_count(l) == 1);
    okay_project_info pi{};
    CHECK(okay_launcher_project(l, 0, &pi) == OKAY_OK && std::string(pi.name) == "My Game");
    CHECK(std::string(okay_launcher_message(l)).find("My Game") != std::string::npos);
    // the same name again: a free name next to it
    char* again = okay_launcher_create_project(l, "My Game", nullptr);
    CHECK(again != nullptr && std::string(again) != root);
    okay_string_free(again);
    // a name that cannot be a folder, and a template that does not exist: refused, nothing made
    CHECK(okay_launcher_create_project(l, "", "Empty") == nullptr && okay_last_error()[0] != '\0');
    CHECK(okay_launcher_create_project(l, "Other", "No Such Template") == nullptr && std::strstr(okay_last_error(), "No Such Template") != nullptr);
    CHECK(!fs::exists(data / "Projects" / "Other", ec));
    // the app's project actions: rename, duplicate, delete (by the list's index)
    auto indexOf = [&](const std::string& name) {
        for (int i = 0; i < okay_launcher_project_count(l); ++i)
            if (okay_launcher_project(l, i, &pi) == OKAY_OK && name == pi.name) return i;
        return -1;
    };
    const int n0 = okay_launcher_project_count(l);
    CHECK(indexOf("Other Game") == -1);
    char* renamed = okay_launcher_create_project(l, "Other Game", "Empty");
    okay_string_free(renamed);
    char* moved = okay_launcher_rename_project(l, indexOf("Other Game"), "Space Race");
    const std::string movedDir = moved ? moved : "";
    okay_string_free(moved);
    CHECK(!movedDir.empty() && fs::is_directory(fs::u8path(movedDir) / "Assets", ec) && !fs::exists(data / "Projects" / "Other Game", ec));
    CHECK(indexOf("Space Race") >= 0 && indexOf("Other Game") == -1 && okay_launcher_project_count(l) == n0 + 1);
    // a name in use, a bad name, a bad index: refused, nothing moved
    CHECK(okay_launcher_rename_project(l, indexOf("Space Race"), "My Game") == nullptr && std::strstr(okay_last_error(), "already") != nullptr);
    CHECK(okay_launcher_rename_project(l, indexOf("Space Race"), "a/b") == nullptr && indexOf("Space Race") >= 0);
    CHECK(okay_launcher_rename_project(l, 999, "X") == nullptr && okay_launcher_rename_project(nullptr, 0, "X") == nullptr);
    char* copy = okay_launcher_duplicate_project(l, indexOf("Space Race"));
    const std::string copyDir = copy ? copy : "";
    okay_string_free(copy);
    CHECK(!copyDir.empty() && copyDir != movedDir && fs::is_directory(fs::u8path(copyDir) / "Assets", ec));
    CHECK(indexOf("Space Race copy") >= 0 && okay_launcher_project_count(l) == n0 + 2);
    CHECK(okay_launcher_duplicate_project(l, -1) == nullptr);
    CHECK(okay_launcher_delete_project(l, indexOf("Space Race copy")) == OKAY_OK);
    CHECK(!fs::exists(fs::u8path(copyDir), ec) && indexOf("Space Race copy") == -1 && okay_launcher_project_count(l) == n0 + 1);
    CHECK(okay_launcher_delete_project(l, 999) == OKAY_ERR_ARGUMENT && okay_launcher_delete_project(nullptr, 0) == OKAY_ERR_ARGUMENT);
    // the editor opens it with the template's objects
    okay_engine* ed = okay_editor_open(root.c_str(), nullptr);
    CHECK(ed != nullptr);
    if (ed) {
        const std::string h = Run(ed, "scene.hierarchy", "{}");
        CHECK(Num(h, "ok") == 1.0 && h.find("\"objects\":[{") != std::string::npos);
        okay_engine_destroy(ed);
    }
    okay_launcher_close(l);
}

void TestLauncher(const fs::path& tmp) {
    RUN_SUITE("launcher: library and Play, projects, versions and Verify files, news, settings, downloads");
    const fs::path dir = tmp / "launcher";
    // An exported game (program + Data/game.okayconfig + scene) under games/, as the editor's Build writes one.
    // The program is named as a Build names it: "Starfall.exe" on Windows (only a .exe is a program there, LibraryScan.hpp),
    // "Starfall" with the execute bit elsewhere.
    const fs::path game = dir / "games" / "Starfall";
#if defined(_WIN32)
    const fs::path gameProgram = game / "Starfall.exe";
#else
    const fs::path gameProgram = game / "Starfall";
#endif
    Write(gameProgram, "MZ");
    fs::permissions(gameProgram, fs::perms::owner_exec, fs::perm_options::add);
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
    int64_t got = -1, all = -1;
    CHECK(okay_launcher_download_size(l, okay_launcher_download_count(l) - 1, &got, &all) == OKAY_OK && got >= 0 && all >= 0);
    CHECK(okay_launcher_download_size(l, 999, &got, &all) != OKAY_OK);
    CHECK(okay_launcher_download_cancel(l, id) == OKAY_OK);

    // Sign-in and the single-instance lock answer (their values depend on the machine).
    const int s = okay_launcher_signed_in(l);
    CHECK(s == 0 || s == 1);
    okay_launcher_close(l);
    okay_launcher_close(nullptr);
}


// ---- the account, against a fake server (okay_account_set_http: no request leaves the process) ----------------------
struct FakeServer {
    int calls = 0;
    std::string lastPatch, lastDeleteBody, deleteAnswer = "404", lastRecover, lastSignUp, lastNewPassword;
    bool accepted = false;
};
const char* const kToken = "eyJhbGciOiJub25lIn0.eyJzdWIiOiJ1LW1lIiwiZXhwIjo0MTAyNDQ0ODAwfQ.sig";   // sub u-me, expires in 2100

void Answer(void* user, const char* method, const char* url, const char* headers, const char* body, okay_http_reply* reply) {
    FakeServer& s = *static_cast<FakeServer*>(user);
    ++s.calls;
    const std::string m = method, u = url, b = body ? body : "";
    (void)headers;
    auto say = [&](int status, const std::string& text) { okay_http_reply_set(reply, status, text.data(), text.size()); };
    if (u.find("/auth/v1/token?grant_type=password") != std::string::npos) {
        if (b.find("\"password\":\"pw-123\"") == std::string::npos) return say(400, "{\"error_description\":\"Invalid login credentials\"}");
        return say(200, std::string("{\"access_token\":\"") + kToken + "\",\"refresh_token\":\"r1\",\"user\":{\"user_metadata\":{\"username\":\"maya\"}}}");
    }
    if (u.find("/auth/v1/signup") != std::string::npos) {
        s.lastSignUp = b;
        if (b.find("taken@example.com") != std::string::npos) return say(422, "{\"msg\":\"User already registered\"}");
        return say(200, std::string("{\"access_token\":\"") + kToken + "\",\"refresh_token\":\"r2\",\"user\":{\"user_metadata\":{\"username\":\"newbie\"}}}");
    }
    if (u.find("/auth/v1/recover") != std::string::npos) { s.lastRecover = b; return say(200, "{}"); }
    if (u.find("/auth/v1/verify") != std::string::npos)
        return b.find("\"123456\"") != std::string::npos ? say(200, "{\"access_token\":\"short-lived\"}") : say(403, "{\"msg\":\"Token has expired or is invalid\"}");
    if (u.find("/auth/v1/user") != std::string::npos && m == "PUT") { s.lastNewPassword = b; return say(200, "{}"); }
    if (u.find("/functions/v1/delete-account") != std::string::npos) {
        s.lastDeleteBody = b;
        return s.deleteAnswer == "ok" ? say(200, "{\"ok\":true}") : say(404, "{}");
    }
    if (u.find("/rest/v1/friendships") != std::string::npos) {
        if (m == "PATCH") { s.accepted = u.find("id=eq.7") != std::string::npos; return say(204, ""); }
        return say(200, std::string("[{\"id\":7,\"requester\":\"u-sam\",\"addressee\":\"u-me\",\"status\":\"") + (s.accepted ? "accepted" : "pending") + "\"}]");
    }
    if (u.find("/rest/v1/game_invites") != std::string::npos) return say(200, "[]");
    if (u.find("/rest/v1/profiles") != std::string::npos) {
        if (m == "PATCH") { s.lastPatch = b; return say(204, ""); }
        if (m == "POST") return say(201, "");
        if (u.find("select=id&") != std::string::npos) return say(200, u.find("username=eq.maya") != std::string::npos ? "[{\"id\":\"u-me\"}]" : "[]");
        if (u.find("id=eq.u-me") != std::string::npos) return say(200, "[{\"username\":\"maya\",\"friend_code\":\"MAYA42\",\"display_name\":\"Maya\",\"bio\":\"Hi\",\"avatar_url\":\"\"}]");
        if (u.find("id=eq.u-sam") != std::string::npos) return say(200, "[{\"username\":\"sam\",\"display_name\":\"Sam\"}]");
        return say(200, "[]");
    }
    // anything else: no answer (the server was not reached)
}

void TestAccount(const fs::path& tmp) {
    RUN_SUITE("account: sign-in, profile, a friend request accepted, notifications, deleting (fake server)");
    const fs::path data = tmp / "account", config = data / "config";
    Write(data / "account_server.txt", "https://fake.supabase.test\n");
    Write(data / "account_apikey.txt", "anon-key\n");
    CHECK(okay_account_open((tmp / "nowhere").string().c_str(), nullptr) == nullptr);
    okay_account* a = okay_account_open(data.string().c_str(), config.string().c_str());
    CHECK(a != nullptr);
    if (!a) return;
    FakeServer srv;
    CHECK(okay_account_set_http(a, &Answer, &srv) == OKAY_OK);
    CHECK(okay_account_online(a) == 1 && okay_account_signed_in(a) == 0 && std::string(okay_account_username(a)).empty());
    okay_profile_info p{};
    CHECK(okay_account_profile(a, &p) == OKAY_ERR_REFUSED);
    CHECK(okay_account_sign_in(a, "maya@example.com", "wrong-pw") == OKAY_ERR);
    CHECK(std::string(okay_account_message(a)).find("Invalid login credentials") != std::string::npos);
    CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);
    CHECK(okay_account_signed_in(a) == 1 && std::string(okay_account_username(a)) == "maya");
    CHECK(fs::exists(config / "session.txt"));

    CHECK(okay_account_profile(a, &p) == OKAY_OK);
    CHECK(std::string(p.display_name) == "Maya" && std::string(p.bio) == "Hi" && std::string(p.friend_code) == "MAYA42");
    okay_profile_info change{};
    change.bio = "Builds moss games";
    change.accent = -1;
    CHECK(okay_account_set_profile(a, &change) == OKAY_OK);
    CHECK(srv.lastPatch.find("\"bio\":\"Builds moss games\"") != std::string::npos && srv.lastPatch.find("display_name") == std::string::npos);

    CHECK(okay_account_friends_refresh(a) == OKAY_OK);
    CHECK(okay_account_friend_count(a) == 1);
    okay_friend_info fr{};
    CHECK(okay_account_friend(a, 0, &fr) == OKAY_OK && fr.pending == 1 && fr.incoming == 1 && fr.row == 7 && std::string(fr.name) == "Sam");
    CHECK(okay_account_friend(a, 1, &fr) == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_invites_refresh(a) == OKAY_OK && okay_account_invite_count(a) == 0);
    CHECK(okay_account_notifications_refresh(a) == OKAY_OK);
    CHECK(okay_account_notification_count(a) == 1);
    okay_notification_info n{};
    CHECK(okay_account_notification(a, 0, &n) == OKAY_OK && std::string(n.key) == "friend-requests" && n.read == 0);
    CHECK(Read(data / "notifications.cfg").find("1 person wants to be your friend.") != std::string::npos);
    CHECK(okay_account_notification_read(a, "friend-requests") == OKAY_OK);
    CHECK(okay_account_notification(a, 0, &n) == OKAY_OK && n.read == 1);
    CHECK(okay_account_friend_accept(a, 7) == OKAY_OK && srv.accepted);
    CHECK(okay_account_friends_refresh(a) == OKAY_OK && okay_account_friend(a, 0, &fr) == OKAY_OK && fr.pending == 0);
    CHECK(okay_account_notifications_refresh(a) == OKAY_OK && okay_account_notification_count(a) == 0);

    // Deleting: refused until confirmed (nothing sent), a server without the function, then the real thing.
    const int before = srv.calls;
    CHECK(okay_account_delete_ready(a, "maya", "pw-123", 0) == 0);
    CHECK(okay_account_delete_ready(a, " MAYA ", "pw-123", 1) == 1);
    CHECK(okay_account_delete(a, "sam", "pw-123", 1) == OKAY_ERR_REFUSED && srv.calls == before);
    CHECK(okay_account_delete(a, "maya", "pw-123", 1) == OKAY_ERR);
    CHECK(std::string(okay_account_message(a)).find("not set up on this server") != std::string::npos);
    CHECK(srv.lastDeleteBody.find("\"confirm_username\":\"maya\"") != std::string::npos && okay_account_signed_in(a) == 1);
    srv.deleteAnswer = "ok";
    CHECK(okay_account_delete(a, "maya", "pw-123", 1) == OKAY_OK);
    CHECK(okay_account_signed_in(a) == 0 && !fs::exists(config / "session.txt"));

    // Forgot password: the reset email is asked for (an email that is not one is refused before any request), then the code
    // from it sets a new password; the person signs in with it afterwards (no session is kept from the reset).
    int calls = srv.calls;
    CHECK(okay_account_request_password_reset(a, "not an email") == OKAY_ERR && srv.calls == calls);
    CHECK(!std::string(okay_account_message(a)).empty());
    CHECK(okay_account_request_password_reset(a, "maya@example.com") == OKAY_OK);
    CHECK(srv.lastRecover.find("maya@example.com") != std::string::npos && !std::string(okay_account_message(a)).empty());
    calls = srv.calls;
    CHECK(okay_account_reset_password(a, "maya@example.com", "12", "new-pw-1") == OKAY_ERR && srv.calls == calls);   // not a code
    CHECK(okay_account_reset_password(a, "maya@example.com", "999999", "new-pw-1") == OKAY_ERR);
    CHECK(std::string(okay_account_message(a)).find("wrong or has expired") != std::string::npos);
    CHECK(okay_account_reset_password(a, "maya@example.com", "123456", "new-pw-1") == OKAY_OK);
    CHECK(srv.lastNewPassword.find("new-pw-1") != std::string::npos && okay_account_signed_in(a) == 0);
    CHECK(okay_account_request_password_reset(nullptr, "x@y.z") == OKAY_ERR_ARGUMENT && okay_account_reset_password(a, nullptr, "1", "2") == OKAY_ERR_ARGUMENT);
    // Create an account: a short password is refused here; an email already used says so; a new one is signed in.
    calls = srv.calls;
    CHECK(okay_account_sign_up(a, "new@example.com", "pw", "newbie") == OKAY_ERR && srv.calls == calls);
    CHECK(okay_account_sign_up(a, "taken@example.com", "pw-12345", "newbie") == OKAY_ERR && okay_account_signed_in(a) == 0);
    CHECK(std::string(okay_account_message(a)).find("already registered") != std::string::npos);
    CHECK(okay_account_sign_up(a, "new@example.com", "pw-12345", "newbie") == OKAY_OK);
    CHECK(okay_account_signed_in(a) == 1 && std::string(okay_account_username(a)) == "newbie");
    CHECK(srv.lastSignUp.find("new@example.com") != std::string::npos && srv.lastSignUp.find("newbie") != std::string::npos);
    CHECK(okay_account_sign_up(nullptr, "a", "b", nullptr) == OKAY_ERR_ARGUMENT);

    // No function: the network again (nothing answers here, so a sign-in says it could not reach the server).
    CHECK(okay_account_set_http(a, nullptr, nullptr) == OKAY_OK);
    CHECK(okay_account_sign_out(a) == OKAY_OK);
    okay_account_close(a);
    okay_account_close(nullptr);
    okay_http_reply_set(nullptr, 200, "x", 1);
}

// ---- messages, forums, game servers, reports and blocks, against a fake server ------------------------------------------
const char* const kMe = "11111111-1111-4111-8111-111111111111";
const char* const kSam = "22222222-2222-4222-8222-222222222222";    // a friend
const char* const kLee = "33333333-3333-4333-8333-333333333333";    // not a friend, wrote to me
const char* const kTroll = "44444444-4444-4444-8444-444444444444";  // blocked
const char* const kTroll2 = "55555555-5555-4555-8555-555555555555"; // blocked by name from the forums

struct SocialServer {
    struct Dm { long id; std::string from, to, body, at; bool edited = false; long replyTo = 0; };
    std::vector<Dm> dms = {{1, kSam, kMe, "hey", "2026-11-30T10:00:00Z"},
                           {2, kMe, kSam, "hi sam", "2026-11-30T10:01:00Z"},
                           {3, kSam, kMe, "game tonight?", "2026-11-30T10:05:00Z"},
                           {4, kLee, kMe, "hello from lee", "2026-11-30T11:00:00Z"},
                           {5, kTroll, kMe, "buy coins", "2026-11-30T11:30:00Z"}};
    std::string lastReport, lastGroupRead, lastCreateGroup, lastBlock, lastThreadPost, lastReply, lastMessagePost;
    std::vector<std::string> threads = {
        "{\"id\":1,\"title\":\"Welcome\",\"author_name\":\"sam\",\"created_at\":\"2026-11-29T09:00:00Z\",\"body\":\"Say hi\",\"category\":\"\",\"section_id\":null,\"pinned\":true,\"locked\":false}",
        "{\"id\":2,\"title\":\"Help with lights\",\"author_name\":\"lee\",\"created_at\":\"2026-11-30T10:00:00Z\",\"body\":\"\",\"category\":\"\",\"section_id\":null,\"pinned\":false,\"locked\":false}",
        "{\"id\":3,\"title\":\"Desert map\",\"author_name\":\"sam\",\"created_at\":\"2026-11-30T08:00:00Z\",\"body\":\"\",\"category\":\"\",\"section_id\":3,\"pinned\":false,\"locked\":true}",
        "{\"id\":4,\"title\":\"FREE COINS\",\"author_name\":\"troll\",\"created_at\":\"2026-11-30T11:00:00Z\",\"body\":\"\",\"category\":\"\",\"section_id\":null,\"pinned\":false,\"locked\":false}"};
    std::vector<std::pair<long, std::string>> posts = {
        {1, "{\"id\":10,\"author_name\":\"lee\",\"body\":\"hi all\",\"created_at\":\"2026-11-29T10:00:00Z\"}"},
        {1, "{\"id\":11,\"author_name\":\"troll\",\"body\":\"coins\",\"created_at\":\"2026-11-29T11:00:00Z\"}"}};
    long nextId = 100;
    // the chat extras (TestChatMore): reactions (target, emoji, reactor), how far Sam read, whether Sam is typing, what was
    // edited, kicked, renamed, added, uploaded
    std::vector<std::tuple<long, std::string, std::string>> reactions;
    long samRead = 0;
    bool samTyping = false;
    std::string lastEdit, lastHistory, lastKick, lastRename, lastAdd, lastTyping;
    int uploads = 0, downloads = 0;
    std::vector<long> pins;   // message_pins (scope dm)
    std::vector<std::pair<long, std::string>> edits;   // message_edits: (target id, old words), oldest first
};

std::string Dms(const SocialServer& s, const std::string& onlyWith) {
    std::string o = "[";
    for (auto it = s.dms.rbegin(); it != s.dms.rend(); ++it) {   // newest first, as the requests order them
        if (!onlyWith.empty() && it->from != onlyWith && it->to != onlyWith) continue;
        if (o.size() > 1) o += ",";
        o += "{\"id\":" + std::to_string(it->id) + ",\"sender\":\"" + it->from + "\",\"recipient\":\"" + it->to + "\",\"body\":\"" + it->body +
             "\",\"created_at\":\"" + it->at + "\",\"edited\":" + (it->edited ? "true" : "false") + ",\"reply_to\":" +
             (it->replyTo ? std::to_string(it->replyTo) : std::string("null")) + "}";
    }
    return o + "]";
}

void SocialAnswer(void* user, const char* method, const char* url, const char* headers, const char* body, okay_http_reply* reply) {
    SocialServer& s = *static_cast<SocialServer*>(user);
    const std::string m = method, u = url, b = body ? body : "";
    (void)headers;
    auto say = [&](int status, const std::string& text) { okay_http_reply_set(reply, status, text.data(), text.size()); };
    auto has = [&](const std::string& x) { return u.find(x) != std::string::npos; };
    auto field = [&](const std::string& key) {   // a string value in the request's JSON body
        const std::string k = "\"" + key + "\":\"";
        const std::size_t at = b.find(k);
        return at == std::string::npos ? std::string() : b.substr(at + k.size(), b.find('"', at + k.size()) - at - k.size());
    };
    if (has("/auth/v1/token?grant_type=password"))
        return say(200, std::string("{\"access_token\":\"") + kToken + "\",\"refresh_token\":\"r1\",\"user\":{\"user_metadata\":{\"username\":\"maya\"}}}");
    if (has("/rest/v1/profiles")) {
        if (m != "GET") return say(201, "");
        if (has("select=id&")) {
            if (has("username=eq.maya")) return say(200, std::string("[{\"id\":\"") + kMe + "\"}]");
            if (has("username=eq.troll2")) return say(200, std::string("[{\"id\":\"") + kTroll2 + "\"}]");
            return say(200, "[]");
        }
        if (has(std::string("id=eq.") + kMe)) return say(200, "[{\"username\":\"maya\",\"display_name\":\"Maya\"}]");
        if (has(std::string("id=eq.") + kSam)) return say(200, "[{\"username\":\"sam\",\"display_name\":\"Sam\",\"last_seen\":\"2026-11-30T13:05:00Z\"}]");
        if (has("id=in.") && has(kSam) && has(kMe))   // a group's people
            return say(200, std::string("[{\"id\":\"") + kSam + "\",\"username\":\"sam\",\"display_name\":\"Sam\"},{\"id\":\"" + kMe +
                                "\",\"username\":\"maya\",\"display_name\":\"Maya\"},{\"id\":\"" + kLee + "\",\"username\":\"lee\",\"display_name\":\"Lee\"}]");
        if (has("id=in.") && has(kLee)) return say(200, std::string("[{\"id\":\"") + kLee + "\",\"username\":\"lee\",\"display_name\":\"Lee\"}]");
        return say(200, "[]");
    }
    if (has("/rest/v1/friendships"))
        return say(200, std::string("[{\"id\":5,\"requester\":\"") + kMe + "\",\"addressee\":\"" + kSam + "\",\"status\":\"accepted\"}]");
    if (has("/rest/v1/game_invites")) return say(200, "[]");
    if (has("/rest/v1/blocks")) {
        if (m == "POST") { s.lastBlock = b; return say(201, ""); }
        return say(200, std::string("[{\"blocked\":\"") + kTroll + "\",\"blocked_name\":\"troll\"}]");
    }
    auto number = [&](const std::string& key) {   // a number in the address ("id=eq.3", "limit=51"); 0 when none
        const std::size_t at = u.find(key);
        return at == std::string::npos ? 0L : std::atol(u.c_str() + at + key.size());
    };
    if (has("/rest/v1/messages")) {
        if (m == "POST") {
            s.lastMessagePost = b;
            const std::size_t r = b.find("\"reply_to\":");
            s.dms.push_back({s.nextId++, kMe, field("recipient"), field("body"), "2026-11-30T13:00:00Z", false,
                             r == std::string::npos ? 0L : std::atol(b.c_str() + r + 11)});
            return say(201, "");
        }
        if (m == "PATCH" || m == "DELETE") {
            const long id = number("id=eq.");
            for (auto it = s.dms.begin(); it != s.dms.end(); ++it)
                if (it->id == id) {
                    if (m == "DELETE") { s.dms.erase(it); break; }
                    s.lastEdit = b; it->body = field("body"); it->edited = true; break;
                }
            return say(204, "");
        }
        if (has("body=ilike.")) {   // a search: the messages with the words in them (the address's "*words*", spaces as %20)
            const std::size_t at = u.find("body=ilike.*") + 12;
            std::string w = u.substr(at, u.find('*', at) - at);
            for (std::size_t p; (p = w.find("%20")) != std::string::npos;) w.replace(p, 3, " ");
            SocialServer found = s;
            found.dms.erase(std::remove_if(found.dms.begin(), found.dms.end(), [&](const SocialServer::Dm& d) { return d.body.find(w) == std::string::npos; }),
                            found.dms.end());
            return say(200, Dms(found, std::string()));
        }
        if (!has("or=")) return say(200, Dms(s, std::string()));
        // a page of Sam's chat: below id=lt.N, at most limit=N rows, newest first (as PostgREST answers one)
        SocialServer page = s;
        const long below = number("id=lt."), limit = number("limit=");
        page.dms.erase(std::remove_if(page.dms.begin(), page.dms.end(), [&](const SocialServer::Dm& d) { return below > 0 && d.id >= below; }),
                       page.dms.end());
        std::vector<SocialServer::Dm> mine;
        for (const auto& d : page.dms) if (d.from == kSam || d.to == kSam) mine.push_back(d);
        if (limit > 0 && (long)mine.size() > limit) mine.erase(mine.begin(), mine.end() - limit);
        page.dms = mine;
        return say(200, Dms(page, kSam));   // the conversations asked for are Sam's
    }
    if (has("/rest/v1/message_reads")) {
        if (m == "GET" && has(std::string("reader=eq.") + kSam))
            return say(200, s.samRead ? "[{\"last_read_id\":" + std::to_string(s.samRead) + ",\"updated_at\":\"2026-11-30T13:00:00Z\"}]" : std::string("[]"));
        return say(m == "GET" ? 200 : 201, m == "GET" ? "[]" : "");
    }
    if (has("/rest/v1/typing_state")) {
        if (m != "GET") { s.lastTyping = b; return say(201, ""); }
        if (!s.samTyping) return say(200, "[]");
        char at[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(at, sizeof at, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
        return say(200, std::string("[{\"at\":\"") + at + "\"}]");
    }
    if (has("/rest/v1/message_reactions")) {
        if (m == "POST") { s.reactions.emplace_back(std::atol(b.c_str() + b.find("\"target_id\":") + 12), field("emoji"), kMe); return say(201, ""); }
        if (m == "DELETE") {
            const long id = number("target_id=eq.");
            const std::size_t e = u.find("emoji=eq.");
            const std::string emoji = e == std::string::npos ? std::string() : u.substr(e + 9, u.find('&', e) - e - 9);
            s.reactions.erase(std::remove_if(s.reactions.begin(), s.reactions.end(), [&](const auto& r) {
                return std::get<0>(r) == id && std::get<1>(r) == emoji && std::get<2>(r) == kMe; }), s.reactions.end());
            return say(204, "");
        }
        std::string o = "[";
        for (const auto& r : s.reactions)
            o += (o.size() > 1 ? "," : "") + std::string("{\"target_id\":") + std::to_string(std::get<0>(r)) + ",\"emoji\":\"" +
                 std::get<1>(r) + "\",\"reactor\":\"" + std::get<2>(r) + "\"}";
        return say(200, o + "]");
    }
    if (has("/rest/v1/message_edits")) {
        if (m == "POST") { s.lastHistory = b; s.edits.emplace_back(std::atol(b.c_str() + b.find("\"target_id\":") + 12), field("old_body")); return say(201, ""); }
        const long id = number("target_id=eq.");
        std::string o = "[";
        for (const auto& e : s.edits)
            if (e.first == id) o += (o.size() > 1 ? "," : "") + std::string("{\"old_body\":\"") + e.second + "\",\"edited_at\":\"2026-11-30T13:01:00Z\"}";
        return say(200, o + "]");
    }
    if (has("/rest/v1/message_pins")) {
        if (m == "POST") { s.pins.push_back(std::atol(b.c_str() + b.find("\"target_id\":") + 12)); return say(201, ""); }
        if (m == "DELETE") { const long id = number("target_id=eq."); s.pins.erase(std::remove(s.pins.begin(), s.pins.end(), id), s.pins.end()); return say(204, ""); }
        if (!has("scope=eq.dm")) return say(200, "[]");
        std::string o = "[";
        for (long id : s.pins) o += (o.size() > 1 ? "," : "") + std::string("{\"target_id\":") + std::to_string(id) + ",\"pinned_by\":\"" + kMe + "\",\"created_at\":\"2026-11-30T13:00:00Z\"}";
        return say(200, o + "]");
    }
    if (has("/rest/v1/group_convos")) { s.lastRename = u + " " + b; return say(204, ""); }
    if (has("/rest/v1/rpc/add_group_member")) { s.lastAdd = b; return say(200, "true"); }
    if (has("/storage/v1/object/public/chat/")) { ++s.downloads; return say(200, "PICTURE-BYTES"); }
    if (has("/storage/v1/object/chat/")) { ++s.uploads; return say(200, "{\"Key\":\"chat/x\"}"); }
    if (has("/rest/v1/rpc/my_groups"))
        return say(200, std::string("[{\"convo_id\":9,\"title\":\"Builders\",\"owner\":\"") + kSam +
                            "\",\"member_count\":3,\"last_id\":40,\"last_body\":\"see you\",\"last_sender\":\"sam\","
                            "\"last_when\":\"2026-11-30T12:00:00Z\",\"last_read\":30}]");
    if (has("/rest/v1/rpc/create_group")) { s.lastCreateGroup = b; return say(200, "[{\"id\":12}]"); }
    if (has("/rest/v1/group_members")) {
        if (m == "PATCH") s.lastGroupRead = u + " " + b;
        if (m == "DELETE") s.lastKick = u;
        if (m == "GET")
            return say(200, std::string("[{\"member\":\"") + kSam + "\",\"last_read\":40,\"role\":\"owner\"},{\"member\":\"" + kMe +
                                "\",\"last_read\":40,\"role\":\"member\"},{\"member\":\"" + kLee + "\",\"last_read\":38,\"role\":\"member\"}]");
        return say(204, "");
    }
    if (has("/rest/v1/group_messages")) {
        if (m == "POST") return say(201, "");
        if (has("body=ilike.*hi%20all*"))
            return say(200, std::string("[{\"id\":38,\"convo_id\":9,\"sender\":\"") + kSam + "\",\"sender_name\":\"sam\",\"body\":\"hi all\",\"created_at\":\"2026-11-30T11:50:00Z\"}]");
        if (has("body=ilike."))
            return say(200, "[]");
        if (!has("convo_id=eq.9")) return say(200, "[]");
        return say(200, std::string("[{\"id\":38,\"sender\":\"") + kSam + "\",\"sender_name\":\"sam\",\"body\":\"hi all\",\"created_at\":\"2026-11-30T11:50:00Z\"},"
                        "{\"id\":39,\"sender\":\"" + kTroll + "\",\"sender_name\":\"troll\",\"body\":\"coins\",\"created_at\":\"2026-11-30T11:55:00Z\"},"
                        "{\"id\":40,\"sender\":\"" + kSam + "\",\"sender_name\":\"sam\",\"body\":\"see you\",\"created_at\":\"2026-11-30T12:00:00Z\"}]");
    }
    if (has("/rest/v1/reports")) { s.lastReport = b; return say(201, ""); }
    if (has("/rest/v1/forum_sections"))
        return say(200, std::string("[{\"id\":3,\"slug\":\"maps\",\"name\":\"Maps\",\"description\":\"Share your maps\",\"rules\":\"\",\"color\":0,\"owner\":\"") + kSam + "\"}]");
    if (has("/rest/v1/rpc/forum_section_counts")) return say(200, "[{\"section_id\":3,\"members\":4,\"threads\":1}]");
    if (has("/rest/v1/forum_section_members")) return say(200, "[{\"section_id\":3,\"role\":\"member\"}]");
    if (has("/rest/v1/forum_section_bans")) return say(200, "[]");
    if (has("/rest/v1/forum_threads")) {
        if (m == "POST") {
            s.lastThreadPost = b;
            s.threads.push_back("{\"id\":" + std::to_string(s.nextId++) + ",\"title\":\"" + field("title") +
                                "\",\"author_name\":\"maya\",\"created_at\":\"2026-11-30T13:00:00Z\",\"body\":\"\",\"category\":\"\",\"section_id\":3,\"pinned\":false,\"locked\":false}");
            return say(201, "");
        }
        std::string o = "[";
        for (const std::string& t : s.threads) o += (o.size() > 1 ? "," : "") + t;
        return say(200, o + "]");
    }
    if (has("/rest/v1/forum_posts")) {
        if (m == "POST") {
            s.lastReply = b;
            s.posts.push_back({1, "{\"id\":" + std::to_string(s.nextId++) + ",\"author_name\":\"maya\",\"body\":\"" + field("body") + "\",\"created_at\":\"2026-11-30T13:00:00Z\"}"});
            return say(201, "");
        }
        std::string o = "[";
        for (const auto& p : s.posts) {
            if (has("select=thread_id")) o += (o.size() > 1 ? "," : "") + std::string("{\"thread_id\":") + std::to_string(p.first) + "}";
            else if (has("thread_id=eq." + std::to_string(p.first))) o += (o.size() > 1 ? "," : "") + p.second;
        }
        return say(200, o + "]");
    }
    if (has("/rest/v1/game_sessions"))
        return say(200, std::string("[{\"id\":\"s1\",\"name\":\"Maya's lobby\",\"room\":\"\",\"host_addr\":\"203.0.113.7\",\"port\":45000,\"players\":3,"
                                    "\"max_players\":8,\"region\":\"EU\",\"game\":\"Star Arena\",\"map\":\"Dunes\",\"has_password\":false,\"dedicated\":true,\"host_id\":\"") +
                        kSam + "\"},{\"id\":\"s2\",\"name\":\"Coins here\",\"room\":\"\",\"host_addr\":\"198.51.100.9\",\"port\":45000,\"players\":1,"
                        "\"max_players\":4,\"region\":\"\",\"game\":\"Star Arena\",\"map\":\"\",\"has_password\":false,\"dedicated\":false,\"host_id\":\"" + kTroll + "\"}]");
    // anything else: no answer
}

/// An account in `data` whose server is the fake one (the launcher's two one-line files name it).
okay_account* OpenFakeAccount(const fs::path& data, const fs::path& config) {
    Write(data / "account_server.txt", "https://fake.supabase.test\n");
    Write(data / "account_apikey.txt", "anon-key\n");
    return okay_account_open(data.string().c_str(), config.string().c_str());
}

void TestSocial(const fs::path& tmp) {
    RUN_SUITE("account: messages with unread counts, group chats, forums, game servers, reports and blocks (fake server)");
    const fs::path data = tmp / "social", config = data / "config";
    okay_account* a = OpenFakeAccount(data, config);
    CHECK(a != nullptr);
    if (!a) return;
    SocialServer srv;
    CHECK(okay_account_set_http(a, &SocialAnswer, &srv) == OKAY_OK);
    CHECK(okay_account_chats_refresh(a) == OKAY_ERR_REFUSED);
    CHECK(okay_account_servers_refresh(a, nullptr) == OKAY_ERR_REFUSED);
    CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);

    // The conversation list: newest first, the blocked person left out, names from friends and profiles, unread per person.
    CHECK(okay_account_chats_refresh(a) == OKAY_OK);
    CHECK(okay_account_chat_count(a) == 3);
    okay_chat_info c{};
    CHECK(okay_account_chat(a, 0, &c) == OKAY_OK && c.group == 1 && std::string(c.key) == "g:9" && std::string(c.title) == "Builders");
    CHECK(std::string(c.line) == "sam: see you" && c.unread == 1 && c.members == 3);
    CHECK(okay_account_chat(a, 1, &c) == OKAY_OK && std::string(c.title) == "Lee" && std::string(c.peer) == kLee && c.unread == 1);
    CHECK(okay_account_chat(a, 2, &c) == OKAY_OK && std::string(c.title) == "Sam" && std::string(c.line) == "game tonight?" && c.unread == 2);
    CHECK(okay_account_chat(a, 3, &c) == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_chat_unread(a) == 4);

    // Opening a conversation reads it oldest first and marks it seen (the launcher's file and the server's mark).
    const std::string sam = std::string("d:") + kSam;
    CHECK(okay_account_chat_open(a, sam.c_str()) == OKAY_OK && std::string(okay_account_chat_current(a)) == sam);
    CHECK(okay_account_chat_message_count(a) == 3);
    okay_message_info msg{};
    CHECK(okay_account_chat_message(a, 0, &msg) == OKAY_OK && msg.id == 1 && msg.mine == 0 && std::string(msg.sender) == "Sam");
    CHECK(okay_account_chat_message(a, 1, &msg) == OKAY_OK && msg.mine == 1 && std::string(msg.body) == "hi sam" && std::string(msg.sender_id) == kMe);
    CHECK(okay_account_chat_unread(a) == 2);
    CHECK(Read(data / "chat_seen_maya.cfg").find(std::string("d ") + kSam + " 3") != std::string::npos);
    CHECK(okay_account_chats_refresh(a) == OKAY_OK && okay_account_chat_unread(a) == 2);   // read from the file again
    CHECK(okay_account_chat_open(a, "x:1") == OKAY_ERR_ARGUMENT && okay_account_chat_open(a, "g:abc") == OKAY_ERR_ARGUMENT);

    // Sending: the open conversation is read again with the message in it; an empty one is refused before any request.
    CHECK(okay_account_chat_send(a, sam.c_str(), "  ") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_chat_send(a, sam.c_str(), "on my way") == OKAY_OK);
    CHECK(srv.lastMessagePost.find(std::string("\"recipient\":\"") + kSam + "\"") != std::string::npos);
    CHECK(srv.lastMessagePost.find("\"client_id\":") != std::string::npos);
    CHECK(okay_account_chat_message_count(a) == 4 && okay_account_chat_message(a, 3, &msg) == OKAY_OK && msg.mine == 1);
    CHECK(msg.kind == OKAY_MESSAGE_TEXT && std::string(msg.invite_from).empty());
    // A party invite (the launcher's "[Party] <party id>" + a line with the inviter): its kind and who sent it, never the raw id,
    // and the list's last line says "Party invite".
    srv.dms.push_back({srv.nextId++, kSam, kMe, "[Party] 0b5c9e1a-7d1e-4c55-9a30-2f1d6c3b8e77\\nRiley", "2026-11-30T13:05:00Z"});
    CHECK(okay_account_chat_open(a, sam.c_str()) == OKAY_OK && okay_account_chat_message_count(a) == 5);
    CHECK(okay_account_chat_message(a, 4, &msg) == OKAY_OK && msg.kind == OKAY_MESSAGE_PARTY_INVITE);
    CHECK(std::string(msg.invite_from) == "Riley" && std::string(msg.body).find("0b5c9e1a") == std::string::npos);
    CHECK(okay_account_chats_refresh(a) == OKAY_OK);
    std::string samLine;
    for (int i = 0; i < okay_account_chat_count(a); ++i)
        if (okay_account_chat(a, i, &c) == OKAY_OK && std::string(c.title) == "Sam") samLine = c.line;
    CHECK(samLine == "Party invite");

    // A group: the blocked person's message left out, read up to the newest.
    CHECK(okay_account_chat_open(a, "g:9") == OKAY_OK && okay_account_chat_message_count(a) == 2);
    CHECK(okay_account_chat_message(a, 1, &msg) == OKAY_OK && std::string(msg.sender) == "sam" && std::string(msg.body) == "see you");
    CHECK(srv.lastGroupRead.find("convo_id=eq.9") != std::string::npos && srv.lastGroupRead.find("\"last_read\":40") != std::string::npos);
    CHECK(okay_account_chat_unread(a) == 1);

    // A friend by their friendship row; a group made with friends.
    CHECK(okay_account_chat_start(a, 5) == OKAY_OK && std::string(okay_account_chat_current(a)) == sam);
    CHECK(okay_account_chat_start(a, 99) == OKAY_ERR_NOT_FOUND);
    const int64_t rows[] = {5};
    CHECK(okay_account_group_create(a, "Weekend", rows, 0) == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_group_create(a, "Weekend", rows, 1) == OKAY_OK);
    CHECK(srv.lastCreateGroup.find(std::string("\"p_members\":[\"") + kSam + "\"]") != std::string::npos);
    CHECK(std::string(okay_account_chat_current(a)) == "g:12");

    // Reports: the reasons, a message reported, a bad reason and yourself refused before a request.
    CHECK(okay_report_reason_count() == 9 && std::string(okay_report_reason_key(0)) == "spam");
    CHECK(std::string(okay_report_reason_label(1)) == "Harassment or bullying" && std::string(okay_report_reason_key(99)).empty());
    CHECK(okay_account_report(a, "message", "3", "spam", "") == OKAY_OK);
    CHECK(srv.lastReport.find("\"target_type\":\"message\"") != std::string::npos && srv.lastReport.find("\"target_id\":\"3\"") != std::string::npos);
    CHECK(std::string(okay_account_message(a)).find("Report sent") == 0);
    CHECK(okay_account_report(a, "message", "3", "nonsense", "") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_report(a, "user", kMe, "spam", "") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_report(a, "listing", "3", "spam", "") == OKAY_ERR_ARGUMENT);

    // Blocking: by id (Lee's chat leaves the list) and by name (a forum author); someone unknown is not found.
    CHECK(okay_account_is_blocked(a, kTroll) == 1 && okay_account_is_blocked(a, kLee) == 0);
    CHECK(okay_account_chats_refresh(a) == OKAY_OK && okay_account_chat_count(a) == 3);
    CHECK(okay_account_block(a, kLee, "lee") == OKAY_OK && okay_account_is_blocked(a, kLee) == 1);
    CHECK(srv.lastBlock.find(std::string("\"blocked\":\"") + kLee + "\"") != std::string::npos);
    CHECK(okay_account_chat_count(a) == 2 && okay_account_chats_refresh(a) == OKAY_OK && okay_account_chat_count(a) == 2);
    CHECK(okay_account_block(a, nullptr, "nobody") == OKAY_ERR_NOT_FOUND);
    CHECK(okay_account_block(a, kMe, "maya") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_block(a, nullptr, "troll2") == OKAY_OK);

    // Forums: the general board first, threads by section (pinned first), blocked authors left out, replies counted.
    CHECK(okay_account_forums_refresh(a) == OKAY_OK && okay_account_forum_section_count(a) == 2);
    okay_forum_section_info sec{};
    CHECK(okay_account_forum_section(a, 0, &sec) == OKAY_OK && sec.id == 0 && std::string(sec.name) == "General");
    CHECK(sec.threads == 1);   // Welcome only: Lee is blocked now, and the troll's thread is left out
    CHECK(okay_account_forum_section(a, 1, &sec) == OKAY_OK && sec.id == 3 && std::string(sec.name) == "Maps" && sec.joined == 1 && sec.threads == 1);
    CHECK(okay_account_forum_threads_in(a, 0) == 1);
    okay_forum_thread_info th{};
    CHECK(okay_account_forum_thread(a, 0, &th) == OKAY_OK && th.id == 1 && th.pinned == 1 && th.replies == 2 && std::string(th.author) == "sam");
    CHECK(okay_account_forum_threads_in(a, 3) == 1 && okay_account_forum_thread(a, 0, &th) == OKAY_OK && th.locked == 1);
    CHECK(okay_account_forum_posts_refresh(a, 1) == OKAY_OK && okay_account_forum_post_count(a) == 0);   // Lee and the troll: blocked
    CHECK(okay_account_unblock(a, kLee) == OKAY_OK && okay_account_is_blocked(a, kLee) == 0);
    CHECK(okay_account_forum_posts_refresh(a, 1) == OKAY_OK && okay_account_forum_post_count(a) == 1);
    okay_forum_post_info post{};
    CHECK(okay_account_forum_post(a, 0, &post) == OKAY_OK && std::string(post.author) == "lee" && std::string(post.body) == "hi all");
    CHECK(okay_account_forum_reply(a, 1, "") == OKAY_ERR);
    CHECK(okay_account_forum_reply(a, 1, "thanks lee") == OKAY_OK && okay_account_forum_post_count(a) == 2);
    CHECK(srv.lastReply.find("\"thread_id\":1") != std::string::npos);
    CHECK(okay_account_forum_start_thread(a, 3, "", "") == OKAY_ERR);
    CHECK(okay_account_forum_start_thread(a, 3, "Snow map", "Made in an evening") == OKAY_OK);
    CHECK(srv.lastThreadPost.find("\"section_id\":3") != std::string::npos);
    CHECK(okay_account_forum_threads_in(a, 3) == 2 && okay_account_forum_thread(a, 0, &th) == OKAY_OK && std::string(th.title) == "Snow map");

    // Game servers: the blocked host's server left out, a join link for each.
    CHECK(okay_account_servers_refresh(a, nullptr) == OKAY_OK && okay_account_server_count(a) == 1);
    okay_game_server_info gs{};
    CHECK(okay_account_server(a, 0, &gs) == OKAY_OK && std::string(gs.name) == "Maya's lobby" && gs.players == 3 && gs.max_players == 8);
    CHECK(std::string(gs.address) == "203.0.113.7:45000" && std::string(gs.host_id) == kSam && gs.dedicated == 1 && std::string(gs.map) == "Dunes");
    CHECK(std::string(gs.join_link).rfind("okay://join?game=Star", 0) == 0);
    CHECK(okay_account_server(a, 1, &gs) == OKAY_ERR_ARGUMENT);

    // Joining needs the game in the library (none here); a broken link is refused.
    okay_launcher* l = okay_launcher_open(data.string().c_str());
    CHECK(l != nullptr);
    if (l) {
        CHECK(okay_launcher_join(l, "not a link") == OKAY_ERR_ARGUMENT);
        CHECK(okay_launcher_join(l, gs.join_link) == OKAY_ERR_NOT_FOUND);
        CHECK(std::string(okay_launcher_message(l)).find("Star Arena") != std::string::npos);
        okay_launcher_close(l);
    }

    // Signing out forgets what was read.
    CHECK(okay_account_sign_out(a) == OKAY_OK && okay_account_chat_count(a) == 0 && okay_account_server_count(a) == 0);
    CHECK(okay_account_forum_section_count(a) == 0 && okay_account_chat_unread(a) == 0);
    okay_account_close(a);
    CHECK(okay_account_chat_count(nullptr) == 0 && okay_account_chat(nullptr, 0, &c) == OKAY_ERR_ARGUMENT);
}

void TestChatMore(const fs::path& tmp) {
    RUN_SUITE("account: replies, edits, deletes, reactions, Seen, typing, older pages, photos, pins and mutes, group people, "
              "the blocked list (fake server)");
    const fs::path data = tmp / "chatmore", config = data / "config";
    okay_account* a = OpenFakeAccount(data, config);
    CHECK(a != nullptr);
    if (!a) return;
    SocialServer srv;
    for (long i = 0; i < 60; ++i)   // a long chat with Sam: 60 more messages, so it comes in pages of 50
        srv.dms.push_back({200 + i, i % 2 ? kMe : kSam, i % 2 ? kSam : kMe, "line " + std::to_string(i), "2026-11-30T12:" + std::string(i < 10 ? "0" : "") + std::to_string(i % 60) + ":00Z"});
    srv.reactions.emplace_back(259, "heart", kSam);
    srv.reactions.emplace_back(259, "heart", kLee);
    srv.reactions.emplace_back(259, "laugh", kSam);
    srv.reactions.emplace_back(259, "fire", kTroll);   // blocked: not counted
    srv.samRead = 258;
    srv.nextId = 400;   // what I send comes after everything above
    CHECK(okay_account_set_http(a, &SocialAnswer, &srv) == OKAY_OK);
    CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);
    CHECK(okay_account_chats_refresh(a) == OKAY_OK);
    const std::string sam = std::string("d:") + kSam;

    // The newest 50 first; older pages on request, oldest first, until there are none.
    CHECK(okay_account_chat_open(a, sam.c_str()) == OKAY_OK && okay_account_chat_message_count(a) == 50);
    CHECK(okay_account_chat_has_older(a) == 1);
    okay_message_info msg{};
    CHECK(okay_account_chat_message(a, 0, &msg) == OKAY_OK && msg.id == 210);
    CHECK(okay_account_chat_older(a) == OKAY_OK && okay_account_chat_message_count(a) == 63 && okay_account_chat_has_older(a) == 0);
    CHECK(okay_account_chat_message(a, 0, &msg) == OKAY_OK && msg.id == 1 && okay_account_chat_message(a, 3, &msg) == OKAY_OK && msg.id == 200);
    CHECK(okay_account_chat_older(a) == OKAY_OK && okay_account_chat_message_count(a) == 63);   // nothing older: nothing asked

    // Reactions: counted per key (the most first), mine apart, a blocked person's left out. Seen: up to what Sam read.
    const int last = okay_account_chat_message_count(a) - 1;
    CHECK(okay_account_chat_message(a, last, &msg) == OKAY_OK && msg.id == 259 && msg.mine == 1);
    CHECK(std::string(msg.reactions) == "heart:2,laugh:1" && std::string(msg.my_reactions).empty());
    CHECK(msg.receipt == OKAY_RECEIPT_DELIVERED);   // Sam read up to 258; Sam's app was online after it was sent
    CHECK(okay_account_chat_message(a, last - 2, &msg) == OKAY_OK && msg.mine == 1 && msg.receipt == OKAY_RECEIPT_SEEN);
    CHECK(okay_account_chat_message(a, last - 1, &msg) == OKAY_OK && msg.mine == 0 && msg.receipt == OKAY_RECEIPT_NONE);
    CHECK(okay_account_chat_react(a, 259, "heart", 1) == OKAY_OK);
    CHECK(okay_account_chat_message(a, last, &msg) == OKAY_OK && std::string(msg.reactions) == "heart:3,laugh:1" && std::string(msg.my_reactions) == "heart");
    CHECK(okay_account_chat_react(a, 259, "heart", 0) == OKAY_OK);
    CHECK(okay_account_chat_message(a, last, &msg) == OKAY_OK && std::string(msg.reactions) == "heart:2,laugh:1");
    CHECK(okay_account_chat_react(a, 259, "pizza", 1) == OKAY_ERR_ARGUMENT && okay_account_chat_react(a, 999, "heart", 1) == OKAY_ERR_NOT_FOUND);

    // A reply carries reply_to and shows a quote of the message it answers.
    CHECK(okay_account_chat_reply(a, sam.c_str(), "yes, that one", 258) == OKAY_OK);
    CHECK(srv.lastMessagePost.find("\"reply_to\":258") != std::string::npos);
    CHECK(okay_account_chat_message_count(a) == 64);
    CHECK(okay_account_chat_message(a, 63, &msg) == OKAY_OK && msg.reply_to == 258 && std::string(msg.reply_sender) == "Sam");
    CHECK(std::string(msg.reply_body) == "line 58" && msg.mine == 1);
    const int64_t mineId = msg.id;

    // Edit: only my own, the old words kept in the edit history; delete takes it back for everyone.
    CHECK(okay_account_chat_edit(a, mineId, "yes, that map") == OKAY_OK);
    CHECK(srv.lastHistory.find("\"old_body\":\"yes, that one\"") != std::string::npos && srv.lastHistory.find("\"scope\":\"dm\"") != std::string::npos);
    CHECK(okay_account_chat_message(a, 63, &msg) == OKAY_OK && std::string(msg.body) == "yes, that map" && msg.edited == 1);
    // The edit history: the earlier versions, oldest first (a second edit adds a second one).
    okay_message_edit_info ver{};
    CHECK(okay_account_chat_edit_history(a, mineId) == 1 && okay_account_chat_edit_version(a, 0, &ver) == OKAY_OK);
    CHECK(std::string(ver.body) == "yes, that one" && ver.when > 0);
    CHECK(okay_account_chat_edit(a, mineId, "yes, that map!") == OKAY_OK && okay_account_chat_edit_history(a, mineId) == 2);
    CHECK(okay_account_chat_edit_version(a, 0, &ver) == OKAY_OK && std::string(ver.body) == "yes, that one");
    CHECK(okay_account_chat_edit_version(a, 1, &ver) == OKAY_OK && std::string(ver.body) == "yes, that map");
    CHECK(okay_account_chat_edit_version(a, 2, &ver) == OKAY_ERR_ARGUMENT && okay_account_chat_edit_history(a, 424242) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_account_chat_edit_history(a, 258) == 0);   // never edited: nothing kept
    CHECK(okay_account_chat_edit(a, 258, "not mine") == OKAY_ERR_REFUSED && okay_account_chat_edit(a, mineId, "  ") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_chat_delete(a, 258) == OKAY_ERR_REFUSED);
    CHECK(okay_account_chat_delete(a, mineId) == OKAY_OK && okay_account_chat_message_count(a) == 63);
    CHECK(okay_account_chat_poll(a) == 0);   // nothing new on the server

    // Live: a new message and Sam typing show on the next look.
    srv.dms.push_back({300, kSam, kMe, "brb", "2026-11-30T13:10:00Z"});
    srv.samTyping = true;
    CHECK(okay_account_chat_poll(a) == 1 && okay_account_chat_message_count(a) == 64 && okay_account_chat_peer_typing(a) == 1);
    CHECK(okay_account_chat_typing(a) == OKAY_OK && srv.lastTyping.find(std::string("\"peer\":\"") + kSam) != std::string::npos);
    CHECK(Read(data / "chat_seen_maya.cfg").find(std::string("d ") + kSam + " 400") != std::string::npos);   // the newest read (my reply, 400) stays

    // Photos and files: a picture from this server's chat files is downloaded once; a picture sent from this device is
    // uploaded and shown from its own copy; anything else is a file card.
    srv.dms.push_back({301, kSam, kMe, "https://fake.supabase.test/storage/v1/object/public/chat/u/a1-beach.jpg", "2026-11-30T13:11:00Z"});
    srv.dms.push_back({302, kSam, kMe, "https://elsewhere.example/cat.png", "2026-11-30T13:12:00Z"});
    srv.dms.push_back({303, kSam, kMe, "[File] notes.txt (1.2 KB) https://fake.supabase.test/storage/v1/object/public/chat/u/b2-notes.txt", "2026-11-30T13:13:00Z"});
    CHECK(okay_account_chat_poll(a) == 1 && okay_account_chat_message_count(a) == 67);
    CHECK(okay_account_chat_message(a, 64, &msg) == OKAY_OK && msg.kind == OKAY_MESSAGE_IMAGE && std::string(msg.media_path).size() > 0);
    CHECK(Read(msg.media_path) == "PICTURE-BYTES" && srv.downloads == 1);
    CHECK(okay_account_chat_message(a, 65, &msg) == OKAY_OK && msg.kind == OKAY_MESSAGE_IMAGE && std::string(msg.media_path).empty());
    CHECK(okay_account_chat_message(a, 66, &msg) == OKAY_OK && msg.kind == OKAY_MESSAGE_FILE && std::string(msg.file_name) == "notes.txt" && std::string(msg.file_size) == "1.2 KB");
    CHECK(okay_account_chat_poll(a) == 0 && srv.downloads == 1);   // kept on this device
    Write(data / "photo.png", "MY-PHOTO");
    CHECK(okay_account_chat_send_file(a, sam.c_str(), (data / "photo.png").string().c_str()) == OKAY_OK && srv.uploads == 1);
    CHECK(std::string(okay_account_message(a)) == "Photo sent.");
    okay_chat_info newest{};
    CHECK(okay_account_chats_refresh(a) == OKAY_OK && okay_account_chat(a, 0, &newest) == OKAY_OK && std::string(newest.line) == "You: Photo");
    CHECK(okay_account_chat_message(a, okay_account_chat_message_count(a) - 1, &msg) == OKAY_OK && msg.kind == OKAY_MESSAGE_IMAGE && Read(msg.media_path) == "MY-PHOTO");
    CHECK(okay_account_chat_send_file(a, sam.c_str(), (data / "none.png").string().c_str()) == OKAY_ERR_NOT_FOUND);

    // Messages extras (ChatExtras.cpp): the list's newest message and, for a direct chat, typing and how far my newest one got.
    {
        int64_t lastId = 0, lastWhen = 0;
        int lastMine = 0;
        CHECK(okay_account_chats_refresh(a) == OKAY_OK);
        CHECK(okay_account_chat_last(a, sam.c_str(), &lastId, &lastWhen, &lastMine) == 1 && lastMine == 1 && lastId > 0 && lastWhen > 0);   // my photo is the newest
        CHECK(okay_account_chat_last(a, "d:nobody", &lastId, &lastWhen, &lastMine) == 0 && okay_account_chat_last(nullptr, sam.c_str(), nullptr, nullptr, nullptr) == 0);
        okay_chat_status cs{};
        CHECK(okay_account_chat_status(a, kSam, lastId, lastWhen, &cs) == OKAY_OK && cs.typing == 1);   // Sam is typing (srv.samTyping)
        CHECK(cs.receipt == OKAY_RECEIPT_SENT || cs.receipt == OKAY_RECEIPT_DELIVERED);                 // Sam read up to 258 only
        srv.samRead = (long)lastId;
        srv.samTyping = false;
        CHECK(okay_account_chat_status(a, kSam, lastId, lastWhen, &cs) == OKAY_OK && cs.typing == 0 && cs.receipt == OKAY_RECEIPT_SEEN);
        CHECK(okay_account_chat_status(a, kSam, 0, 0, &cs) == OKAY_OK && cs.receipt == OKAY_RECEIPT_NONE);   // theirs is the newest: no receipt
        CHECK(okay_account_chat_status(a, "", 0, 0, &cs) == OKAY_ERR_ARGUMENT && okay_account_chat_status(a, kSam, 0, 0, nullptr) == OKAY_ERR_ARGUMENT);
        srv.samRead = 258;
        srv.samTyping = true;
        // a voice message's sound: fetched once from this server's chat files; elsewhere is refused; a file that is not a sound does not play
        char vpath[512];
        const std::string vurl = "https://fake.supabase.test/storage/v1/object/public/chat/u/c3-hello.wav";
        const int before = srv.downloads;
        CHECK(okay_account_voice_fetch(a, vurl.c_str(), vpath, sizeof vpath) == OKAY_OK && Read(vpath) == "PICTURE-BYTES" && srv.downloads == before + 1);
        char again[512];
        CHECK(okay_account_voice_fetch(a, vurl.c_str(), again, sizeof again) == OKAY_OK && std::string(again) == vpath && srv.downloads == before + 1);   // kept
        CHECK(okay_account_voice_fetch(a, "https://elsewhere.example/v.wav", again, sizeof again) == OKAY_ERR_REFUSED);
        CHECK(okay_account_voice_fetch(a, vurl.c_str(), again, 4) == OKAY_ERR_ARGUMENT && okay_account_voice_fetch(a, nullptr, again, sizeof again) == OKAY_ERR_ARGUMENT);
        CHECK(okay_voice_play(vpath) != OKAY_OK && okay_voice_play(nullptr) == OKAY_ERR_ARGUMENT);
        float pos = 0.5f;
        CHECK(okay_voice_state(vpath, &pos) == 0 && pos == 0.0f && okay_voice_pause(1) == OKAY_ERR_NOT_FOUND);
        okay_voice_stop();
        // the time zone: whole minutes, within a day's reach, and following TZ where the system has it
        const int off = okay_utc_offset_seconds();
        CHECK(off % 60 == 0 && off >= -14 * 3600 && off <= 14 * 3600);
#ifndef _WIN32
        setenv("TZ", "Etc/GMT-3", 1);   // POSIX names it with the sign turned: three hours east of UTC
        tzset();
        CHECK(okay_utc_offset_seconds() == 3 * 3600);
        setenv("TZ", "Etc/GMT+5", 1);
        tzset();
        CHECK(okay_utc_offset_seconds() == -5 * 3600);
        unsetenv("TZ");
        tzset();
#endif
    }

    // Pin, mute and mark unread: kept on this device, pinned first, a muted chat left out of the total.
    CHECK(okay_account_chats_refresh(a) == OKAY_OK);
    okay_chat_info c{};
    CHECK(okay_account_chat(a, 0, &c) == OKAY_OK && std::string(c.key) == sam && c.pinned == 0);   // the newest
    const std::string lee = std::string("d:") + kLee;
    CHECK(okay_account_chat_set_flag(a, lee.c_str(), OKAY_CHAT_PINNED, 1) == OKAY_OK);
    CHECK(okay_account_chat(a, 0, &c) == OKAY_OK && std::string(c.key) == lee && c.pinned == 1);
    const int before = okay_account_chat_unread(a);
    CHECK(okay_account_chat_set_flag(a, lee.c_str(), OKAY_CHAT_MUTED, 1) == OKAY_OK && okay_account_chat_unread(a) == before - 1);
    CHECK(okay_account_chat_set_flag(a, sam.c_str(), OKAY_CHAT_MARKED_UNREAD, 1) == OKAY_OK && okay_account_chat_unread(a) == before);
    CHECK(Read(data / "chat_flags_maya.cfg").find("pin " + lee) != std::string::npos);
    CHECK(okay_account_chats_refresh(a) == OKAY_OK && okay_account_chat(a, 0, &c) == OKAY_OK && c.pinned == 1 && c.muted == 1);
    CHECK(okay_account_chat_open(a, sam.c_str()) == OKAY_OK && Read(data / "chat_flags_maya.cfg").find("unread ") == std::string::npos);
    CHECK(okay_account_chat_set_flag(a, lee.c_str(), 99, 1) == OKAY_ERR_ARGUMENT && okay_account_chat_set_flag(a, "x", OKAY_CHAT_PINNED, 1) == OKAY_ERR_ARGUMENT);

    // A group's people: the owner first, me marked; only the owner renames, adds and removes; anyone leaves.
    CHECK(okay_account_group_members_refresh(a, "g:9") == OKAY_OK && okay_account_group_member_count(a) == 3);
    okay_member_info mem{};
    CHECK(okay_account_group_member(a, 0, &mem) == OKAY_OK && std::string(mem.name) == "Sam" && mem.owner == 1 && mem.last_read == 40);
    CHECK(okay_account_group_member(a, 2, &mem) == OKAY_OK && std::string(mem.name) == "Maya (you)" && mem.me == 1);
    CHECK(okay_account_group_rename(a, "g:9", "New name") == OKAY_ERR_REFUSED && srv.lastRename.empty());
    CHECK(okay_account_group_remove(a, "g:9", kLee) == OKAY_ERR_REFUSED && okay_account_group_add(a, "g:9", 5) == OKAY_ERR_REFUSED);
    CHECK(okay_account_group_create(a, "Mine", std::vector<int64_t>{5}.data(), 1) == OKAY_OK);   // g:12, made by me
    CHECK(okay_account_chats_refresh(a) == OKAY_OK);
    CHECK(okay_account_group_leave(a, "g:9") == OKAY_OK && srv.lastKick.find("convo_id=eq.9") != std::string::npos && srv.lastKick.find(kMe) != std::string::npos);
    CHECK(okay_account_group_members_refresh(a, "abc") == OKAY_ERR_ARGUMENT);

    // Pins (for everyone, the server's message_pins), saved messages (this device), forwarding, archiving.
    CHECK(okay_account_chat_open(a, sam.c_str()) == OKAY_OK);
    CHECK(okay_account_chat_pin(a, 259, 1) == OKAY_OK && srv.pins.size() == 1);
    const int lastNow = okay_account_chat_message_count(a) - 1;
    int at259 = -1;
    for (int i = 0; i <= lastNow; ++i) if (okay_account_chat_message(a, i, &msg) == OKAY_OK && msg.id == 259) at259 = i;
    CHECK(at259 >= 0 && okay_account_chat_message(a, at259, &msg) == OKAY_OK && msg.pinned == 1);
    CHECK(okay_account_chat_poll(a) == 0 && okay_account_chat_message(a, at259, &msg) == OKAY_OK && msg.pinned == 1);   // read back
    CHECK(okay_account_chat_star(a, 259, 1) == OKAY_OK && okay_account_chat_message(a, at259, &msg) == OKAY_OK && msg.starred == 1);
    CHECK(okay_account_starred_count(a) == 1);
    okay_starred_info st{};
    CHECK(okay_account_starred(a, 0, &st) == OKAY_OK && st.id == 259 && std::string(st.key) == sam && std::string(st.body) == "line 59");
    CHECK(okay_account_chat_star(a, 259, 0) == OKAY_OK && okay_account_starred_count(a) == 0);
    CHECK(okay_account_chat_pin(a, 259, 0) == OKAY_OK && srv.pins.empty());
    CHECK(okay_account_chat_pin(a, 9999, 1) == OKAY_ERR_NOT_FOUND && okay_account_chat_star(a, 9999, 1) == OKAY_ERR_NOT_FOUND);
    const std::string leeKey = std::string("d:") + kLee;
    const std::size_t dmsBefore = srv.dms.size();
    CHECK(okay_account_chat_forward(a, 258, leeKey.c_str()) == OKAY_OK && srv.dms.size() == dmsBefore + 1);
    CHECK(srv.dms.back().to == kLee && srv.dms.back().body == "line 58");
    CHECK(okay_account_chat_forward(a, 258, "nope") == OKAY_ERR_ARGUMENT);
    // Search every conversation: a direct chat's hit and a group's hit, each with the conversation to open; nothing for no words.
    okay_search_hit_info hit{};
    CHECK(okay_account_chat_search(a, "line 59") == 1 && okay_account_chat_search_hit(a, 0, &hit) == OKAY_OK);
    CHECK(std::string(hit.key) == sam && hit.id == 259 && std::string(hit.body) == "line 59" && std::string(hit.chat) == "Sam");
    CHECK(okay_account_chat_search(a, "hi all") == 1 && okay_account_chat_search_hit(a, 0, &hit) == OKAY_OK);
    CHECK(std::string(hit.key) == "g:9" && hit.id == 38 && std::string(hit.sender) == "sam" && std::string(hit.chat) == "Group");   // g:9 was left above: not in the list, so the plain name
    CHECK(okay_account_chat_search(a, "zzz nothing") == 0 && okay_account_chat_search(a, "  ") == 0);
    CHECK(okay_account_chat_search_hit(a, 0, &hit) == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_chat_set_flag(a, leeKey.c_str(), OKAY_CHAT_ARCHIVED, 1) == OKAY_OK);
    CHECK(okay_account_chats_refresh(a) == OKAY_OK);
    for (int i = 0; i < okay_account_chat_count(a); ++i)
        if (okay_account_chat(a, i, &c) == OKAY_OK && std::string(c.key) == leeKey) CHECK(c.archived == 1);
    CHECK(okay_account_chat_set_flag(a, leeKey.c_str(), OKAY_CHAT_ARCHIVED, 0) == OKAY_OK);

    // The blocked list (main's okay_account_blocked, Settings > Privacy and safety): unblocking takes them off it.
    CHECK(okay_account_blocked_count(a) == 1);
    okay_blocked_info bl{};
    CHECK(okay_account_blocked(a, 0, &bl) == OKAY_OK && std::string(bl.id) == kTroll);
    CHECK(okay_account_unblock(a, kTroll) == OKAY_OK && okay_account_blocked_count(a) == 0);

    CHECK(okay_account_sign_out(a) == OKAY_OK && okay_account_chat_message_count(a) == 0 && okay_account_group_member_count(a) == 0);
    okay_account_close(a);

    // A phone's photo picker through okay::mobile::Services (the desktop's fake: none, then one that picks a file); the answer
    // comes once. No window: no picture is drawn or measured.
    okay::mobile::ResetSession();
    int ready = 1;
    CHECK(okay_ui_pick_photo() == 0 && std::string(okay_ui_picked_photo(&ready)).empty() && ready == 0);
    okay::mobile::Desktop().canPickPhoto = true;
    okay::mobile::Desktop().photoAnswer = (data / "photo.png").string();
    CHECK(okay_ui_pick_photo() == 1 && okay::mobile::Desktop().photoPicks == 2);
    CHECK(std::string(okay_ui_picked_photo(&ready)) == (data / "photo.png").string() && ready == 1);
    CHECK(std::string(okay_ui_picked_photo(&ready)).empty() && ready == 0);
    okay::mobile::Desktop().canPickPhoto = false;
    okay::mobile::Desktop().photoAnswer.clear();
    okay::mobile::ResetSession();
    int w = 5, h = 5;
    CHECK(okay_ui_image_size((data / "photo.png").string().c_str(), &w, &h) == 0 && w == 0 && h == 0);
    CHECK(okay_ui_open_url("https://example.com/") == 0);   // a desktop opens no links through the phone seam
}

void TestTouch() {
    RUN_SUITE("OkayUI host: fingers reach OkayUI as touches (a tap clicks a button, a drag scrolls a list and does not click), a second finger does not press");
    okayuihost::platform::EventCollector c;
    OkayUI::ResetState();
    int clicks[40] = {};
    float scroll = 0.0f;
    OkayUI::Rect first;
    auto ui = [&] {
        OkayUI::BareNextWindow();
        if (OkayUI::Begin("touch", 0, 0, 400, 800)) {
            OkayUI::BeginChild("list", 0, 600);
            for (int i = 0; i < 40; ++i) {
                char label[24]; std::snprintf(label, sizeof label, "Row %d", i);
                if (OkayUI::Button(label, OkayUI::Vec2{-1.0f, 40.0f})) ++clicks[i];
                if (i == 0) first = OkayUI::GetItemRect();
            }
            scroll = OkayUI::GetScrollY();
            OkayUI::EndChild();
        }
        OkayUI::End();
    };
    auto frame = [&] { OkayUI::BeginFrame(c.Build(400.0f, 800.0f)); ui(); OkayUI::EndFrameData(); };
    auto total = [&] { int n = 0; for (int k : clicks) n += k; return n; };
    frame(); frame();   // (the second frame knows how far the list scrolls)
    okay::platform::Event e;
    // a fast tap on the first row: down and up before the frame, still one click
    e.type = okay::platform::EventType::FingerDown; e.fingerId = 7; e.fx = (first.x + first.w * 0.5f) / 400.0f; e.fy = (first.y + first.h * 0.5f) / 800.0f;
    c.Feed(e);
    e.type = okay::platform::EventType::FingerUp; c.Feed(e);
    frame();
    CHECK(total() == 0);   // shown down this frame
    frame();
    CHECK(clicks[0] == 1 && total() == 1);
    // a drag up the list: it scrolls with the finger, and the row under the finger does not click
    e.type = okay::platform::EventType::FingerDown; e.fingerId = 8; e.fx = 0.5f; e.fy = 0.5f; c.Feed(e);
    okay::platform::Event other = e; other.fingerId = 9; other.fx = 0.9f; other.fy = 0.9f;
    frame();
    for (int i = 1; i <= 8; ++i) { e.type = okay::platform::EventType::FingerMotion; e.fy = 0.5f - 0.025f * (float)i; c.Feed(e); frame(); }   // 20 px a frame
    CHECK(scroll > 150.0f);
    e.type = okay::platform::EventType::FingerUp; c.Feed(e);
    frame(); frame();
    CHECK(total() == 1);
    // two fingers: a pinch, no press
    const int before = total();
    e.type = okay::platform::EventType::FingerDown; e.fingerId = 10; e.fx = 0.5f; e.fy = 0.2f; c.Feed(e);
    other.type = okay::platform::EventType::FingerDown; c.Feed(other);
    frame();
    e.type = okay::platform::EventType::FingerUp; c.Feed(e);
    other.type = okay::platform::EventType::FingerUp; c.Feed(other);
    frame(); frame();
    CHECK(total() == before);
}


void TestInputKinds() {
    RUN_SUITE("okay_ui_input: OKAY_UI_INPUT_EMAIL and OKAY_UI_INPUT_PASSWORD reach OkayUI, so a phone picks its email or secure keyboard");
    okayuihost::platform::EventCollector c;
    OkayUI::ResetState();
    char email[64] = "", pass[64] = "";
    OkayUI::Rect emailRect, passRect;
    auto ui = [&] {
        OkayUI::BareNextWindow();
        if (OkayUI::Begin("kinds", 0, 0, 400, 800)) {
            okay_ui_input("##email", "you@example.com", email, (int)sizeof email, OKAY_UI_INPUT_EMAIL);
            emailRect = OkayUI::GetItemRect();
            okay_ui_input("##password", "Password", pass, (int)sizeof pass, OKAY_UI_INPUT_PASSWORD);
            passRect = OkayUI::GetItemRect();
        }
        OkayUI::End();
    };
    auto frame = [&] { OkayUI::BeginFrame(c.Build(400.0f, 800.0f)); ui(); OkayUI::EndFrameData(); };
    auto tap = [&](const OkayUI::Rect& r, int id) {
        okay::platform::Event e;
        e.type = okay::platform::EventType::FingerDown; e.fingerId = id;
        e.fx = (r.x + r.w * 0.5f) / 400.0f; e.fy = (r.y + r.h * 0.5f) / 800.0f;
        c.Feed(e);
        e.type = okay::platform::EventType::FingerUp; c.Feed(e);
        frame(); frame();
    };
    frame(); frame();
    tap(emailRect, 1);
    CHECK(OkayUI::WantsTextInput());
    CHECK((OkayUI::FocusedTextFlags() & (unsigned)OkayUI::InputText_Email) != 0u);
    CHECK((OkayUI::FocusedTextFlags() & (unsigned)OkayUI::InputText_Password) == 0u);
    tap(passRect, 2);
    CHECK((OkayUI::FocusedTextFlags() & (unsigned)OkayUI::InputText_Password) != 0u);
    CHECK((OkayUI::FocusedTextFlags() & (unsigned)OkayUI::InputText_Email) == 0u);
}

void TestPhoneCalls() {
    RUN_SUITE("okay_ui on a phone: the keyboard inset, Return in a field (submit, then the next field), pull to refresh, scroll bars");
    okayuihost::platform::EventCollector c;
    OkayUI::ResetState();
    // the keyboard inset: what the platform (or okay_ui_set_keyboard_inset) says the keyboard covers, never negative
    CHECK(okay_ui_keyboard_inset() == 0.0f);
    okay_ui_set_keyboard_inset(336.0f);
    CHECK(okay_ui_keyboard_inset() == 336.0f && OkayUI::GetKeyboardInset() == 336.0f);
    okay_ui_set_keyboard_inset(-3.0f);
    CHECK(okay_ui_keyboard_inset() == 0.0f);
    OkayUI::SetKeyboardInset(291.0f);   // as the frame loop sets it from the platform
    CHECK(okay_ui_keyboard_inset() == 291.0f);
    okay_ui_set_keyboard_inset(0.0f);

    // Return in a field with OKAY_UI_INPUT_SUBMIT: 2 on that frame; okay_ui_focus_next_input gives the keyboard to the next field
    char email[64] = "", pass[64] = "";
    int submitEmail = 0, submitPass = 0, changes = 0;
    bool moveOn = false;
    OkayUI::Rect emailRect;
    auto ui = [&] {
        OkayUI::BareNextWindow();
        if (OkayUI::Begin("form", 0, 0, 400, 800)) {
            const int r = okay_ui_input("##email", "you@example.com", email, (int)sizeof email, OKAY_UI_INPUT_EMAIL | OKAY_UI_INPUT_SUBMIT);
            emailRect = OkayUI::GetItemRect();
            if (r == 1) ++changes;
            if (r == 2) { ++submitEmail; moveOn = true; }
            if (moveOn) { okay_ui_focus_next_input(); moveOn = false; }
            if (okay_ui_input("##password", "Password", pass, (int)sizeof pass, OKAY_UI_INPUT_PASSWORD | OKAY_UI_INPUT_SUBMIT) == 2) ++submitPass;
        }
        OkayUI::End();
    };
    auto frame = [&] { OkayUI::BeginFrame(c.Build(400.0f, 800.0f)); ui(); OkayUI::EndFrameData(); };
    auto key = [&](okay::platform::Key k) {
        okay::platform::Event e;
        e.type = okay::platform::EventType::KeyDown; e.key = k; c.Feed(e); frame();
        e.type = okay::platform::EventType::KeyUp; c.Feed(e); frame();
    };
    frame(); frame();
    okay::platform::Event t;
    t.type = okay::platform::EventType::FingerDown; t.fingerId = 1;
    t.fx = (emailRect.x + emailRect.w * 0.5f) / 400.0f; t.fy = (emailRect.y + emailRect.h * 0.5f) / 800.0f;
    c.Feed(t);
    t.type = okay::platform::EventType::FingerUp; c.Feed(t);
    frame(); frame();
    CHECK((OkayUI::FocusedTextFlags() & (unsigned)OkayUI::InputText_Email) != 0u);
    okay::platform::Event typed;
    typed.type = okay::platform::EventType::TextInput; typed.text = "a@b.co"; c.Feed(typed); frame();
    CHECK(std::string(email) == "a@b.co" && changes >= 1 && submitEmail == 0);   // typing still reports a change
    key(okay::platform::Key::Return);
    CHECK(submitEmail == 1 && submitPass == 0);   // one Return: the email's, not also the password's that took the keyboard
    frame(); frame();
    CHECK((OkayUI::FocusedTextFlags() & (unsigned)OkayUI::InputText_Password) != 0u);   // the keyboard moved to the password
    key(okay::platform::Key::Return);
    CHECK(submitPass == 1 && submitEmail == 1);

    // pull to refresh: no finger, no pull
    float dist = -1.0f; int held = -1, released = -1;
    okay_ui_touch_pull(&dist, &held, &released);
    CHECK(dist == 0.0f && held == 0 && released == 0);
    okay_ui_touch_pull(nullptr, nullptr, nullptr);   // null outs are fine

    // scroll bars: the phone style hides the bar unless a finger scrolls; any other value is the slim bar again
    okay_ui_set_scroll_bars(OKAY_UI_SCROLL_BARS_PHONE);
    CHECK(okay_ui_scroll_bars() == OKAY_UI_SCROLL_BARS_PHONE);
    okay_ui_set_scroll_bars(7);
    CHECK(okay_ui_scroll_bars() == OKAY_UI_SCROLL_BARS_SLIM);
}

void TestBackPressed() {
    RUN_SUITE("okay_ui_back_pressed: Escape (a phone's back button arrives as Escape) asks to go back once, but not while typing in a field");
    okayuihost::platform::EventCollector c;
    OkayUI::ResetState();
    char text[32] = "";
    OkayUI::Rect field;
    int backs = 0;
    auto ui = [&] {
        OkayUI::BareNextWindow();
        if (OkayUI::Begin("back", 0, 0, 400, 800)) {
            if (okay_ui_back_pressed()) ++backs;
            okay_ui_input("##field", "Name", text, (int)sizeof text, 0);
            field = OkayUI::GetItemRect();
        }
        OkayUI::End();
    };
    auto frame = [&] { OkayUI::BeginFrame(c.Build(400.0f, 800.0f)); ui(); OkayUI::EndFrameData(); };
    auto key = [&](bool down) {
        okay::platform::Event e;
        e.type = down ? okay::platform::EventType::KeyDown : okay::platform::EventType::KeyUp;
        e.key = okay::platform::Key::Escape;
        c.Feed(e);
    };
    frame(); frame();
    CHECK(backs == 0);
    key(true); frame();
    CHECK(backs == 1);
    frame(); frame();            // held: once, not again every frame
    CHECK(backs == 1);
    key(false); frame();
    key(true); frame(); key(false); frame();
    CHECK(backs == 2);
    // typing in a field: Escape leaves the field and is not a Back
    okay::platform::Event t;
    t.type = okay::platform::EventType::FingerDown; t.fingerId = 1;
    t.fx = (field.x + field.w * 0.5f) / 400.0f; t.fy = (field.y + field.h * 0.5f) / 800.0f;
    c.Feed(t);
    t.type = okay::platform::EventType::FingerUp; c.Feed(t);
    frame(); frame();
    CHECK(OkayUI::WantsTextInput());
    key(true); frame(); key(false); frame();
    CHECK(backs == 2);
}

void TestDrawing(const fs::path& tmp) {
    RUN_SUITE("OkayUI drawing calls (the app's design system): colours, a tap on a hit area, icons and the mark draw, the safe area, the icon PNG");
    okayuihost::platform::EventCollector c;
    OkayUI::ResetState();
    int presses = 0, shapes = 0;
    float cx = -1.0f, cy = -1.0f, tw = 0.0f, th = 0.0f, after = 0.0f;
    auto ui = [&] {
        OkayUI::BareNextWindow();
        if (OkayUI::Begin("draw", 0, 0, 400, 800)) {
            okay_ui_cursor(&cx, &cy);
            okay_ui_rect(cx, cy, 100.0f, 40.0f, okay_ui_color(OKAY_UI_COLOR_ACCENT), 8.0f, 0.0f);
            const int r = okay_ui_hit("##b", cx, cy, 100.0f, 40.0f);
            if (r & OKAY_UI_HIT_PRESSED) ++presses;
            float x2 = 0.0f, y2 = 0.0f;
            okay_ui_cursor(&x2, &y2);
            CHECK(x2 == cx && y2 == cy);   // a hit area does not move the layout
            okay_ui_reserve(100.0f, 40.0f);
            okay_ui_cursor(&x2, &after);
            okay_ui_measure("Hello", 0.0f, &tw, &th);
            okay_ui_draw_text(cx, after, "Hello", okay_ui_color(OKAY_UI_COLOR_TEXT), 20.0f);
            if (shapes & 1) okay_ui_icon(OKAY_UI_ICON_HOME, 200.0f, 200.0f, 24.0f, okay_ui_color(OKAY_UI_COLOR_TEXT));
            if (shapes & 2) okay_ui_mark(300.0f, 300.0f, 60.0f);
            okay_ui_icon(-1, 0, 0, 24.0f, 0u);                  // out of range: nothing, no crash
            okay_ui_icon(OKAY_UI_ICON_COUNT, 0, 0, 24.0f, 0u);
        }
        OkayUI::End();
    };
    auto frame = [&] { OkayUI::BeginFrame(c.Build(400.0f, 800.0f)); ui(); OkayUI::EndFrameData(); };
    frame(); frame();
    const int plain = OkayUI::GetDrawData().vertexCount;
    shapes = 1; frame();
    const int vertsIcon = OkayUI::GetDrawData().vertexCount - plain;
    shapes = 2; frame();
    const int vertsMark = OkayUI::GetDrawData().vertexCount - plain;
    shapes = 0;
    CHECK(okay_ui_color(OKAY_UI_COLOR_ACCENT) != 0u && okay_ui_color(OKAY_UI_COLOR_ACCENT) != okay_ui_color(OKAY_UI_COLOR_PAGE));
    CHECK(okay_ui_color(999) == 0u && okay_ui_color(-1) == 0u);
    CHECK(after >= cy + 40.0f);          // reserve moved the layout down
    CHECK(tw > 10.0f && th > 4.0f);
    CHECK(vertsIcon > 0 && vertsMark > 0);
    okay::platform::Event e;
    e.type = okay::platform::EventType::FingerDown; e.fingerId = 3; e.fx = (cx + 50.0f) / 400.0f; e.fy = (cy + 20.0f) / 800.0f;
    c.Feed(e);
    e.type = okay::platform::EventType::FingerUp; c.Feed(e);
    frame(); frame();
    CHECK(presses == 1);
    // the safe area: set by hand, it is read back as given
    okay_ui_set_safe_area(0.0f, 47.0f, 0.0f, 34.0f);
    float l = -1, t = -1, r = -1, b = -1;
    okay_ui_safe_area(&l, &t, &r, &b);
    CHECK(l == 0.0f && t == 47.0f && r == 0.0f && b == 34.0f);
    okay_ui_set_safe_area(-5.0f, 0.0f, 0.0f, 0.0f);
    okay_ui_safe_area(&l, &t, &r, &b);
    CHECK(l == 0.0f);                    // never negative
    // a desktop has no haptics
    CHECK(okay_ui_haptic(OKAY_UI_HAPTIC_LIGHT) == 0);
    // the app icon (the window icon's planet at any size) and the launch screen
    const std::vector<std::uint8_t> icon = okay::AppIconRgba(180, true);
    CHECK(icon.size() == 180u * 180u * 4u);
    if (icon.size() == 180u * 180u * 4u) {
        const std::uint8_t* planet = &icon[(98u * 180u + 80u) * 4u];   // inside the planet (grid 30.5, 34.5 -> 86, 97 px): cyan
        const std::uint8_t* corner = &icon[0];                         // opaque: the corner is navy, not see-through
        CHECK(planet[2] > 120 && planet[1] > 80 && planet[0] < planet[2]);
        CHECK(corner[3] == 255 && corner[2] > corner[0]);
    }
    const std::vector<std::uint8_t> round = okay::AppIconRgba(64, false);
    CHECK(round.size() == 64u * 64u * 4u && round[3] == 0);           // the window icon keeps see-through rounded corners
    const std::vector<std::uint8_t> launch = okay::AppLaunchRgba(390, 844);
    CHECK(launch.size() == 390u * 844u * 4u && launch[0] == 23 && launch[1] == 23 && launch[2] == 26);
    CHECK(okay::AppIconRgba(0, true).empty() && okay::AppLaunchRgba(10, 0).empty());
    const std::string png = (tmp / "icon.png").string();
    CHECK(okay_ui_write_app_icon_png(png.c_str(), 180, 180, 1) == OKAY_OK);
    std::ifstream in(png, std::ios::binary);
    char sig[8] = {};
    in.read(sig, 8);
    CHECK(std::memcmp(sig, "\x89PNG\r\n\x1a\n", 8) == 0);
    CHECK(okay_ui_write_app_icon_png(png.c_str(), 180, 120, 1) == OKAY_ERR_ARGUMENT);   // an icon is square
    CHECK(okay_ui_write_app_icon_png(png.c_str(), 390, 844, 0) == OKAY_OK);
}

// ---- the Marketplace and the Community showcase, against a fake server -----------------------------------------------
struct MarketServer {
    SocialServer social;   // sign-in, blocks, friends and reports answer as in TestSocial
    std::string lastPatch, lastReview, lastListing, lastReport;
    int fileGets = 0;
    bool reviewed = false;
};
std::string Listing(long id, const char* title, const char* author, const char* authorId, const char* kind, long downloads,
                    const char* created, const char* status, bool featured, const std::string& file, const char* extra = "") {
    return "{\"id\":" + std::to_string(id) + ",\"author\":\"" + authorId + "\",\"author_name\":\"" + author + "\",\"title\":\"" + title +
           "\",\"description\":\"About " + title + "\",\"kind\":\"" + kind + "\",\"storage_path\":\"" + file + "\",\"downloads\":" +
           std::to_string(downloads) + ",\"created_at\":\"" + created + "\",\"status\":\"" + status + "\",\"review_note\":\"\",\"reviews_locked\":false,\"featured\":" +
           (featured ? "true" : "false") + extra + "}";
}
void MarketAnswer(void* user, const char* method, const char* url, const char* headers, const char* body, okay_http_reply* reply) {
    MarketServer& s = *static_cast<MarketServer*>(user);
    const std::string m = method, u = url, b = body ? body : "";
    auto say = [&](int status, const std::string& text) { okay_http_reply_set(reply, status, text.data(), text.size()); };
    auto has = [&](const std::string& x) { return u.find(x) != std::string::npos; };
    const std::string bucket = "https://fake.supabase.test/storage/v1/object/public/workshop/";
    if (has("/rest/v1/workshop_items")) {
        if (m == "PATCH") { s.lastPatch = u + " " + b; return say(204, ""); }
        if (m == "POST") { s.lastListing = b; return say(201, ""); }
        if (m == "DELETE") return say(204, "");
        if (has("select=status&limit=1")) return say(200, "[{\"status\":\"approved\"}]");
        return say(200, "[" + Listing(1, "Neon Drift", "sam", kSam, "game", 4210, "2026-11-20T10:00:00Z", "approved", true, bucket + "sam/neon.zip",
                                      ",\"platforms\":[\"windows\"],\"package_kind\":\"windows_exe\"") + "," +
                        Listing(2, "Space Props", "lee", kLee, "model", 980, "2026-11-28T10:00:00Z", "approved", false, bucket + "lee/props.zip") + "," +
                        Listing(3, "Orbit Hopper", "sam", kSam, "game", 3480, "2026-11-29T10:00:00Z", "approved", false, bucket + "sam/orbit.okaygame",
                                ",\"platforms\":[\"windows\",\"android\",\"ios\",\"web\"],\"package_kind\":\"data\"") + "," +
                        Listing(4, "Coin Hack", "troll", kTroll, "script", 9999, "2026-11-30T09:00:00Z", "approved", false, bucket + "troll/x.zip") + "," +
                        Listing(5, "My first game", "maya", kMe, "game", 0, "2026-11-30T10:00:00Z", "pending", false, bucket + "maya/first.zip") + "," +
                        Listing(6, "Secret pack", "lee", kLee, "texture", 5, "2026-11-30T11:00:00Z", "pending", false, bucket + "lee/s.zip") + "," +
                        Listing(7, "Jump Script", "lee", kLee, "script", 300, "2026-11-25T10:00:00Z", "approved", false, bucket + "lee/jump.zip") + "]");
    }
    if (has("/rest/v1/workshop_reviews")) {
        if (has("select=item_id,rating")) return say(200, "[{\"item_id\":1,\"rating\":4},{\"item_id\":1,\"rating\":5},{\"item_id\":2,\"rating\":5},{\"item_id\":3,\"rating\":3}]");
        if (m == "POST") { s.lastReview = b; s.reviewed = true; return say(201, ""); }
        if (m == "DELETE") { s.reviewed = false; return say(204, ""); }
        std::string o = "[{\"reviewer_name\":\"sam\",\"rating\":5,\"body\":\"Great\",\"created_at\":\"2026-11-29T10:00:00Z\"},"
                        "{\"reviewer_name\":\"troll\",\"rating\":1,\"body\":\"bad\",\"created_at\":\"2026-11-29T11:00:00Z\"}";
        if (s.reviewed) o += ",{\"reviewer_name\":\"maya\",\"rating\":4,\"body\":\"Fun\",\"created_at\":\"2026-11-30T11:00:00Z\"}";
        return say(200, o + "]");
    }
    if (has("/storage/v1/object/public/workshop/")) { ++s.fileGets; return say(200, std::string("PK\x03\x04 fake zip", 14)); }
    if (has("/rest/v1/profiles_visible")) {   // the friends list's names (Following)
        if (has(kMe)) return say(200, std::string("[{\"id\":\"") + kMe + "\",\"username\":\"maya\",\"display_name\":\"Maya\"}]");
        if (has(kSam)) return say(200, std::string("[{\"id\":\"") + kSam + "\",\"username\":\"sam\",\"display_name\":\"Sam Rivers\"}]");
        return say(200, "[]");
    }
    if (has("/rest/v1/reports")) { s.lastReport = b; return say(201, ""); }
    SocialAnswer(&s.social, method, url, headers, body, reply);
}

void TestMarketplace(const fs::path& tmp) {
    RUN_SUITE("account: the Marketplace, the Community showcase, Get, Saved and reviews (fake server)");
    const fs::path data = tmp / "market", config = data / "config";
    Write(data / "account_server.txt", "https://fake.supabase.test\n");
    Write(data / "account_apikey.txt", "anon-key\n");
    Write(data / "launcher.cfg", "theme=2\nwish=2\n");
    okay_account* a = okay_account_open(data.string().c_str(), config.string().c_str());
    CHECK(a != nullptr);
    if (!a) return;
    MarketServer srv;
    CHECK(okay_account_set_http(a, &MarketAnswer, &srv) == OKAY_OK);
    CHECK(okay_market_kind_count() == 9 && std::string(okay_market_kind_key(2)) == "model" && std::string(okay_market_kind_plural(2)) == "3D models");
    CHECK(std::string(okay_market_kind_label(0)) == "Full game" && std::string(okay_market_kind_key(99)).empty());
    CHECK(okay_account_market_refresh(a) == OKAY_ERR_REFUSED && okay_account_market_loaded(a) == 0);   // signed out
    CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);
    CHECK(okay_account_market_refresh(a) == OKAY_OK && okay_account_market_loaded(a) == 1);

    // Browse: the blocked seller's listing and someone else's in review are left out; mine in review shows (to me).
    CHECK(okay_account_market_query(a, 0, -1, 0.0f, nullptr, 0) == 5);
    okay_market_item_info it{};
    CHECK(okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 1 && it.featured == 1 && std::string(it.kind) == "game");
    CHECK(it.rating_count == 2 && it.rating > 4.49f && it.rating < 4.51f && std::string(it.file_name) == "neon.zip");
    CHECK(std::string(it.author_id) == kSam && it.mine == 0 && it.can_get == 1);   // a computer gets everything with a file
    CHECK(okay_account_market_item(a, 5, &it) == OKAY_ERR_ARGUMENT);
    // Popular, top rated, a category, a rating floor, a search
    CHECK(okay_account_market_query(a, 0, -1, 0.0f, "", 1) == 5 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 1);
    CHECK(okay_account_market_item(a, 1, &it) == OKAY_OK && it.id == 3);
    CHECK(okay_account_market_query(a, 0, -1, 0.0f, "", 2) == 5 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 2);
    CHECK(okay_account_market_query(a, 0, 0, 0.0f, "", 0) == 3);    // games: 1, 3 and mine
    CHECK(okay_account_market_query(a, 0, -1, 4.0f, "", 0) == 2);   // Neon Drift and Space Props
    CHECK(okay_account_market_query(a, 0, -1, 0.0f, "ORBIT", 0) == 1 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 3);
    CHECK(okay_account_market_query(a, 0, -1, 0.0f, "lee", 0) == 2);   // the seller's name is searched too
    CHECK(okay_account_market_kind_total(a, -1) == 5 && okay_account_market_kind_total(a, 6) == 1);
    // Your listings (mine, in review, with its state) and Saved (launcher.cfg's wish= lines)
    CHECK(okay_account_market_query(a, 1, -1, 0.0f, "", 0) == 1 && okay_account_market_item(a, 0, &it) == OKAY_OK);
    CHECK(it.id == 5 && it.mine == 1 && std::string(it.status) == "pending");
    CHECK(okay_account_market_query(a, 2, -1, 0.0f, "", 0) == 1 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 2 && it.saved == 1);
    CHECK(okay_account_market_save(a, 3, 1) == OKAY_OK && okay_account_market_save(a, 2, 0) == OKAY_OK);
    CHECK(okay_account_market_query(a, 2, -1, 0.0f, "", 0) == 1 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 3);
    const std::string cfg = Read(data / "launcher.cfg");
    CHECK(cfg.find("theme=2\n") == 0 && cfg.find("wish=3\n") != std::string::npos && cfg.find("wish=2") == std::string::npos);
    CHECK(okay_account_market_find(a, 4, &it) == OKAY_ERR_NOT_FOUND && okay_account_market_find(a, 6, &it) == OKAY_ERR_NOT_FOUND);

    // Get on a phone: a game made for computers and an iPhone script are refused in words; a phone game and a model download.
    CHECK(okay_account_market_set_platform(a, "ios") == OKAY_OK && okay_account_market_set_platform(a, "toaster") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_market_find(a, 1, &it) == OKAY_OK && it.can_get == 0 && std::string(it.get_note).find("computer") != std::string::npos);
    CHECK(okay_account_market_find(a, 7, &it) == OKAY_OK && it.can_get == 0);
    const int gets = srv.fileGets;
    CHECK(okay_account_market_get(a, 1) == OKAY_ERR_REFUSED && srv.fileGets == gets);
    CHECK(okay_account_market_get(a, 3) == OKAY_OK && srv.fileGets == gets + 1);
    CHECK(fs::exists(data / "downloads" / "orbit.okaygame") && std::string(okay_account_market_got_path(a)).find("orbit.okaygame") != std::string::npos);
    CHECK(Read(data / "downloads" / "orbit.okaygame.okayasset").find("id=3\n") != std::string::npos);
    CHECK(srv.lastPatch.find("id=eq.3") != std::string::npos && srv.lastPatch.find("\"downloads\":3481") != std::string::npos);
    CHECK(okay_account_market_find(a, 3, &it) == OKAY_OK && it.got == 1);
    CHECK(okay_account_market_set_platform(a, "android") == OKAY_OK && okay_account_market_find(a, 7, &it) == OKAY_OK && it.can_get == 1);
    CHECK(okay_account_market_set_platform(a, nullptr) == OKAY_OK);

    // The Community showcase: Featured (featured, then rated), New, Popular, Following (friends: sam), Your creations.
    CHECK(okay_account_market_showcase(a, 0) == 4 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 1);
    CHECK(okay_account_market_item(a, 1, &it) == OKAY_OK && it.id == 2);
    CHECK(okay_account_market_showcase(a, 1) == 4 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 3);
    CHECK(okay_account_market_showcase(a, 3) == 2);
    CHECK(okay_account_market_showcase(a, 4) == 1 && okay_account_market_item(a, 0, &it) == OKAY_OK && it.id == 5);
    CHECK(okay_account_market_by(a, kSam, "sam") == 2 && okay_account_market_by(a, kTroll, "troll") == 0);
    CHECK(okay_account_market_creators(a, 5) == 2);
    okay_creator_info cr{};
    CHECK(okay_account_market_creator(a, 0, &cr) == OKAY_OK && std::string(cr.name) == "sam" && cr.creations == 2 && cr.downloads == 7690);

    // Reviews: the blocked person's is left out; mine is written, then deleted.
    CHECK(okay_account_market_reviews_refresh(a, 1) == OKAY_OK && okay_account_market_review_count(a) == 1);
    okay_market_review_info rv{};
    CHECK(okay_account_market_review(a, 0, &rv) == OKAY_OK && std::string(rv.reviewer) == "sam" && rv.rating == 5 && rv.mine == 0);
    CHECK(okay_account_market_review_send(a, 1, 9, "x") == OKAY_ERR);
    CHECK(okay_account_market_review_send(a, 1, 4, "Fun") == OKAY_OK && srv.lastReview.find("\"rating\":4") != std::string::npos);
    CHECK(okay_account_market_review_count(a) == 2 && okay_account_market_review(a, 1, &rv) == OKAY_OK && rv.mine == 1);
    CHECK(okay_account_market_review_delete(a, 1) == OKAY_OK && okay_account_market_review_count(a) == 1);

    // Report a listing; take down my own (not someone else's).
    CHECK(okay_account_report(a, "market_item", "2", "spam", "") == OKAY_OK);
    CHECK(srv.social.lastReport.find("market_item") != std::string::npos || srv.lastReport.find("market_item") != std::string::npos);
    CHECK(okay_account_market_remove(a, 2) == OKAY_ERR_REFUSED);
    CHECK(okay_account_market_remove(a, 5) == OKAY_OK && okay_account_market_query(a, 1, -1, 0.0f, "", 0) == 0);
    // Publishing needs a real file and a known kind before anything is sent.
    const int calls = srv.social.nextId;
    CHECK(okay_account_market_publish(a, "Pack", "", "nonsense", (data / "launcher.cfg").string().c_str()) == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_market_publish(a, "Pack", "", "model", (data / "nothing.zip").string().c_str()) == OKAY_ERR_ARGUMENT);
    CHECK(srv.social.nextId == calls && srv.lastListing.empty());
    // An iPhone lists no scripts or templates (App Store 2.5.2); a phone lists only data-folder games, checked before the upload.
    CHECK(okay_account_market_set_platform(a, "ios") == OKAY_OK);
    CHECK(okay_account_market_publish(a, "Pack", "", "script", (data / "launcher.cfg").string().c_str()) == OKAY_ERR_REFUSED);
    CHECK(okay_account_market_publish(a, "Pack", "", "template", (data / "launcher.cfg").string().c_str()) == OKAY_ERR_REFUSED);
    CHECK(okay_account_market_publish_game(a, "Moss", "", (data / "launcher.cfg").string().c_str(), "ios", "windows_exe") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_market_publish_game(a, "Moss", "", (data / "launcher.cfg").string().c_str(), "", "data") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_market_publish_game(a, "Moss", "", (data / "nothing.zip").string().c_str(), "ios", "data") == OKAY_ERR_ARGUMENT);
    CHECK(srv.social.nextId == calls && srv.lastListing.empty());
    CHECK(okay_account_market_set_platform(a, nullptr) == OKAY_OK);

    CHECK(okay_account_market_item(nullptr, 0, &it) == OKAY_ERR_ARGUMENT && okay_account_market_query(nullptr, 0, -1, 0, "", 0) == OKAY_ERR_ARGUMENT);
    okay_account_close(a);
}

// ---- the forums (votes, joining, edits, moderation, a profile) and the servers (pings, favourites), against a fake server --

/// The fake server's answer to maya's sign-in.
std::string MayaSignedIn() {
    return std::string("{\"access_token\":\"") + kToken + "\",\"refresh_token\":\"r1\",\"user\":{\"user_metadata\":{\"username\":\"maya\"}}}";
}
/// An account on a data folder `name` under `tmp` that names the fake server, its requests answered by `fn`; signed in as maya.
okay_account* OpenSignedIn(const fs::path& tmp, const char* name, okay_http_fn fn, void* user) {
    const fs::path data = tmp / name;
    for (const char* f : {"account_server.txt", "account_apikey.txt"})
        Write(data / f, std::string(f) == "account_server.txt" ? "https://fake.supabase.test\n" : "anon-key\n");
    okay_account* a = okay_account_open(data.string().c_str(), (data / "config").string().c_str());
    if (!a) return nullptr;
    okay_account_set_http(a, fn, user);
    if (okay_account_sign_in(a, "maya@example.com", "pw-123") != OKAY_OK) { okay_account_close(a); return nullptr; }
    return a;
}
struct ForumServer {
    // (id, section, author id, author name, title, pinned, locked)
    struct Th { long id, section; std::string authorId, author, title; bool pinned, locked; };
    std::vector<Th> threads = {{1, 0, kSam, "sam", "Welcome", true, false},
                               {2, 3, kMe, "maya", "Snow map", false, false},
                               {3, 3, kLee, "lee", "Desert map", false, false}};
    // (id, thread, author id, author name, body, when)
    struct Po { long id, thread; std::string authorId, author, body, at; };
    std::vector<Po> posts = {{10, 3, kSam, "sam", "Nice dunes", "2026-11-30T12:00:00Z"},
                             {11, 3, kMe, "maya", "Thanks @lee https://example.com/map", "2026-11-30T12:30:00Z"},
                             {12, 2, kLee, "lee", "Love the snow", "2026-11-30T09:00:00Z"}};
    std::vector<std::pair<std::string, long>> votes = {{"thread:3", 1}, {"thread:3", 1}, {"thread:2", -1}};   // others' votes
    std::vector<std::pair<std::string, int>> mine;   // my votes (kind:id, value)
    std::vector<long> edited;
    std::string joinedHelp, servers;
    int edits = 0;
    bool editsAllowed = true;   // a server with docs/sql/forum_edits.sql
};

void ForumAnswer(void* user, const char* method, const char* url, const char* headers, const char* body, okay_http_reply* reply) {
    ForumServer& s = *static_cast<ForumServer*>(user);
    const std::string m = method, u = url, b = body ? body : "", h = headers ? headers : "";
    auto say = [&](int status, const std::string& text) { okay_http_reply_set(reply, status, text.data(), text.size()); };
    auto has = [&](const std::string& x) { return u.find(x) != std::string::npos; };
    auto idIn = [&](const std::string& key) { const std::size_t at = u.find(key); return at == std::string::npos ? -1L : std::atol(u.c_str() + at + key.size()); };
    auto thJson = [&](const ForumServer::Th& t) {
        return "{\"id\":" + std::to_string(t.id) + ",\"title\":\"" + t.title + "\",\"author\":\"" + t.authorId + "\",\"author_name\":\"" +
               t.author + "\",\"created_at\":\"2026-11-30T0" + std::to_string(t.id) + ":00:00Z\",\"body\":\"text " + std::to_string(t.id) +
               "\",\"category\":\"\",\"section_id\":" + (t.section ? std::to_string(t.section) : std::string("null")) +
               ",\"pinned\":" + (t.pinned ? "true" : "false") + ",\"locked\":" + (t.locked ? "true" : "false") + "}";
    };
    if (has("grant_type=password")) return say(200, MayaSignedIn());
    if (has("/rest/v1/profiles")) {
        const std::string who = has("username=eq.maya") ? kMe : has("username=eq.lee") ? kLee : "";
        if (has("select=id&")) return say(200, who.empty() ? std::string("[]") : "[{\"id\":\"" + who + "\"}]");
        if (has(std::string("id=eq.") + kLee))
            return say(200, std::string("[{\"id\":\"") + kLee + "\",\"username\":\"lee\",\"display_name\":\"Lee\",\"bio\":\"I make maps\","
                                "\"status\":\"\",\"playing\":\"Star Arena\",\"last_seen\":null,\"created_at\":\"2026-01-02T00:00:00Z\"}]");
        return say(200, "[]");
    }
    if (has("/rest/v1/friendships")) return say(200, has(kLee) ? std::string("[{\"id\":8,\"status\":\"pending\",\"requester\":\"") + kLee + "\",\"addressee\":\"" + kMe + "\"}]" : "[]");
    if (has("/rest/v1/blocks")) return say(200, "[]");
    if (has("/rest/v1/rpc/my_role_rank")) return say(200, "0");
    if (has("/rest/v1/forum_sections")) {
        auto sec = [](int id, const char* slug, const char* name, int color) {
            return "{\"id\":" + std::to_string(id) + ",\"slug\":\"" + slug + "\",\"name\":\"" + name + "\",\"description\":\"\",\"color\":" +
                   std::to_string(color) + ",\"owner\":\"" + kSam + "\"}";
        };
        return say(200, "[" + sec(3, "maps", "Maps", 5) + "," + sec(4, "help", "Help", 0) + "]");
    }
    if (has("/rest/v1/rpc/forum_section_counts")) return say(200, "[{\"section_id\":3,\"members\":4,\"threads\":2},{\"section_id\":4,\"members\":1,\"threads\":0}]");
    if (has("/rest/v1/forum_section_members")) {
        if (m == "POST") { s.joinedHelp = b; return say(201, ""); }
        if (m == "DELETE") { s.joinedHelp = "left " + u; return say(204, ""); }
        return say(200, "[{\"section_id\":3,\"role\":\"moderator\"}]");
    }
    if (has("/rest/v1/forum_section_bans")) return say(200, "[]");
    if (has("/rest/v1/forum_votes")) {
        const std::string kind = has("target_kind=eq.post") || b.find("\"post\"") != std::string::npos ? "post" : "thread";
        if (m == "DELETE") {
            const std::string key = kind + ":" + std::to_string(idIn("target_id=eq."));
            s.mine.erase(std::remove_if(s.mine.begin(), s.mine.end(), [&](const auto& v) { return v.first == key; }), s.mine.end());
            return say(204, "");
        }
        if (m == "POST") {
            const std::size_t at = b.find("\"target_id\":"), vt = b.find("\"value\":");
            s.mine.push_back({kind + ":" + std::to_string(std::atol(b.c_str() + at + 12)), (int)std::atol(b.c_str() + vt + 8)});
            return say(201, "");
        }
        std::string o = "[";
        auto add = [&](const std::string& key, long v) {
            if (key.rfind(kind + ":", 0) != 0) return;
            o += (o.size() > 1 ? "," : "") + std::string("{\"target_id\":") + key.substr(kind.size() + 1) + ",\"value\":" + std::to_string(v) + "}";
        };
        if (!has("voter=eq.")) for (const auto& v : s.votes) add(v.first, v.second);
        for (const auto& v : s.mine) add(v.first, v.second);
        return say(200, o + "]");
    }
    if (has("/rest/v1/forum_threads")) {
        const long id = idIn("id=eq.");
        const bool rows = h.find("return=representation") != std::string::npos;
        for (auto it = s.threads.begin(); it != s.threads.end(); ++it) {
            if (it->id != id) continue;
            const bool mod = it->section == 3, mineT = it->authorId == kMe;   // I moderate Maps; staff nowhere
            if (m == "DELETE") {
                if (!(mod || mineT)) return say(200, rows ? "[]" : "");
                const std::string j = thJson(*it); s.threads.erase(it); return say(200, "[" + j + "]");
            }
            if (m == "PATCH") {
                if (b.find("\"title\"") != std::string::npos) {   // an edit
                    if (!mineT || !s.editsAllowed) return say(200, "[]");
                    ++s.edits; s.edited.push_back(id);
                    const std::size_t at = b.find("\"title\":\"") + 9; it->title = b.substr(at, b.find('"', at) - at);
                    return say(200, "[" + thJson(*it) + "]");
                }
                if (!mod) return say(200, "[]");
                if (b.find("pinned") != std::string::npos) it->pinned = b.find("true") != std::string::npos;
                if (b.find("locked") != std::string::npos) it->locked = b.find("true") != std::string::npos;
                return say(200, "[" + thJson(*it) + "]");
            }
        }
        if (m != "GET") return say(200, "[]");
        std::string o = "[";
        if (has("edited_at=not.is.null")) {
            for (long e : s.edited) o += (o.size() > 1 ? "," : "") + std::string("{\"id\":") + std::to_string(e) + ",\"edited_at\":\"2026-11-30T14:00:00Z\"}";
            return say(200, o + "]");
        }
        for (const auto& t : s.threads) o += (o.size() > 1 ? "," : "") + thJson(t);
        return say(200, o + "]");
    }
    if (has("/rest/v1/forum_posts")) {
        const long id = idIn("id=eq.");
        if (m == "PATCH" || m == "DELETE") {
            for (auto it = s.posts.begin(); it != s.posts.end(); ++it)
                if (it->id == id) {
                    const bool mineP = it->authorId == kMe;
                    if (m == "PATCH") {
                        if (!mineP || !s.editsAllowed) return say(200, "[]");
                        const std::size_t at = b.find("\"body\":\"") + 8; it->body = b.substr(at, b.find('"', at) - at);
                        return say(200, "[{\"id\":" + std::to_string(id) + "}]");
                    }
                    const bool mod = it->thread == 3 || it->thread == 2;   // both in Maps
                    if (!(mineP || mod)) return say(200, "[]");
                    s.posts.erase(it);
                    return say(200, "[{\"id\":" + std::to_string(id) + "}]");
                }
            return say(200, "[]");
        }
        if (has("edited_at=not.is.null")) return say(400, "{\"message\":\"column forum_posts.edited_at does not exist\"}");   // before forum_edits.sql
        std::string o = "[";
        for (const auto& p : s.posts) {
            const std::string j = "{\"id\":" + std::to_string(p.id) + ",\"thread_id\":" + std::to_string(p.thread) + ",\"author\":\"" + p.authorId +
                                  "\",\"author_name\":\"" + p.author + "\",\"body\":\"" + p.body + "\",\"created_at\":\"" + p.at + "\"}";
            if (has("select=thread_id") || has("thread_id=eq." + std::to_string(p.thread))) o += (o.size() > 1 ? "," : "") + j;
        }
        return say(200, o + "]");
    }
    if (has("/rest/v1/game_sessions")) return say(200, s.servers);
    // anything else: no answer
}

void TestForums(const fs::path& tmp) {
    RUN_SUITE("account: forums with votes, joining, edits, moderation (fake server)");
    ForumServer srv;
    okay_account* a = OpenSignedIn(tmp, "forums", &ForumAnswer, &srv);
    CHECK(a != nullptr);
    if (!a) return;
    CHECK(okay_account_forums_refresh(a) == OKAY_OK && okay_account_forum_section_count(a) == 3);

    // Sections: my role, who may moderate, the newest activity (Desert map's newest reply, 12:30), the colour.
    okay_forum_section_info sec{};
    CHECK(okay_account_forum_section(a, 0, &sec) == OKAY_OK && sec.id == 0 && sec.can_moderate == 0);
    CHECK(okay_account_forum_section(a, 1, &sec) == OKAY_OK && sec.id == 3 && sec.role == OKAY_FORUM_ROLE_MODERATOR &&
          sec.can_moderate == 1 && sec.joined == 1 && sec.color == 5 && sec.threads == 2);
    CHECK(sec.latest == 1796041800);   // 2026-11-30T12:30:00Z
    CHECK(okay_account_forum_section(a, 2, &sec) == OKAY_OK && sec.id == 4 && sec.role == OKAY_FORUM_ROLE_NONE && sec.can_moderate == 0);

    // Threads: scores, my vote, mine, the newest reply, every section at once.
    CHECK(okay_account_forum_threads_in(a, OKAY_FORUM_ALL_SECTIONS) == 3);
    CHECK(okay_account_forum_threads_in(a, 3) == 2);
    okay_forum_thread_info th{};
    CHECK(okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.score == 2 && th.my_vote == 0 && th.replies == 2 && th.mine == 0 &&
          th.can_moderate == 1 && std::string(th.author_id) == kLee && th.latest == 1796041800);
    CHECK(okay_account_forum_thread_get(a, 2, &th) == OKAY_OK && th.score == -1 && th.mine == 1 && th.edited == 0);
    CHECK(okay_account_forum_thread_get(a, 1, &th) == OKAY_OK && th.can_moderate == 0 && th.pinned == 1);
    CHECK(okay_account_forum_thread_get(a, 99, &th) == OKAY_ERR_NOT_FOUND);

    // Votes: up, then taken back; the score follows, and the server has one vote of mine at most.
    CHECK(okay_account_forum_vote(a, 3, 0, 1) == OKAY_OK);
    CHECK(okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.score == 3 && th.my_vote == 1 && srv.mine.size() == 1);
    CHECK(okay_account_forum_vote(a, 3, 0, -1) == OKAY_OK);
    CHECK(okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.score == 1 && th.my_vote == -1 && srv.mine.size() == 1);
    CHECK(okay_account_forum_vote(a, 3, 0, 0) == OKAY_OK);
    CHECK(okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.score == 2 && th.my_vote == 0 && srv.mine.empty());
    CHECK(okay_account_forums_refresh(a) == OKAY_OK && okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.score == 2);

    // Replies: votes on a reply, mine, who may remove (I moderate Maps), and "edited" read where the server has it.
    CHECK(okay_account_forum_posts_refresh(a, 3) == OKAY_OK && okay_account_forum_post_count(a) == 2);
    okay_forum_post_info po{};
    CHECK(okay_account_forum_post(a, 1, &po) == OKAY_OK && po.id == 11 && po.mine == 1 && po.can_remove == 1 && po.edited == 0);
    CHECK(okay_account_forum_post(a, 0, &po) == OKAY_OK && po.mine == 0 && po.can_remove == 1);
    CHECK(okay_account_forum_vote(a, 3, 10, 1) == OKAY_OK && okay_account_forum_post(a, 0, &po) == OKAY_OK && po.score == 1 && po.my_vote == 1);
    CHECK(srv.mine.size() == 1 && srv.mine[0].first == "post:10");

    // Edits: mine only; a server without the forum update says so in words.
    CHECK(okay_account_forum_edit_post(a, 11, "Thanks @lee!") == OKAY_OK && okay_account_forum_post(a, 1, &po) == OKAY_OK &&
          std::string(po.body) == "Thanks @lee!" && po.edited == 1);
    CHECK(okay_account_forum_edit_post(a, 10, "not mine") == OKAY_ERR_REFUSED);
    CHECK(okay_account_forum_edit_post(a, 11, "") == OKAY_ERR_ARGUMENT);
    CHECK(okay_account_forum_edit_thread(a, 2, "Snow map v2", "Now with trees") == OKAY_OK && srv.edits == 1);
    CHECK(okay_account_forum_thread_get(a, 2, &th) == OKAY_OK && std::string(th.title) == "Snow map v2" && th.edited == 1);
    srv.editsAllowed = false;
    CHECK(okay_account_forum_edit_thread(a, 2, "Snow map v3", "") == OKAY_ERR_REFUSED);
    CHECK(std::string(okay_account_message(a)).find("forum update") != std::string::npos);
    CHECK(okay_account_forum_edit_thread(a, 3, "Mine now", "") == OKAY_ERR_REFUSED);

    // Moderation: pin and lock in Maps (a moderator there); the general board says no (not staff).
    CHECK(okay_account_forum_pin(a, 3, 1) == OKAY_OK && okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.pinned == 1);
    CHECK(okay_account_forum_lock(a, 3, 1) == OKAY_OK && okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.locked == 1);
    CHECK(okay_account_forum_lock(a, 3, 0) == OKAY_OK && okay_account_forum_thread_get(a, 3, &th) == OKAY_OK && th.locked == 0);
    CHECK(okay_account_forum_pin(a, 1, 0) == OKAY_ERR_REFUSED && okay_account_forum_thread_get(a, 1, &th) == OKAY_OK && th.pinned == 1);
    CHECK(okay_account_forum_threads_in(a, 3) == 2 && okay_account_forum_thread(a, 0, &th) == OKAY_OK && th.id == 3);   // pinned first

    // Removing: a reply as a moderator, my own post, and someone's post where I am not a moderator.
    CHECK(okay_account_forum_remove_post(a, 10) == OKAY_OK && okay_account_forum_post_count(a) == 1);
    CHECK(okay_account_forum_remove_thread(a, 1) == OKAY_ERR_REFUSED);
    CHECK(okay_account_forum_remove_thread(a, 2) == OKAY_OK && okay_account_forum_thread_get(a, 2, &th) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_account_forum_section(a, 1, &sec) == OKAY_OK && sec.threads == 1);

    // Joining and leaving a section.
    CHECK(okay_account_forum_join(a, 4, 1) == OKAY_OK && srv.joinedHelp.find("\"section_id\":4") != std::string::npos);
    CHECK(okay_account_forum_section(a, 2, &sec) == OKAY_OK && sec.joined == 1 && sec.role == OKAY_FORUM_ROLE_MEMBER && sec.members == 2);
    CHECK(okay_account_forum_join(a, 4, 0) == OKAY_OK && okay_account_forum_section(a, 2, &sec) == OKAY_OK && sec.joined == 0);
    CHECK(okay_account_forum_join(a, 0, 1) == OKAY_ERR_ARGUMENT);

    okay_account_close(a);
}

void TestServers(const fs::path& tmp) {
    RUN_SUITE("account: servers pinged over UDP without waiting, favourites and history in servers.cfg, who is playing");
    const fs::path config = tmp / "servers" / "config";
    // a favourite saved by the launcher that is not listed now
    Write(config / "servers.cfg", "fav\t127.0.0.1:1\tKart Rally\tOld kart server\t100\n");
    okay::Scene ss("Server");
    auto* host = ss.CreateGameObject("Net")->AddComponent<okay::NetworkManager>();
    host->serverName = "Live arena"; host->gameId = "Star Arena"; host->mapName = "Docks"; host->maxPlayers = 6;
    host->dedicated = true;   // a listen server counts its host as a player too
    CHECK(host->StartServer(0));
    ss.Start();
    const std::string port = std::to_string(host->ServerPort());
    ForumServer srv;
    srv.servers = "[{\"id\":\"s1\",\"name\":\"Arena (listed)\",\"room\":\"\",\"host_addr\":\"127.0.0.1\",\"port\":" + port +
                  ",\"players\":4,\"max_players\":8,\"region\":\"EU\",\"game\":\"Star Arena\",\"map\":\"Old map\",\"has_password\":false,"
                  "\"dedicated\":false,\"host_id\":\"" + std::string(kSam) + "\"}]";
    okay_account* a = OpenSignedIn(tmp, "servers", &ForumAnswer, &srv);
    CHECK(a != nullptr);
    if (!a) return;
    CHECK(okay_account_servers_refresh(a, nullptr) == OKAY_OK && okay_account_server_count(a) == 2);
    okay_game_server_info gs{};
    CHECK(okay_account_server(a, 0, &gs) == OKAY_OK && gs.listed == 1 && gs.favorite == 0 && gs.ping_state == OKAY_PING_NONE && gs.ping_ms == -1);
    CHECK(okay_account_server(a, 1, &gs) == OKAY_OK && gs.listed == 0 && gs.favorite == 1 && std::string(gs.name) == "Old kart server" &&
          std::string(gs.join_link).rfind("okay://join?", 0) == 0);

    // The ping: started, then polled while the server runs (one thread, as the app does it); the live answer replaces the
    // listing's player count and map; nobody answers at port 1.
    CHECK(okay_account_servers_ping(a) == OKAY_OK);
    CHECK(okay_account_server(a, 0, &gs) == OKAY_OK && gs.ping_state == OKAY_PING_WAITING);
    int polls = 0;
    while (okay_account_servers_ping_poll(a) && polls < 2000) { ss.Update(0.01f); okay::platform::DelayMs(1); ++polls; }
    CHECK(okay_account_server(a, 0, &gs) == OKAY_OK && gs.ping_state == OKAY_PING_ANSWERED && gs.ping_ms >= 0 && gs.ping_ms < 1000);
    if (!(gs.players == 0 && gs.max_players == 6)) std::printf("ping answer: %d of %d on %s, %d ms\n", gs.players, gs.max_players, gs.map, gs.ping_ms);
    CHECK(gs.players == 0 && gs.max_players == 6 && std::string(gs.map) == "Docks");
    CHECK(okay_account_server(a, 1, &gs) == OKAY_OK && gs.ping_state == OKAY_PING_NO_ANSWER && gs.ping_ms == -1);
    CHECK(okay_account_servers_ping_poll(a) == 0);

    // Who is playing (nobody yet): asked and answered without waiting.
    CHECK(okay_account_server_players(a, 0) == OKAY_OK && okay_account_server_players_state(a) == OKAY_PING_WAITING);
    polls = 0;
    while (okay_account_server_players_poll(a) && polls < 2000) { ss.Update(0.01f); okay::platform::DelayMs(1); ++polls; }
    CHECK(okay_account_server_players_state(a) == OKAY_PING_ANSWERED && okay_account_server_player_count(a) == 0);

    // Favourites and history: written to servers.cfg, the launcher's file, and read back by the next refresh.
    CHECK(okay_account_server_favorite(a, 0, 1) == OKAY_OK && okay_account_server_remember(a, 0) == OKAY_OK);
    CHECK(okay_account_server_favorite(a, 1, 0) == OKAY_OK);
    std::ifstream f(config / "servers.cfg");
    const std::string cfg((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(cfg.find("fav\t127.0.0.1:" + port + "\tStar Arena") != std::string::npos && cfg.find("hist\t127.0.0.1:" + port) != std::string::npos);
    CHECK(cfg.find("Old kart server") == std::string::npos);
    CHECK(okay_account_servers_refresh(a, nullptr) == OKAY_OK && okay_account_server_count(a) == 1);
    CHECK(okay_account_server(a, 0, &gs) == OKAY_OK && gs.favorite == 1 && gs.last_played > 0);
    CHECK(okay_account_server_favorite(a, 5, 1) == OKAY_ERR_ARGUMENT);
    okay_account_close(a);
}


// ---- the cloud: projects backed up and synced between two devices, and a game shared to test (fake server) ---------------
const char* const kMayaToken = "eyJhbGciOiJub25lIn0.eyJzdWIiOiIxMTExMTExMS0xMTExLTQxMTEtODExMS0xMTExMTExMTExMTEiLCJleHAiOjQxMDI0NDQ4MDB9.sig";
const char* const kSamToken = "eyJhbGciOiJub25lIn0.eyJzdWIiOiIyMjIyMjIyMi0yMjIyLTQyMjItODIyMi0yMjIyMjIyMjIyMjIiLCJleHAiOjQxMDI0NDQ4MDB9.sig";

/// The server of docs/sql/project_sync.sql and test_sessions.sql, as far as the client sees it: projects with a revision and
/// a file list, contents stored once by SHA-256, commits that refuse a stale revision, test sessions that freeze a revision.
struct CloudServer {
    struct File { std::string sha; long long size = 0; bool deleted = false; long long rev = 0; };
    struct Project { std::string owner, name; long long rev = 0; std::map<std::string, File> files; };
    struct Session { long long id = 0; std::string owner, project, title, code, access; long long rev = 0; bool revoked = false;
                     std::map<std::string, File> files; std::set<std::string> joined; };
    std::map<std::string, Project> projects;
    std::map<std::string, std::string> blobs;   // "<owner>/<project>/<sha>" -> bytes
    std::map<long long, Session> sessions;
    int uploads = 0, reads = 0, commits = 0, nextProject = 1;
    long long nextSession = 7;
    bool online = true;
    std::string lastReport, lastBlock;
    std::set<std::string> blocked;   // sam's blocks (account ids)
};

std::string Q(const std::string& url, const std::string& key) {   // a query value ("eq." kept)
    const std::size_t at = url.find(key + "=");
    if (at == std::string::npos || (at > 0 && url[at - 1] != '?' && url[at - 1] != '&')) return {};
    const std::size_t end = url.find('&', at);
    return url.substr(at + key.size() + 1, end == std::string::npos ? std::string::npos : end - at - key.size() - 1);
}
std::string JsonField(const std::string& body, const std::string& key) {
    char* t = okay_json_text(body.c_str(), key.c_str());
    return Take(t);
}

void CloudAnswer(void* user, const char* method, const char* url, const char* headers, const char* body, okay_http_reply* reply) {
    CloudServer& s = *static_cast<CloudServer*>(user);
    if (!s.online) return;   // no answer
    const std::string m = method, u = url, h = headers ? headers : "";
    const std::string b(body ? body : "", body ? okay_http_request_body_size(reply) : 0);
    auto say = [&](int status, const std::string& text) { okay_http_reply_set(reply, status, text.data(), text.size()); };
    const std::string me = h.find(kSamToken) != std::string::npos ? kSam : h.find(kMayaToken) != std::string::npos ? kMe : "";
    if (u.find("/auth/v1/token?grant_type=password") != std::string::npos) {
        const bool sam = b.find("sam@example.com") != std::string::npos;
        return say(200, std::string("{\"access_token\":\"") + (sam ? kSamToken : kMayaToken) + "\",\"refresh_token\":\"r\",\"user\":{\"user_metadata\":{\"username\":\"" + (sam ? "sam" : "maya") + "\"}}}");
    }
    const std::string base = "https://fake.supabase.test";
    const std::string path = u.substr(base.size(), u.find('?') == std::string::npos ? std::string::npos : u.find('?') - base.size());
    // ---- Storage
    const std::string up = "/storage/v1/object/projects/", rd = "/storage/v1/object/authenticated/projects/";
    if (m == "POST" && path.rfind(up, 0) == 0) {
        const std::string obj = path.substr(up.size());
        if (obj.rfind(me + "/", 0) != 0) return say(403, "{\"message\":\"new row violates row-level security policy\"}");
        s.blobs[obj] = b;
        ++s.uploads;
        return say(200, "{\"Key\":\"projects/" + obj + "\"}");
    }
    if (m == "GET" && path.rfind(rd, 0) == 0) {
        const std::string obj = path.substr(rd.size());
        bool allowed = obj.rfind(me + "/", 0) == 0;
        for (const auto& kv : s.sessions)
            if (!kv.second.revoked && kv.second.joined.count(me))
                for (const auto& f : kv.second.files) allowed = allowed || kv.second.owner + "/" + kv.second.project + "/" + f.second.sha == obj;
        auto it = s.blobs.find(obj);
        if (!allowed || it == s.blobs.end()) return say(400, "{\"statusCode\":\"404\",\"error\":\"not_found\"}");
        ++s.reads;
        return say(200, it->second);
    }
    // ---- tables and functions
    if (path == "/rest/v1/cloud_projects" && m == "POST") {
        char id[40];
        std::snprintf(id, sizeof id, "aaaaaaaa-0000-4000-8000-%012d", s.nextProject++);
        s.projects[id] = CloudServer::Project{me, JsonField(b, "name"), 0, {}};
        return say(201, std::string("[{\"id\":\"") + id + "\"}]");
    }
    if (path == "/rest/v1/cloud_projects" && m == "GET") {
        const std::string only = Q(u, "id");
        std::string out;
        for (const auto& kv : s.projects) {
            if (kv.second.owner != me || (!only.empty() && only != "eq." + kv.first)) continue;
            out += (out.empty() ? "" : ",") + std::string("{\"id\":\"") + kv.first + "\",\"name\":\"" + kv.second.name +
                   "\",\"revision\":" + std::to_string(kv.second.rev) + ",\"updated_at\":\"2026-12-01T10:00:00Z\"}";
        }
        return say(200, "[" + out + "]");
    }
    if (path == "/rest/v1/cloud_project_files" && m == "GET") {
        const std::string pid = Q(u, "project_id").size() > 3 ? Q(u, "project_id").substr(3) : "";
        const long long offset = std::atoll(Q(u, "offset").c_str());
        std::string out;
        long long i = 0;
        for (const auto& kv : s.projects) {
            if (kv.second.owner != me || (!pid.empty() && pid != kv.first)) continue;
            for (const auto& f : kv.second.files) {
                if (pid.empty() && f.second.deleted) continue;   // the storage total asks for live files only
                if (i++ < offset) continue;
                out += (out.empty() ? "" : ",") + fakecloud::FileRow("\"" + f.first + "\"", f.second.sha, (std::uint64_t)f.second.size,
                                                                     f.second.deleted, f.second.rev, "\"\"");
            }
        }
        return say(200, "[" + out + "]");
    }
    if (path == "/rest/v1/rpc/project_commit") {
        auto it = s.projects.find(JsonField(b, "p_project"));
        if (it == s.projects.end() || it->second.owner != me) return say(404, "{\"message\":\"okay_rule:no_such_project\"}");
        double baseRev = -1;
        okay_json_number(b.c_str(), "p_base_revision", &baseRev);
        if ((long long)baseRev != it->second.rev) return say(409, "{\"code\":\"PT409\",\"message\":\"okay_rule:stale_revision\"}");
        const long long next = it->second.rev + 1;
        for (int i = 0;; ++i) {
            const std::string at = "p_changes." + std::to_string(i);
            const std::string p = JsonField(b, at + ".path");
            if (p.empty()) break;
            double del = 0;
            if (okay_json_number(b.c_str(), (at + ".deleted").c_str(), &del) == OKAY_OK && del == 1.0) {
                it->second.files[p] = CloudServer::File{"", 0, true, next};
                continue;
            }
            const std::string sha = JsonField(b, at + ".sha256");
            double size = 0;
            okay_json_number(b.c_str(), (at + ".size").c_str(), &size);
            if (!s.blobs.count(me + "/" + it->first + "/" + sha)) return say(409, "{\"message\":\"okay_rule:content_missing\"}");
            it->second.files[p] = CloudServer::File{sha, (long long)size, false, next};
        }
        it->second.rev = next;
        ++s.commits;
        return say(200, std::to_string(next));
    }
    if (path == "/rest/v1/rpc/test_session_publish") {
        auto it = s.projects.find(JsonField(b, "p_project"));
        if (it == s.projects.end() || it->second.owner != me) return say(404, "{\"message\":\"okay_rule:no_such_project\"}");
        if (it->second.rev == 0) return say(409, "{\"message\":\"okay_rule:nothing_synced\"}");
        CloudServer::Session ss;
        ss.id = s.nextSession++;
        ss.owner = me; ss.project = it->first; ss.title = JsonField(b, "p_title"); ss.access = JsonField(b, "p_access");
        ss.rev = it->second.rev;
        ss.code = "QWER" + std::to_string(2340 + ss.id).substr(0, 4);
        for (char& c : ss.code) if (c == '0' || c == '1') c = 'Z';
        for (const auto& f : it->second.files) if (!f.second.deleted) ss.files[f.first] = f.second;
        s.sessions[ss.id] = ss;
        return say(200, "{\"id\":" + std::to_string(ss.id) + ",\"code\":\"" + ss.code + "\",\"revision\":" + std::to_string(ss.rev) +
                            ",\"expires_at\":\"2099-12-03T10:00:00Z\"}");
    }
    if (path == "/rest/v1/rpc/test_session_join") {
        for (auto& kv : s.sessions)
            if (kv.second.code == JsonField(b, "p_code") && !kv.second.revoked) {
                kv.second.joined.insert(me);
                return say(200, "{\"id\":" + std::to_string(kv.first) + ",\"title\":\"" + kv.second.title + "\",\"revision\":" +
                                    std::to_string(kv.second.rev) + ",\"expires_at\":\"2099-12-03T10:00:00Z\",\"owner_name\":\"maya\"}");
            }
        return say(200, "null");
    }
    if (path == "/rest/v1/rpc/test_session_revoke") {
        double id = 0;
        okay_json_number(b.c_str(), "p_session", &id);
        auto it = s.sessions.find((long long)id);
        if (it == s.sessions.end() || it->second.owner != me || it->second.revoked) return say(200, "false");
        it->second.revoked = true;
        return say(200, "true");
    }
    if (path == "/rest/v1/test_sessions" && m == "GET") {
        std::string out;
        for (auto it = s.sessions.rbegin(); it != s.sessions.rend(); ++it) {
            const CloudServer::Session& ss = it->second;
            if (ss.owner != me && !ss.joined.count(me)) continue;
            out += (out.empty() ? "" : ",") + std::string("{\"id\":") + std::to_string(ss.id) + ",\"owner\":\"" + ss.owner +
                   "\",\"project_id\":\"" + ss.project + "\",\"revision\":" + std::to_string(ss.rev) + ",\"title\":\"" + ss.title +
                   "\",\"code\":\"" + ss.code + "\",\"access\":\"" + ss.access + "\",\"created_at\":\"2026-12-01T10:00:00Z\"," +
                   "\"expires_at\":\"2099-12-03T10:00:00Z\",\"revoked_at\":" + (ss.revoked ? "\"2026-12-02T10:00:00Z\"" : "null") + "}";
        }
        return say(200, "[" + out + "]");
    }
    if (path == "/rest/v1/test_session_files") {
        auto it = s.sessions.find(std::atoll(Q(u, "session_id").substr(3).c_str()));
        if (it == s.sessions.end() || it->second.revoked || (it->second.owner != me && !it->second.joined.count(me))) return say(200, "[]");
        std::string out;
        for (const auto& f : it->second.files)
            out += (out.empty() ? "" : ",") + fakecloud::SessionFileRow("\"" + f.first + "\"", f.second.sha, (std::uint64_t)f.second.size,
                                                                        it->second.owner + "/" + it->second.project + "/" + f.second.sha);
        return say(200, "[" + out + "]");
    }
    if (path == "/rest/v1/reports" && m == "POST") { s.lastReport = b; return say(201, ""); }
    if (path == "/rest/v1/blocks") {
        if (m == "POST") { s.lastBlock = b; s.blocked.insert(JsonField(b, "blocked")); return say(201, ""); }
        std::string out;
        for (const std::string& id : s.blocked) out += (out.empty() ? "" : ",") + std::string("{\"blocked\":\"") + id + "\",\"blocked_name\":\"maya\"}";
        return say(200, "[" + out + "]");
    }
    if (path == "/rest/v1/profiles") return say(200, std::string("[{\"id\":\"") + me + "\"}]");
    say(404, "{\"message\":\"not in the fake server\"}");
}

okay_account* CloudAccount(const fs::path& data, CloudServer& srv, const char* email) {
    Write(data / "account_server.txt", "https://fake.supabase.test\n");
    Write(data / "account_apikey.txt", "anon-key\n");
    okay_account* a = okay_account_open(data.string().c_str(), (data / "config").string().c_str());
    if (!a) return nullptr;
    okay_account_set_http(a, &CloudAnswer, &srv);
    if (okay_account_sign_in(a, email, "pw-123") != OKAY_OK) { okay_account_close(a); return nullptr; }
    return a;
}

void Progress(void* user, int done, int total, const char* path) {
    auto& seen = *static_cast<std::vector<std::string>*>(user);
    seen.push_back(std::to_string(done) + "/" + std::to_string(total) + " " + (path ? path : ""));
}

void TestCloud(const fs::path& tmp) {
    RUN_SUITE("cloud: back up, sync only changed files to another device, conflicts keep both, share a game and play it (fake server)");
    CloudServer srv;
    // Device A (maya's phone) makes a project from a template.
    const fs::path dataA = tmp / "cloudA", dataB = tmp / "cloudB", dataSam = tmp / "cloudSam";
    std::error_code ec;
    fs::create_directories(dataA, ec);
    okay_launcher* l = okay_launcher_open(dataA.string().c_str());
    CHECK(l != nullptr);
    if (!l) return;
    const std::string proj = Take(okay_launcher_create_project(l, "Moss Run", "3D Scene"));
    okay_launcher_close(l);
    CHECK(!proj.empty());
    const fs::path dirA = fs::u8path(proj);

    // Signed out: refused, nothing sent.
    Write(dataA / "account_server.txt", "https://fake.supabase.test\n");
    Write(dataA / "account_apikey.txt", "anon-key\n");
    okay_account* out = okay_account_open(dataA.string().c_str(), (dataA / "config").string().c_str());
    CHECK(out != nullptr);
    if (out) {
        okay_account_set_http(out, &CloudAnswer, &srv);
        okay_cloud_sync_info si{};
        CHECK(okay_cloud_sync(out, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_ERR_REFUSED && srv.uploads == 0);
        okay_account_close(out);
    }

    okay_account* a = CloudAccount(dataA, srv, "maya@example.com");
    okay_account* b = CloudAccount(dataB, srv, "maya@example.com");
    okay_account* sam = CloudAccount(dataSam, srv, "sam@example.com");
    CHECK(a && b && sam);
    if (!a || !b || !sam) return;

    okay_cloud_status_info st{};
    CHECK(okay_cloud_status(a, proj.c_str(), &st) == OKAY_OK && st.state == OKAY_CLOUD_NOT_BACKED_UP && std::string(st.project_id).empty());
    CHECK(okay_cloud_status(a, (tmp / "no-such").string().c_str(), &st) == OKAY_ERR_NOT_FOUND);

    // Back up now: a cloud project is made, every file goes up once, with progress.
    std::vector<std::string> seen;
    okay_cloud_sync_info si{};
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, &Progress, &seen, &si) == OKAY_OK);
    const int files = si.uploaded;
    CHECK(si.ok == 1 && si.revision == 1 && files >= 2 && srv.commits == 1);
    CHECK(!seen.empty() && seen.back().rfind(std::to_string(files) + "/", 0) == 0);
    CHECK(std::string(okay_account_message(a)).find("backed up") != std::string::npos);
    CHECK(okay_cloud_status(a, proj.c_str(), &st) == OKAY_OK && st.state == OKAY_CLOUD_SYNCED && st.revision == 1 && st.changes == 0);
    const std::string pid = st.project_id;
    CHECK(srv.projects.count(pid) == 1 && srv.projects[pid].name == "Moss Run");
    // Nothing changed: nothing goes up again.
    const int before = srv.uploads;
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK && si.uploaded == 0 && srv.uploads == before);
    CHECK(std::string(okay_account_message(a)) == "Up to date.");

    // A change waits until the next backup; only that file goes up.
    Write(dirA / "Assets" / "notes.txt", "level ideas\n");
    CHECK(okay_cloud_status(a, proj.c_str(), &st) == OKAY_OK && st.state == OKAY_CLOUD_CHANGES && st.changes == 1);
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK && si.uploaded == 1 && srv.uploads == before + 1);

    // The storage used and the limits.
    okay_cloud_usage_info us{};
    CHECK(okay_cloud_usage(a, &us) == OKAY_OK && us.projects == 1 && us.project_limit == 50 && us.bytes > 0);
    CHECK(us.project_bytes == 2048ll * 1024 * 1024 && us.file_bytes == 50ll * 1024 * 1024);

    // Device B (maya's PC): Get from cloud makes a folder with the same files.
    CHECK(okay_cloud_projects_refresh(b) == OKAY_OK && okay_cloud_project_count(b) == 1);
    okay_cloud_project_info cp{};
    CHECK(okay_cloud_project(b, 0, &cp) == OKAY_OK && std::string(cp.id) == pid && std::string(cp.name) == "Moss Run" && cp.revision == 2);
    CHECK(okay_cloud_project(b, 1, &cp) == OKAY_ERR_ARGUMENT);
    const fs::path projectsB = dataB / "Projects";
    const std::string dirBs = Take(okay_cloud_download(b, pid.c_str(), projectsB.string().c_str(), nullptr, nullptr));
    CHECK(!dirBs.empty());
    const fs::path dirB = fs::u8path(dirBs);
    CHECK(dirB.filename() == "Moss Run" && Read(dirB / "Assets" / "notes.txt") == "level ideas\n");
    CHECK(fs::exists(dirB / "ProjectSettings" / "project.okayproj", ec));
    CHECK(okay_cloud_status(b, dirBs.c_str(), &st) == OKAY_OK && st.state == OKAY_CLOUD_SYNCED && std::string(st.project_id) == pid);
    CHECK(okay_cloud_download(b, "not-a-project", projectsB.string().c_str(), nullptr, nullptr) == nullptr);

    // B edits one file; A receives only that file.
    Write(dirB / "Assets" / "notes.txt", "level ideas\nboss at the end\n");
    CHECK(okay_cloud_sync(b, dirBs.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK && si.uploaded == 1);
    const int readsBefore = srv.reads;
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK && si.downloaded == 1 && si.uploaded == 0);
    CHECK(srv.reads == readsBefore + 1 && Read(dirA / "Assets" / "notes.txt") == "level ideas\nboss at the end\n");

    // Both change the same file: both copies are kept, a conflict shows, and the person chooses.
    Write(dirA / "Assets" / "notes.txt", "phone version\n");
    Write(dirB / "Assets" / "notes.txt", "pc version\n");
    CHECK(okay_cloud_sync(b, dirBs.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK);
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK && si.conflicts == 1);
    CHECK(std::string(okay_account_message(a)).find("both copies are kept") != std::string::npos);
    CHECK(okay_cloud_status(a, proj.c_str(), &st) == OKAY_OK && st.state == OKAY_CLOUD_CONFLICT && st.conflicts == 1);
    const std::string copy = Take(okay_cloud_conflicts(a, proj.c_str()));
    CHECK(copy.rfind("Assets/notes.conflict-", 0) == 0 && copy.find('\n') == std::string::npos);
    CHECK(Read(dirA / "Assets" / "notes.txt") == "pc version\n" && Read(dirA / fs::u8path(copy)) == "phone version\n");
    CHECK(okay_cloud_resolve(a, proj.c_str(), copy.c_str(), 7) == OKAY_ERR_ARGUMENT);
    CHECK(okay_cloud_resolve(a, proj.c_str(), "Assets/notes.txt", OKAY_CLOUD_KEEP_MINE) == OKAY_ERR);
    CHECK(okay_cloud_resolve(a, proj.c_str(), copy.c_str(), OKAY_CLOUD_KEEP_MINE) == OKAY_OK);
    CHECK(Read(dirA / "Assets" / "notes.txt") == "phone version\n" && !fs::exists(dirA / fs::u8path(copy), ec));
    bool inTrash = false;
    for (fs::recursive_directory_iterator it(dirA / ".okaysync" / "trash", ec), end; !ec && it != end; it.increment(ec))
        inTrash = inTrash || (it->is_regular_file() && Read(it->path()) == "pc version\n");
    CHECK(inTrash);   // the other version is kept, never deleted
    CHECK(Take(okay_cloud_conflicts(a, proj.c_str())).empty());
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK);
    CHECK(okay_cloud_sync(b, dirBs.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK && Read(dirB / "Assets" / "notes.txt") == "phone version\n");

    // Offline: nothing lost, the change waits in the queue and goes up later.
    Write(dirA / "Assets" / "todo.txt", "add coins\n");
    srv.online = false;
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_ERR && si.offline == 1);
    CHECK(okay_cloud_status(a, proj.c_str(), &st) == OKAY_OK && st.state == OKAY_CLOUD_CHANGES && st.queued == 1);
    srv.online = true;
    CHECK(okay_cloud_sync(a, proj.c_str(), nullptr, nullptr, nullptr, &si) == OKAY_OK && si.uploaded == 1);
    CHECK(okay_cloud_status(a, proj.c_str(), &st) == OKAY_OK && st.state == OKAY_CLOUD_SYNCED && st.queued == 0);

    // A project with a program file in it is not shared (App Store 2.5.2): refused before anything is sent.
    okay_share_info sh{};
    Write(dirA / "Plugins" / "speed.dll", "MZ not really a dll");
    const int sessionsBefore = (int)srv.sessions.size();
    CHECK(okay_share_create(a, proj.c_str(), "Moss Run beta", "friends", 48, &sh) == OKAY_ERR_REFUSED);
    CHECK(std::string(okay_account_message(a)).find("Plugins/speed.dll") != std::string::npos && (int)srv.sessions.size() == sessionsBefore);
    Write(dirA / "Assets" / "tool.bin", std::string("\x7F" "ELF") + std::string(60, '\0'));   // a program by its first bytes
    fs::remove(dirA / "Plugins" / "speed.dll", ec);
    CHECK(okay_share_create(a, proj.c_str(), "Moss Run beta", "friends", 48, &sh) == OKAY_ERR_REFUSED);
    CHECK(std::string(okay_account_message(a)).find("Assets/tool.bin") != std::string::npos);
    fs::remove(dirA / "Assets" / "tool.bin", ec);

    // Share to test: a code and a link; sam joins with the link, downloads the snapshot and plays it in this process.
    CHECK(okay_share_create(a, proj.c_str(), "Moss Run beta", "friends", 0, &sh) == OKAY_ERR);   // hours 1..720
    CHECK(okay_share_create(a, proj.c_str(), "Moss Run beta", "friends", 48, &sh) == OKAY_OK);
    const std::string code = sh.code;
    const long long shareId = sh.id;
    CHECK(code.size() == 8 && std::string(sh.link) == "okay://play?code=" + code && sh.mine == 1 && sh.live == 1);
    CHECK(std::string(okay_account_message(a)).find(code) != std::string::npos);
    CHECK(okay_share_refresh(a) == OKAY_OK && okay_share_count(a) == 1);
    CHECK(okay_share(a, 0, &sh) == OKAY_OK && sh.mine == 1 && std::string(sh.title) == "Moss Run beta");
    CHECK(Take(okay_share_code_of(("okay://play?code=" + code + "&from=messages").c_str())) == code);
    CHECK(Take(okay_share_code_of(" qwer 2347 ")) == "QWER2347" && okay_share_code_of("https://example.com/?code=QWER2347") == nullptr);
    CHECK(okay_share_code_of("ABC") == nullptr && okay_share_code_of(nullptr) == nullptr);
    // A snapshot that holds program files anyway (put there by another client): they are never written on the tester's device.
    {
        CloudServer::Session& live = srv.sessions[shareId];
        const std::string dll = "MZ" + std::string(80, 'x'), elf = std::string("\x7F" "ELF") + std::string(60, '\0');
        for (const auto& f : {std::make_pair(std::string("Plugins/speed.dll"), dll), std::make_pair(std::string("Assets/tool.bin"), elf)}) {
            const std::string sha = okay::account::detail::Sha256Hex(f.second);
            srv.blobs[live.owner + "/" + live.project + "/" + sha] = f.second;
            live.files[f.first] = CloudServer::File{sha, (long long)f.second.size(), false, live.rev};
        }
    }
    CHECK(okay_share_join(sam, "ZZZZ9999", (dataSam / "Shared").string().c_str(), nullptr, nullptr, nullptr) == nullptr);
    CHECK(std::string(okay_account_message(sam)).find("isn't valid") != std::string::npos);
    std::vector<std::string> got;
    okay_share_info joined{};
    const std::string playDir = Take(okay_share_join(sam, ("okay://play?code=" + code).c_str(), (dataSam / "Shared").string().c_str(),
                                                     &Progress, &got, &joined));
    CHECK(!playDir.empty() && !got.empty() && joined.id == shareId && joined.mine == 0);
    CHECK(std::string(joined.owner_name) == "maya" && std::string(joined.owner_id) == kMe);
    CHECK(Read(fs::u8path(playDir) / "Assets" / "todo.txt") == "add coins\n");
    CHECK(!fs::exists(fs::u8path(playDir) / "Plugins" / "speed.dll", ec) && !fs::exists(fs::u8path(playDir) / "Assets" / "tool.bin", ec));
    CHECK(std::string(okay_account_message(sam)).find("2 program files were left out") != std::string::npos);
    CHECK(!fs::exists(fs::u8path(playDir) / ".okaysync", ec));   // a tester's copy is not linked to maya's project
    okay_engine* game = okay_editor_open(playDir.c_str(), nullptr);
    CHECK(game != nullptr);
    if (game) {
        CHECK(Run(game, "scene.hierarchy", "{}").find("\"objects\":[{") != std::string::npos);
        CHECK(Num(Run(game, "play.start", "{}"), "ok") == 1.0);
        CHECK(Num(Run(game, "play.step", "{\"frames\":3}"), "ok") == 1.0);
        CHECK(Num(Run(game, "play.stop", "{}"), "ok") == 1.0);
        okay_engine_destroy(game);
    }
    CHECK(okay_share_refresh(sam) == OKAY_OK && okay_share_count(sam) == 1);
    CHECK(okay_share(sam, 0, &sh) == OKAY_OK && sh.mine == 0 && std::string(sh.owner_id) == kMe);

    // Report and block on a shared game (App Store 1.2): the report names the code; the blocked person's shares leave the list.
    CHECK(okay_share_report(sam, shareId, "harassment", "rude words in the title") == OKAY_OK);
    CHECK(srv.lastReport.find(std::string("\"target_id\":\"") + kMe + "\"") != std::string::npos && srv.lastReport.find(code) != std::string::npos);
    CHECK(okay_share_report(sam, 999, "spam", nullptr) == OKAY_ERR_NOT_FOUND);
    CHECK(okay_share_block(sam, shareId) == OKAY_OK && srv.blocked.count(kMe) == 1 && okay_share_count(sam) == 0);
    CHECK(okay_share_refresh(sam) == OKAY_OK && okay_share_count(sam) == 0);

    // Stop sharing: the tester can no longer download it.
    CHECK(okay_share_stop(sam, shareId) == OKAY_ERR);   // not theirs
    CHECK(okay_share_stop(a, shareId) == OKAY_OK);
    CHECK(okay_share_refresh(a) == OKAY_OK && okay_share(a, 0, &sh) == OKAY_OK && sh.live == 0);
    srv.blocked.clear();
    CHECK(okay_share_join(sam, code.c_str(), (dataSam / "Shared").string().c_str(), nullptr, nullptr, nullptr) == nullptr);

    CHECK(okay_cloud_status(nullptr, proj.c_str(), &st) == OKAY_ERR_ARGUMENT && okay_cloud_sync(a, nullptr, nullptr, nullptr, nullptr, nullptr) == OKAY_ERR_ARGUMENT);
    okay_account_close(a);
    okay_account_close(b);
    okay_account_close(sam);
}

// ---- the app's own updates, against a fake server (okay_updates_set_http) ---------------------------------------------------
// The app versions list (releases/app/versions.json, signed like the launcher's list), an Android package downloaded and checked,
// the iPhone link, the required-update verdict, and the app's content through Live Updates: applied at a safe moment, then a
// newer version that the app does not start with twice is rolled back.
struct AppServer {
    std::string list, listSig, apk;
    std::map<std::string, std::string> content;   // name under game-content/okayspace-app/ -> bytes
    int gets = 0;
};
const char* const kAppServer = "https://app.supabase.test";
const std::string kPublic = std::string(kAppServer) + "/storage/v1/object/public/";

void AppAnswer(void* user, const char* method, const char* url, const char*, const char*, okay_http_reply* reply) {
    AppServer& s = *static_cast<AppServer*>(user);
    ++s.gets;
    const std::string u = url;
    auto say = [&](int status, const std::string& text) { okay_http_reply_set(reply, status, text.data(), text.size()); };
    if (std::string(method) != "GET") return say(405, "");
    if (u == kPublic + "releases/app/versions.json") return say(200, s.list);
    if (u == kPublic + "releases/app/versions.json.sig") return s.listSig.empty() ? say(404, "") : say(200, s.listSig);
    if (u == kPublic + "releases/app/android/40/OkaySpace.apk") return say(200, s.apk);
    const std::string cpre = kPublic + "game-content/okayspace-app/";
    if (u.compare(0, cpre.size(), cpre) == 0) {
        auto it = s.content.find(u.substr(cpre.size()));
        return it == s.content.end() ? say(404, "") : say(200, it->second);
    }
    say(404, "");
}

okayac::ed25519::Seed AppSeed(std::uint8_t tag) {
    okayac::ed25519::Seed seed{};
    for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<std::uint8_t>(tag * 31u + i * 7u + 5u);
    return seed;
}
std::string AppPub(const okayac::ed25519::Seed& seed) {
    const auto p = okayac::ed25519::PublicKeyFromSeed(seed);
    return okayac::ToHex(p.data(), p.size());
}
std::string AppList(const std::string& sha, std::uint64_t size, int minimumBuild, const std::string& url = "") {
    const std::string link = url.empty() ? kPublic + "releases/app/android/40/OkaySpace.apk" : url;
    return "{\"schema\":1,\"app\":{\"android\":{\"version\":\"1.0.0\",\"build\":40,\"date\":\"2026-12-02\",\"notes\":\"A new look\\nFaster start\","
           "\"url\":\"" + link + "\",\"size\":" + std::to_string(size) + ",\"sha256\":\"" + sha + "\",\"minimum\":\"1.0.0\",\"minimumBuild\":" +
           std::to_string(minimumBuild) + "},\"ios-test\":{\"version\":\"1.0.0\",\"build\":41,\"notes\":\"iPhone build\",\"url\":\"" + kPublic +
           "releases/app/ios-test/41/OkaySpace.ipa\",\"size\":5,\"sha256\":\"" + std::string(64, 'a') + "\"}}}";
}
// Publish the folder `dir` as content version `version` of the app into the fake server (signed with `seed`).
void PublishAppContent(AppServer& s, const fs::path& dir, std::uint64_t version, const okayac::ed25519::Seed& seed) {
    std::vector<std::string> problems;
    okaycontent::Manifest m;
    m.game = "okayspace-app";
    m.version = version;
    m.entries = okaycontent::ScanFolder(dir.u8string(), {}, problems);
    const std::string text = okaycontent::Serialize(m);
    s.content.clear();
    for (const okaycontent::Entry& e : m.entries) s.content[e.path] = Read(dir / e.path);
    s.content[okaycontent::kManifestName] = text;
    s.content[okaycontent::kSigName] = okaycontent::MakeSignatureFile(text, seed);
}
okay_updates* OpenApp(const fs::path& data, const char* platform, int build, AppServer& srv, const std::string& keys) {
    okay_updates* u = okay_updates_open(data.string().c_str(), platform, "1.0.0", build);
    if (u) {
        okay_updates_set_server(u, kAppServer, keys.c_str());
        okay_updates_set_http(u, &AppAnswer, &srv);
    }
    return u;
}

void TestAppUpdates(const fs::path& tmp) {
    RUN_SUITE("app updates: the versions list, a checked download, the iPhone link, required, content applied and rolled back (fake server)");
    const okayac::ed25519::Seed seed = AppSeed(3), other = AppSeed(9);
    const std::string keys = AppPub(seed);
    AppServer srv;
    srv.apk = "PK\x03\x04 the new OkaySpace app";
    const std::string sha = okaycontent::Sha256Hex(srv.apk);
    srv.list = AppList(sha, srv.apk.size(), 30);
    srv.listSig = okayupdate::MakeSignatureFile(srv.list, seed);
    okay::mobile::DesktopServices& desk = okay::mobile::Desktop();
    desk.ResetLogs();

    // a newer build is listed: found, with its notes, size and checksum
    const fs::path data = tmp / "app";
    okay_updates* u = OpenApp(data, "android", 35, srv, keys);
    CHECK(u != nullptr);
    okay_app_update_info info{};
    CHECK(okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_NONE);
    CHECK(okay_updates_check(u, 1) == OKAY_OK);
    CHECK(okay_updates_info(u, &info) == OKAY_OK);
    CHECK(info.state == OKAY_UPDATE_AVAILABLE && info.listed == 1 && info.build == 40 && info.can_install == 1);
    CHECK(std::string(info.notes) == "A new look\nFaster start" && std::string(info.sha256) == sha && info.size == (int64_t)srv.apk.size());
    CHECK(okay_updates_install(u) == OKAY_ERR_REFUSED);   // nothing downloaded yet: nothing to install

    // the downloaded file does not match the list's SHA-256: thrown away, nothing installed
    const std::string good = srv.apk;
    srv.apk = "PK\x03\x04 the new OkaySpace app!";   // one byte more
    CHECK(okay_updates_download(u, 1) == OKAY_OK);
    CHECK(okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_FAILED);
    CHECK(std::strstr(info.message, "not the published one") != nullptr);
    srv.apk = std::string("PK\x03\x04 the new OkaySpace app").replace(5, 3, "OLD");   // same size, other bytes
    CHECK(okay_updates_download(u, 1) == OKAY_OK);
    CHECK(okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_FAILED);
    std::error_code ec;
    CHECK(fs::is_empty(data / "app-updates", ec));         // no .part and no .apk left behind
    CHECK(desk.installedPackages.empty());
    // the right bytes: checked, then handed to the installer (a desktop that says yes, as a phone would)
    srv.apk = good;
    CHECK(okay_updates_download(u, 1) == OKAY_OK);
    CHECK(okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_READY);
    CHECK(fs::is_regular_file(fs::u8path(info.file), ec) && Read(fs::u8path(info.file)) == good);
    desk.canInstallPackages = true;
    CHECK(okay_updates_install(u) == OKAY_OK);
    CHECK(desk.installedPackages.size() == 1 && desk.installedPackages[0] == std::string(info.file));
    desk.canInstallPackages = false;
    CHECK(okay_updates_install(u) == OKAY_ERR_REFUSED);   // the installer did not open: said in words
    CHECK(std::strstr(okay_last_error(), "Install unknown apps") != nullptr);
    // the file changed after it was checked: refused at install time
    Write(fs::u8path(info.file), "tampered");
    desk.canInstallPackages = true;
    CHECK(okay_updates_install(u) == OKAY_ERR_REFUSED);
    CHECK(desk.installedPackages.size() == 2);   // the two hand-overs above (one the installer refused); not this one
    desk.canInstallPackages = false;
    okay_updates_close(u);

    // the same build: up to date; an older one than the oldest supported: required
    u = OpenApp(data, "android", 40, srv, keys);
    CHECK(okay_updates_check(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_UP_TO_DATE);
    okay_updates_close(u);
    u = OpenApp(data, "android", 20, srv, keys);
    CHECK(okay_updates_check(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_REQUIRED);
    CHECK(std::strstr(info.message, "no longer supported") != nullptr);
    okay_updates_close(u);

    // a list signed by another key, or not signed, is refused; a link off our server is never downloaded
    srv.listSig = okayupdate::MakeSignatureFile(srv.list, other);
    u = OpenApp(data, "android", 35, srv, keys);
    CHECK(okay_updates_check(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_FAILED);
    CHECK(std::strstr(info.message, "not signed by our update key") != nullptr && info.listed == 0);
    okay_updates_close(u);
    srv.listSig.clear();
    u = OpenApp(data, "android", 35, srv, keys);
    CHECK(okay_updates_check(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_FAILED);
    okay_updates_close(u);
    srv.list = AppList(sha, good.size(), 0, "https://elsewhere.example/OkaySpace.apk");
    srv.listSig = okayupdate::MakeSignatureFile(srv.list, seed);
    u = OpenApp(data, "android", 35, srv, keys);
    CHECK(okay_updates_check(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_AVAILABLE);
    CHECK(okay_updates_download(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_FAILED);
    CHECK(std::strstr(info.message, "not on our own update server") != nullptr);
    okay_updates_close(u);
    srv.list = AppList(sha, good.size(), 30);
    srv.listSig = okayupdate::MakeSignatureFile(srv.list, seed);

    // the iPhone: no download by the app (Apple's rules); the link opens in Safari
    u = OpenApp(data, "ios-test", 35, srv, keys);
    CHECK(okay_updates_check(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_AVAILABLE);
    CHECK(info.can_install == 0 && info.build == 41);
    CHECK(okay_updates_download(u, 1) == OKAY_ERR_REFUSED);
    desk.canOpenUrl = true;
    CHECK(okay_updates_install(u) == OKAY_OK);
    CHECK(!desk.openedUrls.empty() && desk.openedUrls.back() == kPublic + "releases/app/ios-test/41/OkaySpace.ipa");
    CHECK(okay_updates_info(u, &info) == OKAY_OK && std::strstr(info.message, "Sideloadly") != nullptr);
    desk.canOpenUrl = false;
    okay_updates_close(u);
    // the browser version updates by itself: off, and nothing is asked
    const int before = srv.gets;
    u = OpenApp(data, "web", 1, srv, keys);
    CHECK(okay_updates_check(u, 1) == OKAY_OK && okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_OFF);
    CHECK(okay_updates_content_start(u) == OKAY_OK && okay_updates_content_check(u, 1) == OKAY_ERR_REFUSED);
    CHECK(srv.gets == before);
    okay_updates_close(u);
    // a background check (no wait): poll takes the answer
    u = OpenApp(data, "android", 35, srv, keys);
    CHECK(okay_updates_check(u, 0) == OKAY_OK);
    int polls = 0;
    while (okay_updates_poll(u) == 0 && polls < 500) { okay::platform::DelayMs(2); ++polls; }
    CHECK(okay_updates_info(u, &info) == OKAY_OK && info.state == OKAY_UPDATE_AVAILABLE);
    okay_updates_close(u);

    // ---- the app's content: version 1 applied at a safe moment, with its text file and its live config ----
    const fs::path pub = tmp / "app-content-src";
    Write(pub / "home" / "whats-new.txt", "Forums are here\n");
    Write(pub / "live" / "app.okaylive", "okay-live 1\nset\tapp.message\tServers restart at 10:00\t-\t-\nset\tapp.feature.forums\ton\t-\t-\n");
    PublishAppContent(srv, pub, 1, seed);
    const fs::path cdata = tmp / "app-c";
    u = OpenApp(cdata, "android", 40, srv, keys);
    CHECK(okay_updates_content_start(u) == OKAY_OK);
    okay_content_info ci{};
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.version == 0);
    CHECK(okay_updates_content_check(u, 1) == OKAY_OK);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.pending == 1 && ci.version == 0);   // downloaded and checked, not shown yet
    CHECK(okay_updates_content_apply(u) == 1);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.version == 1 && ci.pending == 0 && ci.rolled_back == 0);
    const std::string news = Take(okay_updates_content_file(u, "home/whats-new.txt"));
    CHECK(!news.empty() && Read(fs::u8path(news)) == "Forums are here\n");
    CHECK(okay_updates_content_file(u, "home/none.txt") == nullptr);
    CHECK(Take(okay_updates_config(u, "app.message")) == "Servers restart at 10:00");
    CHECK(Take(okay_updates_config(u, "app.feature.forums")) == "on");
    CHECK(okay_updates_config(u, "app.nothing") == nullptr);
    CHECK(okay_updates_content_mark_good(u) == 1);
    // version 2 has a damaged live config: refused before it is ever shown
    Write(pub / "live" / "app.okaylive", "okay-live 1\nthis is not a line\n");
    PublishAppContent(srv, pub, 2, seed);
    CHECK(okay_updates_content_check(u, 1) == OKAY_OK);
    CHECK(okay_updates_content_apply(u) == 0);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.version == 1);
    // version 3 is good; it waits for the next start
    Write(pub / "live" / "app.okaylive", "okay-live 1\nset\tapp.message\tVersion three\t-\t-\n");
    PublishAppContent(srv, pub, 3, seed);
    CHECK(okay_updates_content_check(u, 1) == OKAY_OK);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.pending == 3 && ci.version == 1);
    okay_updates_close(u);
    // start 1: version 3 is shown (start-up is a safe moment); the app "crashes" before it is marked good
    u = OpenApp(cdata, "android", 40, srv, keys);
    CHECK(okay_updates_content_start(u) == OKAY_OK);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.version == 3 && ci.rolled_back == 0);
    CHECK(Take(okay_updates_config(u, "app.message")) == "Version three");
    okay_updates_close(u);
    // start 2: still version 3, and it fails again
    u = OpenApp(cdata, "android", 40, srv, keys);
    CHECK(okay_updates_content_start(u) == OKAY_OK && okay_updates_content_info(u, &ci) == OKAY_OK && ci.version == 3);
    okay_updates_close(u);
    // start 3: it did not start twice, so it is rolled back to version 1 and never downloaded again
    u = OpenApp(cdata, "android", 40, srv, keys);
    CHECK(okay_updates_content_start(u) == OKAY_OK);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.version == 1 && ci.rolled_back == 1);
    CHECK(Take(okay_updates_config(u, "app.message")) == "Servers restart at 10:00");
    CHECK(okay_updates_content_check(u, 1) == OKAY_OK);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.pending == 0 && ci.version == 1);
    okay_updates_close(u);
    // content signed by another key is never shown
    PublishAppContent(srv, pub, 4, other);
    u = OpenApp(cdata, "android", 40, srv, keys);
    CHECK(okay_updates_content_start(u) == OKAY_OK && okay_updates_content_check(u, 1) == OKAY_OK);
    CHECK(okay_updates_content_info(u, &ci) == OKAY_OK && ci.pending == 0 && ci.version == 1);
    okay_updates_close(u);
    okay_updates_close(nullptr);
    CHECK(okay_updates_open(cdata.string().c_str(), "", "1", 1) == nullptr);
    desk.ResetLogs();
}

}  // namespace

// ---- a server that fails: every refresh says so, in words, and keeps the data it read before ----------------------------------

/// A fake server that answers like `fn` while `mode` is 0, and otherwise fails every request except the sign-in:
/// 1 = 503, 2 = 200 with an answer that is not JSON, 3 = 401 (asks to sign in again), 4 = no answer (no connection).
struct Flaky {
    okay_http_fn fn;
    void* user;
    int mode = 0;
};
void FlakyAnswer(void* user, const char* method, const char* url, const char* headers, const char* body, okay_http_reply* reply) {
    Flaky& f = *static_cast<Flaky*>(user);
    const std::string u = url;
    if (f.mode == 0 || u.find("/auth/v1/") != std::string::npos) return f.fn(f.user, method, url, headers, body, reply);
    if (f.mode == 1) { const std::string t = "{\"message\":\"upstream unavailable\"}"; return okay_http_reply_set(reply, 503, t.data(), t.size()); }
    if (f.mode == 2) { const std::string t = "<html>Bad gateway</html>"; return okay_http_reply_set(reply, 200, t.data(), t.size()); }
    if (f.mode == 3) { const std::string t = "{\"message\":\"JWT expired\"}"; return okay_http_reply_set(reply, 401, t.data(), t.size()); }
    // mode 4: no answer
}

/// One refresh call and its count of rows.
struct ReadCase {
    const char* name;
    std::function<int(okay_account*)> refresh;
    std::function<int(okay_account*)> count;
};

void RunReadCases(okay_account* a, Flaky& f, const std::vector<ReadCase>& cases) {
    for (const ReadCase& c : cases) {
        f.mode = 0;
        CHECK(c.refresh(a) == OKAY_OK);
        const int rows = c.count(a);
        for (int mode = 1; mode <= 4; ++mode) {
            f.mode = mode;
            const int r = c.refresh(a);
            if (r == OKAY_OK) std::cout << "  " << c.name << " said success with mode " << mode << "\n";
            CHECK(r != OKAY_OK);
            CHECK(c.count(a) == rows);   // the last good data stays
            const std::string words = okay_account_message(a);
            if (words.empty()) std::cout << "  " << c.name << " gave no words with mode " << mode << "\n";
            CHECK(!words.empty());
            CHECK(words.find("HTTP") == std::string::npos && words.find("503") == std::string::npos);   // plain words only
        }
        f.mode = 0;
        CHECK(c.refresh(a) == OKAY_OK && c.count(a) == rows);   // and it recovers
    }
}

void TestReadFailures(const fs::path& tmp) {
    RUN_SUITE("account: a server that fails (503, garbage, 401, no connection) is an error with words, and the last good data stays");
    {   // friends, invites, messages, group people (the social fake)
        SocialServer srv;
        Flaky f{&SocialAnswer, &srv};
        okay_account* a = OpenFakeAccount(tmp / "fail_social", tmp / "fail_social" / "config");
        CHECK(a != nullptr);
        if (a) {
            CHECK(okay_account_set_http(a, &FlakyAnswer, &f) == OKAY_OK);
            CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);
            RunReadCases(a, f, {
                {"friends", [](okay_account* x) { return okay_account_friends_refresh(x); }, [](okay_account* x) { return okay_account_friend_count(x); }},
                {"invites", [](okay_account* x) { return okay_account_invites_refresh(x); }, [](okay_account* x) { return okay_account_invite_count(x); }},
                {"chats", [](okay_account* x) { return okay_account_chats_refresh(x); }, [](okay_account* x) { return okay_account_chat_count(x); }},
                {"a conversation", [](okay_account* x) { return okay_account_chat_open(x, (std::string("d:") + kSam).c_str()); },
                 [](okay_account* x) { return okay_account_chat_message_count(x); }},
                {"group people", [](okay_account* x) { return okay_account_group_members_refresh(x, "g:9"); },
                 [](okay_account* x) { return okay_account_group_member_count(x); }},
            });
            CHECK(okay_account_chats_refresh(a) == OKAY_OK && okay_account_chat_count(a) == 3);
            okay_account_close(a);
        }
    }
    {   // forums, posts, servers (the forum fake)
        ForumServer srv;
        srv.servers = "[{\"id\":\"s1\",\"name\":\"Arena\",\"room\":\"\",\"host_addr\":\"127.0.0.1\",\"port\":1,\"players\":1,\"max_players\":8,"
                      "\"region\":\"EU\",\"game\":\"Star Arena\",\"map\":\"Docks\",\"has_password\":false,\"dedicated\":false,\"host_id\":\"" + std::string(kSam) + "\"}]";
        Flaky f{&ForumAnswer, &srv};
        okay_account* a = OpenSignedIn(tmp, "fail_forums", &FlakyAnswer, &f);
        CHECK(a != nullptr);
        if (a) {
            RunReadCases(a, f, {
                {"forums", [](okay_account* x) { return okay_account_forums_refresh(x); }, [](okay_account* x) { return okay_account_forum_section_count(x); }},
                {"forum posts", [](okay_account* x) { return okay_account_forum_posts_refresh(x, 3); }, [](okay_account* x) { return okay_account_forum_post_count(x); }},
                {"servers", [](okay_account* x) { return okay_account_servers_refresh(x, nullptr); }, [](okay_account* x) { return okay_account_server_count(x); }},
            });
            CHECK(okay_account_forums_refresh(a) == OKAY_OK && okay_account_forum_section_count(a) == 3);
            okay_account_close(a);
        }
    }
    {   // the Marketplace and its reviews
        MarketServer srv;
        Flaky f{&MarketAnswer, &srv};
        okay_account* a = OpenFakeAccount(tmp / "fail_market", tmp / "fail_market" / "config");
        CHECK(a != nullptr);
        if (a) {
            CHECK(okay_account_set_http(a, &FlakyAnswer, &f) == OKAY_OK);
            CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);
            RunReadCases(a, f, {
                {"marketplace", [](okay_account* x) { return okay_account_market_refresh(x); },
                 [](okay_account* x) { return okay_account_market_query(x, 0, -1, 0.0f, nullptr, 0); }},
                {"reviews", [](okay_account* x) { return okay_account_market_reviews_refresh(x, 1); }, [](okay_account* x) { return okay_account_market_review_count(x); }},
            });
            okay_account_close(a);
        }
    }
    {   // cloud projects and shared games
        CloudServer srv;
        Flaky f{&CloudAnswer, &srv};
        okay_account* a = OpenFakeAccount(tmp / "fail_cloud", tmp / "fail_cloud" / "config");
        CHECK(a != nullptr);
        if (a) {
            CHECK(okay_account_set_http(a, &FlakyAnswer, &f) == OKAY_OK);
            CHECK(okay_account_sign_in(a, "maya@example.com", "pw-123") == OKAY_OK);
            RunReadCases(a, f, {
                {"cloud projects", [](okay_account* x) { return okay_cloud_projects_refresh(x); }, [](okay_account* x) { return okay_cloud_project_count(x); }},
                {"shared games", [](okay_account* x) { return okay_share_refresh(x); }, [](okay_account* x) { return okay_share_count(x); }},
            });
            okay_account_close(a);
        }
    }
}

int main() {
    const fs::path tmp = fs::temp_directory_path() / ("okay_capi_test_" + std::to_string((long long)std::time(nullptr)));
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);
    TestCHeader();
    TestTouch();
    TestDrawing(tmp);
    TestInputKinds();
    TestBackPressed();
    TestPhoneCalls();
    TestJson();
    TestEngine(tmp);
    TestEditor(tmp);
    TestSceneView(tmp);
    TestLogic(tmp);
    TestSceneViewEasy(tmp);
    TestEditor2D(tmp);
    TestCreateProject(tmp);
    TestLauncher(tmp);
    TestAccount(tmp);
    TestSocial(tmp);
    TestForums(tmp);
    TestServers(tmp);
    TestCloud(tmp);
    TestChatMore(tmp);
    TestProfileSettings(tmp);
    TestMarketplace(tmp);
    TestAppUpdates(tmp);
    TestReadFailures(tmp);
    fs::remove_all(tmp, ec);
    TEST_MAIN_RESULT();
}
