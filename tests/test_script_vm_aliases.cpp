// OkayScript built-ins that are now aliases of a shared Okay.* function (docs/scripting/vm_builtin_coverage.md).
// Each check runs a script that calls the old name and the Okay.* name in the same frame, and compares both with
// what the engine itself says. A row only becomes an alias once a test here shows the two give the same answers.
//
//   mouse / mouse_held -> Okay.Input.mouse_held     mouse_down -> Okay.Input.mouse_pressed
//   mouse_up -> Okay.Input.mouse_released           mouse_wheel -> Okay.Input.mouse_wheel
//   hit_stop -> Okay.Time.hit_stop (negative numbers now count as 0)
#include "test_framework.hpp"
#include <Okay.hpp>
#include <cstdio>
#include <string>

using namespace okay;

namespace {
struct Script {
    Scene scene{"S"};
    ScriptComponent* sc = nullptr;
    bool ok = false;
    explicit Script(const std::string& body) {
        sc = scene.CreateGameObject("Hero")->AddComponent<ScriptComponent>();
        std::string e;
        ok = sc->LoadSource(body, &e);
        if (!ok) std::printf("  parse error: %s\n", e.c_str());
        scene.Start();
    }
    void Frame() { scene.Update(1.0f / 60.0f); }
    bool B(const char* n) { return sc->VM()->GetGlobal(n).AsBool(); }
    float F(const char* n) { return sc->VM()->GetGlobal(n).AsFloat(); }
};

const char* kMouse =
    "var h0 = false; var h0n = false; var m0 = false; var h1 = false; var h1n = false;\n"
    "var d0 = false; var d0n = false; var u0 = false; var u0n = false; var w = 0; var wn = 0;\n"
    "function on_update(dt) {\n"
    "  h0 = mouse_held(0); h0n = Okay.Input.mouse_held(0); m0 = mouse();\n"
    "  h1 = mouse_held(1); h1n = Okay.Input.mouse_held(1);\n"
    "  d0 = mouse_down(0); d0n = Okay.Input.mouse_pressed(0);\n"
    "  u0 = mouse_up(0); u0n = Okay.Input.mouse_released(0);\n"
    "  w = mouse_wheel(); wn = Okay.Input.mouse_wheel();\n"
    "}\n";
} // namespace

static void MouseNames() {
    RUN_SUITE("mouse names");
    Script s(kMouse);
    CHECK(s.ok);
    auto same = [&]() {
        CHECK(s.B("h0") == s.B("h0n"));
        CHECK(s.B("m0") == s.B("h0n"));
        CHECK(s.B("h1") == s.B("h1n"));
        CHECK(s.B("d0") == s.B("d0n"));
        CHECK(s.B("u0") == s.B("u0n"));
        CHECK(s.F("w") == s.F("wn"));
        CHECK(s.B("h0") == Input::GetMouseButton(0));
        CHECK(s.B("d0") == Input::GetMouseButtonDown(0));
        CHECK(s.B("u0") == Input::GetMouseButtonUp(0));
        CHECK(s.F("w") == Input::MouseWheel());
    };
    Input::FeedMouse({10, 10}, 0u);   s.Frame(); same();
    CHECK(!s.B("h0") && !s.B("d0") && !s.B("u0"));
    Input::FeedMouse({10, 10}, 1u);   s.Frame(); same();   // left goes down
    CHECK(s.B("h0") && s.B("d0") && s.B("m0") && !s.B("h1"));
    Input::FeedMouse({10, 10}, 3u);   s.Frame(); same();   // left held, right down
    CHECK(s.B("h0") && !s.B("d0") && s.B("h1"));
    Input::FeedMouse({10, 10}, 0u);   s.Frame(); same();   // both up
    CHECK(!s.B("h0") && s.B("u0"));
    const float before = Input::MouseWheel();
    Input::FeedMouseWheel(2.0f);      s.Frame(); same();
    CHECK(s.F("w") == before + 2.0f);
}

static void MouseOutOfRange() {
    RUN_SUITE("mouse button out of range");
    // The old built-in answered false for a button past 4; the shared one warns once and answers nothing (false).
    Script s("var a = true; var b = true;\nfunction on_update(dt) { a = mouse(7); b = Okay.Input.mouse_held(7); }\n");
    CHECK(s.ok);
    Input::FeedMouse({0, 0}, 0xffu);
    s.Frame();
    CHECK(!s.B("a"));
    CHECK(!s.B("b"));
    Input::FeedMouse({0, 0}, 0u);
}

static void HitStopNames() {
    RUN_SUITE("hit_stop");
    Time::ResetForTesting();
    {
        Script s("function on_start() { hit_stop(0.25); }\n");
        CHECK(s.ok);
        CHECK(Time::HitStopActive());
        CHECK(Time::HitStopRemaining() > 0.2f);
    }
    Time::CancelHitStop();
    {
        Script s("function on_start() { Okay.Time.hit_stop(0.25, 0.5); hit_stop(0.25, 0.5); }\n");
        CHECK(s.ok);
        CHECK(Time::HitStopActive());
    }
    Time::CancelHitStop();
    {
        // A negative length counts as 0: no hit stop at all, from either name.
        Script s("function on_start() { hit_stop(-1); Okay.Time.hit_stop(-1); }\n");
        CHECK(s.ok);
        CHECK(!Time::HitStopActive());
    }
    Time::ResetForTesting();
}

int main() {
    RUN_SUITE("script_vm_aliases");
    MouseNames();
    MouseOutOfRange();
    HitStopNames();
    TEST_MAIN_RESULT();
}
