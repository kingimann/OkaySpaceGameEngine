#pragma once
// The OkayEngine script API from Lua and from JavaScript (docs/scripting/okay_api.md): the same game scripts written in
// both languages, run on real objects for real frames, and the engine state they changed checked afterwards. Used by
// test_lua_script.cpp (language "lua") and test_js_script.cpp (language "javascript"); each case has the script in both
// languages so the two bindings are held to the same behaviour.
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Components/AnimStateMachine.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/Inventory.hpp"
#include "okay/Components/TextRenderer.hpp"
#include "okay/Physics/Rigidbody3D.hpp"
#include "okay/Scripting/OkayApi.hpp"
#include "okay/Scripting/ScriptVM.hpp"
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace okayapitest {

using namespace okay;

inline std::vector<std::string> g_errs, g_warns, g_logs;
inline const float kDt = 1.0f / 60.0f;

inline bool Has(const std::vector<std::string>& v, const std::string& s) {
    return std::any_of(v.begin(), v.end(), [&](const std::string& l) { return l.find(s) != std::string::npos; });
}
inline void CaptureLog() {
    Log::sink = [](Log::Level l, const std::string& m) {
        if (l >= Log::Level::Error) g_errs.push_back(m);
        else if (l == Log::Level::Warning) g_warns.push_back(m);
        else g_logs.push_back(m);
    };
}
inline void ClearLog() { g_errs.clear(); g_warns.clear(); g_logs.clear(); }

// One scene with an object "Player" running the script; `setup` adds what the case needs before Start.
struct World {
    Scene scene{"Arena"};
    GameObject* player = nullptr;
    ScriptComponent* sc = nullptr;
    bool loaded = false;
    std::string error;
    World(const std::string& lang, const std::string& src, const std::function<void(World&)>& setup = nullptr) {
        okayapi::ResetServices();
        player = scene.CreateGameObject("Player");
        if (setup) setup(*this);
        sc = player->AddComponent<ScriptComponent>(lang);
        loaded = sc->LoadSource(src, &error);
        if (!loaded) std::cerr << "  load failed: " << error << "\n";
        scene.Start();
    }
    void Frames(int n, std::vector<char> keys = {}) {
        for (int i = 0; i < n; ++i) { Input::FeedKeys(keys); scene.Update(kDt); }
    }
    vs::VsValue Get(const char* n) { return sc->VM()->GetGlobal(n); }
    float Num(const char* n) { return Get(n).AsFloat(); }
    bool Bool(const char* n) { return Get(n).AsBool(); }
    std::string Text(const char* n) { return Get(n).AsString(); }
    ScriptComponent* AddScript(GameObject* g, const std::string& lang, const std::string& src) {
        auto* s = g->AddComponent<ScriptComponent>(lang);
        if (!s->LoadSource(src)) std::cerr << "  helper script failed to load (" << lang << ")\n";
        return s;
    }
};

struct Case {
    const char* name;
    const char* lua;
    const char* js;
    std::function<void(World&)> setup;
    std::function<void(World&)> check;
};

inline const std::vector<Case>& Cases() {
    static const std::vector<Case> cases = {
        // ---- hooks and settings
        {"hooks and settings",
         R"(local S = { speed = 2, label = "hi", created = 0, started = 0, updates = 0 }
function S:on_create() self.created = self.created + 1 end
function S:on_start() self.started = self.started + 1 end
function S:on_update(dt) self.updates = self.updates + 1 end
return S
)",
         R"(export default class S { speed = 2; label = "hi"; created = 0; started = 0; updates = 0;
  onCreate() { this.created++; }
  onStart() { this.started++; }
  onUpdate(dt) { this.updates++; }
}
)",
         nullptr,
         [](World& w) {
             w.Frames(5);
             CHECK(w.Num("created") == 1.0f);
             CHECK(w.Num("started") == 1.0f);
             CHECK(w.Num("updates") == 5.0f);
             std::vector<std::string> names = w.sc->VM()->GlobalNames();
             CHECK(std::find(names.begin(), names.end(), "speed") != names.end());
             CHECK(std::find(names.begin(), names.end(), "label") != names.end());
         }},
        // ---- logging and time
        {"log and time",
         R"(local S = { dt = 0, frames = 0 }
function S:on_start() Okay.log("hello from lua") Okay.warn("careful") end
function S:on_update(dt) self.dt = Okay.Time.delta() self.hookDt = dt self.frames = self.frames + 1 end
return S
)",
         R"(export default class S { dt = 0; hookDt = 0; frames = 0;
  onStart() { Okay.log("hello from js"); Okay.warn("careful"); }
  onUpdate(dt) { this.dt = Okay.Time.delta(); this.hookDt = dt; this.frames++; }
}
)",
         nullptr,
         [](World& w) {
             w.Frames(3);
             CHECK(Has(g_logs, "hello from"));
             CHECK(Has(g_warns, "careful"));
             CHECK_NEAR(w.Num("hookDt"), kDt, 1e-5);              // the hook's dt is the frame's
             CHECK_NEAR(w.Num("dt"), kDt, 1e-5);   // Okay.Time.delta inside a hook is that hook's step (SetScriptDelta)
             CHECK(w.Num("frames") == 3.0f);
         }},
        // ---- objects
        {"objects",
         R"(local S = { found = "", made = "", tagged = false, gone = false }
function S:on_start()
    local o = Okay.Objects.find("Other")
    self.found = Okay.Objects.name(o)
    Okay.Objects.set_name("Renamed", o)
    Okay.Objects.set_tag("Enemy", o)
    self.tagged = Okay.Objects.has_tag("Enemy", o)
    local n = Okay.Objects.create("Spawned", Vector3(1, 2, 3))
    self.made = Okay.Objects.name(n)
    self.same = (Okay.Objects.find("Spawned") == n)
    Okay.Objects.remove(Okay.Objects.find("Victim"))
end
function S:on_update() self.gone = not Okay.Objects.exists(Okay.Objects.find("Victim")) end
return S
)",
         R"(export default class S { found = ""; made = ""; tagged = false; gone = false; same = false;
  onStart() {
    const o = Okay.Objects.find("Other");
    this.found = Okay.Objects.name(o);
    Okay.Objects.setName("Renamed", o);
    Okay.Objects.setTag("Enemy", o);
    this.tagged = Okay.Objects.hasTag("Enemy", o);
    const n = Okay.Objects.create("Spawned", new Vector3(1, 2, 3));
    this.made = Okay.Objects.name(n);
    this.same = Okay.Objects.find("Spawned") === n;
    Okay.Objects.remove(Okay.Objects.find("Victim"));
  }
  onUpdate() { this.gone = !Okay.Objects.exists(Okay.Objects.find("Victim")); }
}
)",
         [](World& w) {
             w.scene.CreateGameObject("Other");
             w.scene.CreateGameObject("Victim");
         },
         [](World& w) {
             w.Frames(3);
             CHECK(w.Text("found") == "Other");
             CHECK(w.Text("made") == "Spawned");
             CHECK(w.Bool("tagged"));
             CHECK(w.Bool("same"));
             GameObject* r = w.scene.Find("Renamed");
             CHECK(r != nullptr && r->tag == "Enemy");
             GameObject* sp = w.scene.Find("Spawned");
             CHECK(sp != nullptr);
             if (sp) CHECK_NEAR(sp->transform->Position().y, 2.0f, 1e-4);
             CHECK(w.scene.Find("Victim") == nullptr);
             CHECK(w.Bool("gone"));
         }},
        // ---- transform
        {"transform",
         R"(local S = { speed = 3, dist = 0 }
function S:on_update(dt)
    Okay.Transform.move_by(Vector3(self.speed * dt, 0, 0))
    Okay.Transform.set_position(Vector3(0, 5, 0), "Box")
    self.dist = Okay.Transform.distance_to("Box")
end
return S
)",
         R"(export default class S { speed = 3; dist = 0;
  onUpdate(dt) {
    Okay.Transform.moveBy(new Vector3(this.speed * dt, 0, 0));
    Okay.Transform.setPosition(new Vector3(0, 5, 0), "Box");
    this.dist = Okay.Transform.distanceTo("Box");
  }
}
)",
         [](World& w) { w.scene.CreateGameObject("Box"); },
         [](World& w) {
             w.Frames(60);
             CHECK_NEAR(w.player->transform->Position().x, 3.0f, 0.02);
             CHECK_NEAR(w.scene.Find("Box")->transform->Position().y, 5.0f, 1e-4);
             CHECK(w.Num("dist") > 5.0f);
         }},
        // ---- input
        {"input",
         R"(local S = { held = 0, presses = 0 }
function S:on_update(dt)
    if Okay.Input.key_held("d") then self.held = self.held + 1 end
    if Okay.Input.key_pressed("d") then self.presses = self.presses + 1 end
end
return S
)",
         R"(export default class S { held = 0; presses = 0;
  onUpdate(dt) {
    if (Okay.Input.keyHeld("d")) this.held++;
    if (Okay.Input.keyPressed("d")) this.presses++;
  }
}
)",
         nullptr,
         [](World& w) {
             w.Frames(10, {'d'});
             w.Frames(5);
             CHECK(w.Num("held") == 10.0f);
             CHECK(w.Num("presses") == 1.0f);
         }},
        // ---- physics
        {"physics",
         R"(local S = { vy = 0, m = 0 }
function S:on_start()
    Okay.Physics.set_mass(4)
    Okay.Physics.kick(Vector3(0, 8, 0))
    self.vy = Okay.Physics.velocity().y
    self.m = Okay.Physics.mass()
end
return S
)",
         R"(export default class S { vy = 0; m = 0;
  onStart() {
    Okay.Physics.setMass(4);
    Okay.Physics.kick(new Vector3(0, 8, 0));
    this.vy = Okay.Physics.velocity().y;
    this.m = Okay.Physics.mass();
  }
}
)",
         [](World& w) { w.player->AddComponent<Rigidbody3D>(); },
         [](World& w) {
             auto* rb = w.player->GetComponent<Rigidbody3D>();
             CHECK(rb && rb->mass == 4.0f);
             CHECK(w.Num("m") == 4.0f);
             CHECK(w.Num("vy") > 1.0f);   // a kick changes the speed at once (by the impulse over the mass)
             const float y0 = w.player->transform->Position().y;
             w.Frames(5);
             CHECK(w.player->transform->Position().y > y0);   // it rose
         }},
        // ---- hit and overlap hooks get the other object
        {"hit and overlap hooks",
         R"(local S = { overlaps = 0, hits = 0, other = "" }
function S:on_overlap_begin(other) self.overlaps = self.overlaps + 1 self.other = Okay.Objects.name(other) end
function S:on_hit_begin(other) self.hits = self.hits + 1 Okay.Transform.set_position(Vector3(1, 2, 3), other) end
return S
)",
         R"(export default class S { overlaps = 0; hits = 0; other = "";
  onOverlapBegin(other) { this.overlaps++; this.other = Okay.Objects.name(other); }
  onHitBegin(other) { this.hits++; Okay.Transform.setPosition(new Vector3(1, 2, 3), other); }
}
)",
         nullptr,
         [](World& w) {
             GameObject* coin = w.scene.CreateGameObject("Coin");
             CHECK(w.sc->VM()->HasEvent("on_trigger_enter"));
             w.sc->VM()->CallEventWith("on_trigger_enter", vs::VsValue::Object(coin->InstanceId()));
             w.sc->VM()->CallEventWith("on_collision_enter", vs::VsValue::Object(coin->InstanceId()));
             CHECK(w.Num("overlaps") == 1.0f);
             CHECK(w.Num("hits") == 1.0f);
             CHECK(w.Text("other") == "Coin");
             CHECK_NEAR(coin->transform->Position().z, 3.0f, 1e-5);
         }},
        // ---- audio, animation, UI, camera
        {"audio animation ui camera",
         R"(local S = {}
function S:on_start()
    Okay.Audio.set_volume(0.25)
    Okay.Audio.set_pitch(1.5)
    Okay.Animation.set_number("speed", 3)
    Okay.Animation.set_flag("grounded", true)
    self.speed = Okay.Animation.number("speed")
    Okay.UI.set_text("Score 5", "Label")
    self.label = Okay.UI.text("Label")
    Okay.Camera.set_fov(70, "Cam")
    self.fov = Okay.Camera.fov("Cam")
end
return S
)",
         R"(export default class S { speed = 0; label = ""; fov = 0;
  onStart() {
    Okay.Audio.setVolume(0.25);
    Okay.Audio.setPitch(1.5);
    Okay.Animation.setNumber("speed", 3);
    Okay.Animation.setFlag("grounded", true);
    this.speed = Okay.Animation.number("speed");
    Okay.UI.setText("Score 5", "Label");
    this.label = Okay.UI.text("Label");
    Okay.Camera.setFov(70, "Cam");
    this.fov = Okay.Camera.fov("Cam");
  }
}
)",
         [](World& w) {
             w.player->AddComponent<AudioSource>();
             w.player->AddComponent<AnimStateMachine>();
             w.scene.CreateGameObject("Label")->AddComponent<TextRenderer>();
             w.scene.CreateGameObject("Cam")->AddComponent<Camera>();
         },
         [](World& w) {
             auto* src = w.player->GetComponent<AudioSource>();
             CHECK(src && src->volume == 0.25f && src->pitch == 1.5f);
             auto* sm = w.player->GetComponent<AnimStateMachine>();
             CHECK(sm && sm->GetFloat("speed") == 3.0f && sm->GetBool("grounded"));
             CHECK(w.Num("speed") == 3.0f);
             CHECK(w.scene.Find("Label")->GetComponent<TextRenderer>()->text == "Score 5");
             CHECK(w.Text("label") == "Score 5");
             CHECK(w.scene.Find("Cam")->GetComponent<Camera>()->fieldOfView == 70.0f);
             CHECK(w.Num("fov") == 70.0f);
         }},
        // ---- timers: a handler name and the language's own function value
        {"timers",
         R"(local S = { named = 0, fn = 0, ticks = 0, cancelled = true }
function S:boom() self.named = self.named + 1 end
function S:on_start()
    Okay.Timer.after(0.05, "boom")
    Okay.Timer.after(0.05, function() self.fn = self.fn + 1 end)
    local t = Okay.Timer.every(0.02, function() self.ticks = self.ticks + 1 end)
    local never = Okay.Timer.after(0.05, function() self.fn = self.fn + 100 end)
    self.cancelled = Okay.Timer.cancel(never)
    self.every = t
end
return S
)",
         R"(export default class S { named = 0; fn = 0; ticks = 0; cancelled = false; every = 0;
  boom() { this.named++; }
  onStart() {
    Okay.Timer.after(0.05, "boom");
    Okay.Timer.after(0.05, () => { this.fn++; });
    this.every = Okay.Timer.every(0.02, () => { this.ticks++; });
    const never = Okay.Timer.after(0.05, () => { this.fn += 100; });
    this.cancelled = Okay.Timer.cancel(never);
  }
}
)",
         nullptr,
         [](World& w) {
             w.Frames(12);   // 0.2 s
             CHECK(w.Num("named") == 1.0f);
             CHECK(w.Num("fn") == 1.0f);
             CHECK(w.Bool("cancelled"));
             CHECK(w.Num("ticks") >= 5.0f);
         }},
        // ---- store, save settings, maths, scenes, inventory, net (offline)
        {"store save math scenes inventory net",
         R"(local S = {}
function S:on_start()
    Okay.Store.set("coins", 3)
    self.coins = Okay.Store.get("coins", 0)
    self.missing = Okay.Store.get("nothing", 7)
    Okay.Store.set_global("best", 99)
    Okay.Save.set_setting("volume", 0.5)
    self.volume = Okay.Save.setting("volume", 1)
    self.clamped = Okay.Math.clamp(12, 0, 10)
    self.lerped = Okay.Math.lerp(0, 10, 0.25)
    self.scene = Okay.Scenes.name()
    self.added = Okay.Inventory.add("wood", 3)
    self.wood = Okay.Inventory.count("wood")
    self.online = Okay.Net.connected()
end
return S
)",
         R"(export default class S { coins = 0; missing = 0; volume = 0; clamped = 0; lerped = 0; scene = ""; added = false; wood = 0; online = true;
  onStart() {
    Okay.Store.set("coins", 3);
    this.coins = Okay.Store.get("coins", 0);
    this.missing = Okay.Store.get("nothing", 7);
    Okay.Store.setGlobal("best", 99);
    Okay.Save.setSetting("volume", 0.5);
    this.volume = Okay.Save.setting("volume", 1);
    this.clamped = Okay.Math.clamp(12, 0, 10);
    this.lerped = Okay.Math.lerp(0, 10, 0.25);
    this.scene = Okay.Scenes.name();
    this.added = Okay.Inventory.add("wood", 3);
    this.wood = Okay.Inventory.count("wood");
    this.online = Okay.Net.connected();
  }
}
)",
         [](World& w) { w.player->AddComponent<Inventory>(); },
         [](World& w) {
             CHECK(w.Num("coins") == 3.0f);
             CHECK(w.Num("missing") == 7.0f);
             CHECK(okayapi::StoreGet(nullptr, "best", vs::VsValue{}).AsFloat() == 99.0f);
             CHECK(w.Num("volume") == 0.5f);
             CHECK(w.Num("clamped") == 10.0f);
             CHECK(w.Num("lerped") == 2.5f);
             CHECK(w.Text("scene") == "Arena");
             CHECK(w.Bool("added"));
             CHECK(w.Num("wood") == 3.0f);
             CHECK(w.player->GetComponent<Inventory>()->Count("wood") == 3);
             CHECK(!w.Bool("online"));
         }},
        // ---- vectors
        {"Vector3",
         R"(local a = Vector3(1, 2, 3)
local b = Vector3.new(4, 5, 6)
local c = a + b * 2 - Vector3(1, 1, 1)
len = Vector3(3, 4, 0):length()
dot = a:dot(b)
cx = a:cross(b).x
dist = Vector3(0, 0, 0):distance(Vector3(0, 3, 4))
mid = Vector3(0, 0, 0):lerp(Vector3(10, 0, 0), 0.5).x
sum = c.x + c.y + c.z
text = tostring(Vector3(1, 0.5, -2))
)",
         R"(const a = new Vector3(1, 2, 3);
const b = Vector3(4, 5, 6);
const c = a.add(b.scale(2)).sub(new Vector3(1, 1, 1));
var len = new Vector3(3, 4, 0).length();
var dot = a.dot(b);
var cx = a.cross(b).x;
var dist = new Vector3(0, 0, 0).distance(new Vector3(0, 3, 4));
var mid = new Vector3(0, 0, 0).lerp(new Vector3(10, 0, 0), 0.5).x;
var sum = c.x + c.y + c.z;
var text = String(new Vector3(1, 0.5, -2));
)",
         nullptr,
         [](World& w) {
             CHECK(w.Num("len") == 5.0f);
             CHECK(w.Num("dot") == 32.0f);
             CHECK(w.Num("cx") == -3.0f);
             CHECK(w.Num("dist") == 5.0f);
             CHECK(w.Num("mid") == 5.0f);
             CHECK(w.Num("sum") == 33.0f);
             // each language prints numbers its own way: Lua keeps the float's ".0"
             CHECK(w.Text("text") == (w.sc->Language() == "lua" ? "(1.0, 0.5, -2.0)" : "(1, 0.5, -2)"));
         }},
    };
    return cases;
}

// Scripts in other languages talking to this one through the engine: messages, announcements, the store and calls.
// `other` is the second language ("javascript" for a Lua test, "lua" for a JavaScript test).
inline void CrossLanguage(const std::string& lang, const std::string& other) {
    const bool lua = lang == "lua";
    // the guard on "Guard" is written in the other language; it keeps health, answers calls and hears announcements
    const std::string guardLua = R"(local G = { health = 100, heard = 0, lastPayload = "" }
function G:hurt(amount) self.health = self.health - amount end
function G:ask(q) return "guard says " .. q end
function G:on_alarm(p) self.heard = self.heard + 1 self.lastPayload = p end
function G:on_start() Okay.Events.listen("alarm", "on_alarm") end
return G
)";
    const std::string guardJs = R"(export default class G { health = 100; heard = 0; lastPayload = "";
  hurt(amount) { this.health -= amount; }
  ask(q) { return "guard says " + q; }
  onAlarm(p) { this.heard++; this.lastPayload = p; }
  onStart() { Okay.Events.listen("alarm", "onAlarm"); }
}
)";
    const std::string meLua = R"(local S = { answer = "", sent = 0, heard = 0, readHealth = 0 }
function S:on_start()
    local g = Okay.Objects.find("Guard")
    self.sent = Okay.Events.send("hurt", 30, g)
    self.answer = Okay.Scripts.call("ask", "hi", g)
    self.readHealth = Okay.Scripts.get("health", g)
    Okay.Scripts.set("health", 50, g)
    self.heard = Okay.Events.announce("alarm", "fire")
    Okay.Store.set("from_lua", "yes")
end
function S:ping(n) self.pinged = n return n * 2 end
return S
)";
    const std::string meJs = R"(export default class S { answer = ""; sent = 0; heard = 0; readHealth = 0; pinged = 0;
  onStart() {
    const g = Okay.Objects.find("Guard");
    this.sent = Okay.Events.send("hurt", 30, g);
    this.answer = Okay.Scripts.call("ask", "hi", g);
    this.readHealth = Okay.Scripts.get("health", g);
    Okay.Scripts.set("health", 50, g);
    this.heard = Okay.Events.announce("alarm", "fire");
    Okay.Store.set("from_js", "yes");
  }
  ping(n) { this.pinged = n; return n * 2; }
}
)";
    Scene scene("Cross");
    okayapi::ResetServices();
    GameObject* guard = scene.CreateGameObject("Guard");
    auto* gs = guard->AddComponent<ScriptComponent>(other);
    CHECK(gs->LoadSource(other == "lua" ? guardLua : guardJs));
    // the guard's handlers are named in its own language; the hook names differ but messages use the name as written
    GameObject* me = scene.CreateGameObject("Me");
    auto* ms = me->AddComponent<ScriptComponent>(lang);
    CHECK(ms->LoadSource(lua ? meLua : meJs));
    // an OkayScript object on the same scene also hears the announcement and keeps the count
    scene.Start();
    for (int i = 0; i < 2; ++i) scene.Update(kDt);
    // hurt(30) ran in the other language, then Scripts.set put 50
    CHECK(gs->VM()->GetGlobal("health").AsFloat() == 50.0f);
    CHECK(ms->VM()->GetGlobal("readHealth").AsFloat() == 70.0f);
    CHECK(ms->VM()->GetGlobal("sent").AsFloat() >= 1.0f);
    CHECK(ms->VM()->GetGlobal("answer").AsString() == "guard says hi");
    CHECK(gs->VM()->GetGlobal("heard").AsFloat() == 1.0f);
    CHECK(gs->VM()->GetGlobal("lastPayload").AsString() == "fire");
    CHECK(ms->VM()->GetGlobal("heard").AsFloat() >= 1.0f);
    CHECK(okayapi::StoreGet(&scene, lua ? "from_lua" : "from_js", vs::VsValue{}).AsString() == "yes");
    // and back: the engine calls this script's public function the same way another language would
    vs::VsValue r;
    CHECK(okayapi::CallOnObject(me, "ping", {vs::VsValue{4.0f}}, &r) == 1);
    CHECK(r.AsFloat() == 8.0f);
    CHECK(ms->VM()->GetGlobal("pinged").AsFloat() == 4.0f);
}

// The other engine's names are refused at load with the line, the column and what to use instead; a misspelled API name
// is an error that names the nearest real one.
inline void RemovedNames(const std::string& lang) {
    const bool lua = lang == "lua";
    {
        Scene scene("R");
        auto* sc = scene.CreateGameObject("P")->AddComponent<ScriptComponent>(lang);
        std::string err;
        CHECK(!sc->LoadSource(lua ? "local x = 1\nDebug.Log(\"hi\")\n" : "let x = 1;\nDebug.Log(\"hi\");\n", &err));
        CHECK(err.find("line 2") != std::string::npos);
        CHECK(err.find("column 1") != std::string::npos);
        CHECK(err.find("'Debug.Log' is not part of the OkayEngine API") != std::string::npos);
        CHECK(err.find("Okay.log") != std::string::npos);
    }
    {
        Scene scene("R");
        auto* sc = scene.CreateGameObject("P")->AddComponent<ScriptComponent>(lang);
        std::string err;
        CHECK(!sc->LoadSource(lua ? "local M = {}\nfunction M:Update(dt) end\nreturn M\n"
                                  : "export default class M {\n  Update(dt) {}\n}\n", &err));
        CHECK(err.find("line 2") != std::string::npos);
        CHECK(err.find("Update") != std::string::npos);
        CHECK(err.find(lua ? "on_update" : "onUpdate") != std::string::npos);
    }
    {
        Scene scene("R");
        auto* sc = scene.CreateGameObject("P")->AddComponent<ScriptComponent>(lang);
        std::string err;
        CHECK(!sc->LoadSource(lua ? "if Input.GetKey(\"w\") then end\n" : "if (Input.GetKey(\"w\")) {}\n", &err));
        CHECK(err.find(lua ? "Okay.Input.key_held" : "Okay.Input.keyHeld") != std::string::npos);
    }
    // a name that is not in the API: an error at run time with a suggestion
    {
        ClearLog();
        World w(lang, lua ? "local S = {}\nfunction S:on_start() Okay.Transform.move_bye(Vector3(1, 0, 0)) end\nreturn S\n"
                          : "export default class S {\n  onStart() { Okay.Transform.moveBye(new Vector3(1, 0, 0)); }\n}\n");
        CHECK(Has(g_errs, lua ? "did you mean 'Okay.Transform.move_by'" : "did you mean 'Okay.Transform.moveBy'"));
    }
}

// Runtime errors give the line and keep later frames running; a call on a removed object warns once and gives an
// empty answer instead of stopping the game.
inline void ErrorsAndRemovedObjects(const std::string& lang) {
    const bool lua = lang == "lua";
    ClearLog();
    World w(lang, lua ? R"(local E = { n = 0 }
function E:on_update(dt)
    self.n = self.n + 1
    if self.n == 2 then
        local missing = nil
        missing.field = 1
    end
end
return E
)"
                      : R"(export default class E { n = 0;
  onUpdate(dt) {
    this.n++;
    if (this.n === 2) {
      let missing = null;
      missing.field = 1;
    }
  }
}
)");
    w.Frames(4);
    CHECK(w.Num("n") == 4.0f);
    CHECK(Has(g_errs, lua ? ":6: attempt to index a nil value (local 'missing')" : "script:6: TypeError"));
    ClearLog();
    World d(lang, lua ? R"(local D = { pos = 1 }
function D:on_start() self.keep = Okay.Objects.find("Victim") end
function D:on_update() self.pos = Okay.Transform.position(self.keep).x end
return D
)"
                      : R"(export default class D { pos = 1; keep = null;
  onStart() { this.keep = Okay.Objects.find("Victim"); }
  onUpdate() { this.pos = Okay.Transform.position(this.keep).x; }
}
)",
            [](World& x) { x.scene.CreateGameObject("Victim"); });
    d.Frames(1);
    d.scene.Destroy(d.scene.Find("Victim"));
    d.Frames(4);
    CHECK(d.Num("pos") == 0.0f);    // the empty answer
    CHECK(g_errs.empty());           // no stop
    CHECK(std::count_if(g_warns.begin(), g_warns.end(), [](const std::string& s) { return s.find("line 3") != std::string::npos; }) == 1);
}

inline int RunAll(const std::string& lang, const std::string& other) {
    CaptureLog();
    for (const Case& c : Cases()) {
        ClearLog();
        World w(lang, lang == "lua" ? c.lua : c.js, c.setup);
        CHECK(w.loaded);
        if (!w.loaded) { std::cerr << "  case '" << c.name << "' did not load\n"; continue; }
        const int before = okaytest::g_failures;
        c.check(w);
        if (okaytest::g_failures != before) std::cerr << "  (in case '" << c.name << "')\n";
        if (!g_errs.empty() && okaytest::g_failures != before) for (const auto& e : g_errs) std::cerr << "    error: " << e << "\n";
    }
    CrossLanguage(lang, other);
    RemovedNames(lang);
    ErrorsAndRemovedObjects(lang);
    return 0;
}

} // namespace okayapitest
