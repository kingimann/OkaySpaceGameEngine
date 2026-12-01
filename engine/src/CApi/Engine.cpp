// Engine C interface, the engine part (okay/CApi/okay.h): a scene that runs in a window or headless, its objects and
// transforms, input, the frame loop, a picture of it, and Automation commands on it. Each call goes to the engine's own
// code: SceneSerializer::LoadFromFile and EnsureSceneCamera (as the player starts a game), GameLoop (the player's frame
// driver), okay::Input with the platform key feed the player and the editor's Play share (okay/Input/PlatformKeys.hpp),
// okay::testing::RenderSceneToImage (the software renderer from the scene's camera) and Window::PresentPixels, and
// automation::Commands().Run. Our own code, written from the C standard's rules for a C interface and the engine headers.
#include "CApiInternal.hpp"

#include "okay/Automation/Automation.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/GameLoop.hpp"
#include "okay/Core/ImageWrite.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Graphics/Image.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/PlatformKeys.hpp"
#include "okay/Platform/Platform.hpp"
#include "okay/Scene/EnsureCamera.hpp"
#include "okay/Scene/GameObject.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Testing/Regression.hpp"

#include <memory>
#include <sstream>
#include <vector>

using okay::capi::Fail;
using okay::capi::Guard;

namespace {

/// The Automation host of a C caller: the engine's scene, no editor (round 2's editor library hands its own EditorHost).
struct CApiHost final : okay::automation::Host {
    okay::Scene* sceneRef = nullptr;
    okay::Scene* scene() override { return sceneRef; }
    std::string kind() const override { return "capi"; }
};

}  // namespace

struct okay_engine {
    bool headless = true;
    std::string title;
    int width = 960, height = 600;
    okay::platform::Backend* backend = nullptr;
    std::unique_ptr<okay::platform::Window> window;
    std::unique_ptr<okay::Scene> scene;
    okay::GameLoop loop;
    std::uint64_t lastCounter = 0;
    std::vector<char> fedKeys;   // okay_input_set_keys (headless)
    bool quit = false;
    CApiHost host;
    okay::Image frame;           // the picture shown in the window
};

namespace {

okay::GameObject* ObjectOf(okay_engine* e, okay_object id) {
    if (!e || !e->scene || id == 0) return nullptr;
    okay::GameObject* go = okay::GameObject::FromInstanceId(id);
    if (!go || !go->transform) return nullptr;
    return go;
}

/// A new scene, started, with the loop's session begun (the player's order: load, camera, BeginSession, Start).
void StartScene(okay_engine* e) {
    bool made = false;
    okay::EnsureSceneCamera(*e->scene, okay::SceneLooks2D(*e->scene), &made);
    e->host.sceneRef = e->scene.get();
    e->loop.OnUpdate = [e](float dt) { if (e->scene) e->scene->Update(dt); };
    e->loop.BeginSession();
    e->scene->Start();
    e->lastCounter = 0;
    e->quit = false;
}

int Vec3Out(okay_engine* e, okay_object obj, float out[3], int which) {
    return Guard([&] {
        okay::GameObject* go = ObjectOf(e, obj);
        if (!go || !out) return Fail(go ? OKAY_ERR_ARGUMENT : OKAY_ERR_NOT_FOUND, "no such object");
        const okay::Vec3 v = which == 0 ? go->transform->Position() : which == 1 ? go->transform->EulerAngles() : go->transform->localScale;
        out[0] = v.x; out[1] = v.y; out[2] = v.z;
        return (int)OKAY_OK;
    });
}
int Vec3In(okay_engine* e, okay_object obj, const float in[3], int which) {
    return Guard([&] {
        okay::GameObject* go = ObjectOf(e, obj);
        if (!go || !in) return Fail(go ? OKAY_ERR_ARGUMENT : OKAY_ERR_NOT_FOUND, "no such object");
        const okay::Vec3 v{in[0], in[1], in[2]};
        if (which == 0) go->transform->SetPosition(v);
        else if (which == 1) go->transform->SetEulerAngles(v);
        else go->transform->localScale = v;
        return (int)OKAY_OK;
    });
}

/// The key a name means, or 0 (with the last error) for a name okay::Input does not know.
char KeyOf(const char* name) {
    if (!name || !okay::Input::IsKnownKeyName(name)) { Fail(OKAY_ERR_ARGUMENT, std::string("unknown key name: ") + (name ? name : "(null)")); return 0; }
    return okay::Input::KeyFromName(name);
}

/// The window's events and the real keyboard and mouse into okay::Input (the player's feed, okay/Input/PlatformKeys.hpp).
void PumpWindow(okay_engine* e) {
    okay::platform::Event ev;
    while (e->backend->PollEvent(ev)) {
        if (ev.type == okay::platform::EventType::Quit || ev.type == okay::platform::EventType::WindowClose) e->quit = true;
        if (ev.type == okay::platform::EventType::KeyDown && !ev.repeat) {
            std::vector<char> tapped;
            okay::TapCharsForKey(ev.key, [&](char c) { return okay::KeyForLetter(*e->backend, c); }, tapped);
            for (char c : tapped) okay::Input::FeedKeyTap(c);
        }
        if (ev.type == okay::platform::EventType::MouseButtonDown) okay::Input::FeedMouseTap(okay::InputMouseButton(ev.button));
    }
    std::vector<char> down;
    okay::AppendHeldMainKeys(*e->backend, down);
    okay::AppendExtendedKeys(*e->backend, down);
    okay::Input::FeedKeys(down);
    int mx = 0, my = 0;
    const std::uint32_t mb = e->backend->MouseState(&mx, &my);
    okay::Input::FeedMouse(okay::Vec2{(float)mx, (float)my}, okay::InputMouseMask(mb));
}

}  // namespace

extern "C" {

okay_engine* okay_engine_create(const okay_engine_desc* desc) {
    return okay::capi::GuardPtr<okay_engine>([&]() -> okay_engine* {
        std::unique_ptr<okay_engine> e(new okay_engine());
        if (desc) {
            e->headless = desc->headless != 0;
            if (desc->title) e->title = desc->title;
            if (desc->width > 0 && desc->height > 0) { e->width = desc->width; e->height = desc->height; }
        }
        if (e->title.empty()) e->title = "OkaySpace";
        okay::GameLoop::Options opt;
        opt.maxDelta = 0.1f;   // as the player: a stall is not a giant step
        e->loop = okay::GameLoop(opt);
        if (!e->headless) {
            e->backend = okay::platform::Default();
            if (!e->backend || !e->backend->Init(okay::platform::InitFlags())) {
                Fail(OKAY_ERR, "no window system: " + (e->backend ? e->backend->LastError() : std::string("no platform backend")));
                return nullptr;
            }
            okay::platform::WindowDesc wd;
            wd.title = e->title;
            wd.width = e->width;
            wd.height = e->height;
            e->window = e->backend->MakeWindow(wd);
            if (!e->window) { Fail(OKAY_ERR, "could not make the window: " + e->backend->LastError()); e->backend->Shutdown(); return nullptr; }
        }
        e->scene.reset(new okay::Scene("Scene"));
        StartScene(e.get());
        return e.release();
    });
}

void okay_engine_destroy(okay_engine* e) {
    if (!e) return;
    try {
        e->scene.reset();
        e->window.reset();
        if (e->backend) e->backend->Shutdown();
    } catch (...) {}
    delete e;
}

int okay_engine_load_scene(okay_engine* e, const char* path) {
    return Guard([&] {
        if (!e || !path) return Fail(OKAY_ERR_ARGUMENT, "null engine or path");
        std::unique_ptr<okay::Scene> s(new okay::Scene("Scene"));
        std::string err;
        const bool ok = okay::SceneSerializer::LoadFromFile(*s, path, &err);
        e->host.sceneRef = nullptr;
        e->scene = std::move(s);
        if (!ok) e->scene.reset(new okay::Scene("Scene"));
        StartScene(e);
        return ok ? (int)OKAY_OK : Fail(OKAY_ERR, std::string("could not load ") + path + ": " + err);
    });
}

int okay_engine_empty_scene(okay_engine* e, const char* name) {
    return Guard([&] {
        if (!e) return Fail(OKAY_ERR_ARGUMENT, "null engine");
        e->host.sceneRef = nullptr;
        e->scene.reset(new okay::Scene(name && *name ? name : "Scene"));
        StartScene(e);
        return (int)OKAY_OK;
    });
}

int okay_object_count(okay_engine* e) {
    if (!e || !e->scene) return 0;
    return (int)e->scene->Objects().size();
}

okay_object okay_object_find(okay_engine* e, const char* name) {
    try {
        if (!e || !e->scene || !name) { Fail(OKAY_ERR_ARGUMENT, "null engine or name"); return 0; }
        okay::GameObject* go = e->scene->Find(name);
        if (!go) { Fail(OKAY_ERR_NOT_FOUND, std::string("no object called ") + name); return 0; }
        return go->InstanceId();
    } catch (...) { Fail(OKAY_ERR, "internal error"); return 0; }
}

okay_object okay_object_create(okay_engine* e, const char* name) {
    try {
        if (!e || !e->scene) { Fail(OKAY_ERR_ARGUMENT, "null engine"); return 0; }
        okay::GameObject* go = e->scene->CreateGameObject(name && *name ? name : "GameObject");
        return go ? go->InstanceId() : 0;
    } catch (...) { Fail(OKAY_ERR, "internal error"); return 0; }
}

int okay_object_destroy(okay_engine* e, okay_object obj) {
    return Guard([&] {
        okay::GameObject* go = ObjectOf(e, obj);
        if (!go) return Fail(OKAY_ERR_NOT_FOUND, "no such object");
        e->scene->Destroy(go);   // at the end of the frame, as a game's Destroy
        return (int)OKAY_OK;
    });
}

int okay_object_name(okay_engine* e, okay_object obj, char* buf, size_t cap) {
    okay::GameObject* go = ObjectOf(e, obj);
    if (!go) { Fail(OKAY_ERR_NOT_FOUND, "no such object"); return -1; }
    return okay::capi::CopyOut(go->name, buf, cap);
}

int okay_object_get_position(okay_engine* e, okay_object o, float out[3]) { return Vec3Out(e, o, out, 0); }
int okay_object_set_position(okay_engine* e, okay_object o, const float v[3]) { return Vec3In(e, o, v, 0); }
int okay_object_get_rotation(okay_engine* e, okay_object o, float out[3]) { return Vec3Out(e, o, out, 1); }
int okay_object_set_rotation(okay_engine* e, okay_object o, const float v[3]) { return Vec3In(e, o, v, 1); }
int okay_object_get_scale(okay_engine* e, okay_object o, float out[3]) { return Vec3Out(e, o, out, 2); }
int okay_object_set_scale(okay_engine* e, okay_object o, const float v[3]) { return Vec3In(e, o, v, 2); }

int okay_key_held(okay_engine* e, const char* key) { const char k = KeyOf(key); return e && k && okay::Input::GetKey(k) ? 1 : 0; }
int okay_key_pressed(okay_engine* e, const char* key) { const char k = KeyOf(key); return e && k && okay::Input::GetKeyDown(k) ? 1 : 0; }
int okay_key_released(okay_engine* e, const char* key) { const char k = KeyOf(key); return e && k && okay::Input::GetKeyUp(k) ? 1 : 0; }

int okay_mouse_position(okay_engine* e, float* x, float* y) {
    if (!e) return Fail(OKAY_ERR_ARGUMENT, "null engine");
    const okay::Vec2 p = okay::Input::MousePosition();
    if (x) *x = p.x;
    if (y) *y = p.y;
    return OKAY_OK;
}
int okay_mouse_button(okay_engine* e, int button) { return e && okay::Input::GetMouseButton(button) ? 1 : 0; }

int okay_input_set_keys(okay_engine* e, const char* keys) {
    return Guard([&] {
        if (!e) return Fail(OKAY_ERR_ARGUMENT, "null engine");
        std::vector<char> down;
        std::istringstream in(keys ? keys : "");
        std::string word;
        while (in >> word) {
            const char k = KeyOf(word.c_str());
            if (!k) return (int)OKAY_ERR_ARGUMENT;
            down.push_back(k);
        }
        e->fedKeys = down;
        return (int)OKAY_OK;
    });
}

int okay_engine_step(okay_engine* e, float dt) {
    const int r = Guard([&] {
        if (!e || !e->scene) return Fail(OKAY_ERR_ARGUMENT, "null engine");
        if (e->quit) return 0;
        if (e->window) PumpWindow(e);
        else okay::Input::FeedKeys(e->fedKeys);
        double real = dt;
        if (!(dt > 0.0f)) {   // measured: the time since the last step (the first step is one 60th of a second)
            const std::uint64_t now = okay::platform::PerfCounter();
            const double freq = (double)okay::platform::PerfFrequency();
            real = e->lastCounter && freq > 0 ? (double)(now - e->lastCounter) / freq : 1.0 / 60.0;
            e->lastCounter = now;
        }
        if (!e->loop.BeginFrame(real)) e->quit = true;
        if (e->window && !e->quit) {
            int w = e->width, h = e->height;
            e->window->GetSize(w, h);
            okay::testing::SceneRenderOptions opt;
            opt.width = w > 0 ? w : e->width;
            opt.height = h > 0 ? h : e->height;
            std::string err;
            if (okay::testing::RenderSceneToImage(*e->scene, e->frame, opt, &err))
                e->window->PresentPixels(e->frame.Data(), e->frame.Width(), e->frame.Height());
        }
        return e->quit ? 0 : 1;
    });
    return r <= 1 ? r : -r;
}

int okay_engine_run(okay_engine* e, okay_frame_fn frame, void* user, int max_frames) {
    if (!e) { Fail(OKAY_ERR_ARGUMENT, "null engine"); return -1; }
    int frames = 0;
    float last = 1.0f / 60.0f;
    while (max_frames <= 0 || frames < max_frames) {
        if (frame && !frame(e, last, user)) break;   // a C caller's function: it must not throw
        const int r = okay_engine_step(e, e->window ? 0.0f : 1.0f / 60.0f);
        if (r < 0) return -1;
        ++frames;
        if (r == 0) break;
        last = okay::Time::DeltaTime();
    }
    return frames;
}

void okay_engine_quit(okay_engine* e) { if (e) e->quit = true; }

int okay_engine_capture_png(okay_engine* e, const char* path, int width, int height) {
    return Guard([&] {
        if (!e || !e->scene || !path) return Fail(OKAY_ERR_ARGUMENT, "null engine or path");
        okay::testing::SceneRenderOptions opt;
        opt.width = width > 0 ? width : e->width;
        opt.height = height > 0 ? height : e->height;
        okay::Image img;
        std::string err;
        if (!okay::testing::RenderSceneToImage(*e->scene, img, opt, &err)) return Fail(OKAY_ERR, err);
        if (!okay::ImageWrite::WritePNG(path, img.Width(), img.Height(), 4, img.Data())) return Fail(OKAY_ERR, std::string("could not write ") + path);
        return (int)OKAY_OK;
    });
}

char* okay_automation_run(okay_engine* e, const char* command, const char* args_json) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        if (!e || !command) { Fail(OKAY_ERR_ARGUMENT, "null engine or command"); return nullptr; }
        okay::json::Value params;
        if (args_json && *args_json) {
            std::string why;
            if (!okay::json::Parse(args_json, params, &why)) { Fail(OKAY_ERR_ARGUMENT, "the arguments are not JSON: " + why); return nullptr; }
        }
        const okay::automation::Result r = okay::automation::Commands().Run(e->host, command, params);
        return okay::capi::Dup(okay::json::Write(r.ToJson()));
    });
}

char* okay_automation_list(const char* prefix) {
    return okay::capi::GuardPtr<char>([&]() -> char* {
        okay::json::Value a = okay::json::Value::Arr();
        for (const okay::automation::Command* c : okay::automation::Commands().List(prefix ? prefix : ""))
            a.Push(okay::json::Value::Str(c->name));
        return okay::capi::Dup(okay::json::Write(a));
    });
}

}  // extern "C"
