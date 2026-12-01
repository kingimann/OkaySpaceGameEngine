// Keyboard and mouse regression suite (OkayInput stage 1, docs/engine/input_plan.md): from an operating-system message
// to the engine's Input to an action, headless. The "OS" is the Windows backend's own message handling
// (engine/src/Platform/Win32KeyMouse.hpp + HeldInput.hpp, pure code), fed made-up WM_* messages; each frame is fed to
// Input the way player/PlayerRun.cpp does it (the same shared helpers from okay/Input/PlatformKeys.hpp), then
// InputActions::Tick runs. Later input stages must keep every check here green.
//
// Covered: press, release, held and auto-repeat; modifiers; all five mouse buttons; the wheel and the sideways wheel;
// relative (locked) mouse; focus loss releasing everything (alt-tab); text input staying apart from key actions; actions
// with several keys and chords; extended keys; the editor's Game view button rule; a key held across a scene reload.
#include "test_framework.hpp"
#include "Win32KeyMouse.hpp"
#include "okay/Components/LocalPlayerInput.hpp"
#include "okay/Core/Prefs.hpp"
#include "okay/Input/Input.hpp"
#include "okay/Input/InputActions.hpp"
#include "okay/Input/InputRuntime.hpp"
#include "okay/Input/PlatformKeys.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace okay;
using platform::Event;
using platform::EventType;
using platform::HeldInput;
using platform::Key;
namespace kbm = platform::win32kbm;

namespace {

// The Windows backend as far as keys and the mouse go: messages in, events and the held table out.
struct FakeWindows {
    HeldInput held;
    std::vector<Event> events;   // what PollEvent would hand the player this frame
    Vec2 mouse{100, 100};        // the absolute pointer, client pixels
    Vec2 virtualMouse{0, 0};     // the player's locked-mode position (relative motion summed)
    bool relative = false, focused = true;
    int relAccX = 0, relAccY = 0, lastX = 100, lastY = 100;

    Event Base() const { Event b; b.windowId = 1; return b; }
    // One key message. `scan`/`ext` as in lParam; `prev` = bit 30 (Windows' "was down").
    void KeyMsg(uint32_t msg, int scan, bool ext = false, bool prev = false) {
        const bool up = msg == kbm::kWmKeyUp || msg == kbm::kWmSysKeyUp;
        const int64_t lp = (int64_t)(1u | ((uint32_t)scan << 16) | (ext ? 1u << 24 : 0u) | (prev ? 1u << 30 : 0u) | (up ? 1u << 31 : 0u));
        int s = 0; bool e = false;
        kbm::ScanOf(lp, 0, s, e);
        Event ev = kbm::KeyEvent(held, msg, s, e, lp, Base());
        ev.mods = held.HeldMods();
        events.push_back(ev);
    }
    void Down(int scan, bool ext = false) { KeyMsg(kbm::kWmKeyDown, scan, ext, held.KeyDown(platform::win32keys::KeyFromScan(scan, ext))); }
    void Up(int scan, bool ext = false) { KeyMsg(kbm::kWmKeyUp, scan, ext, true); }
    void Button(uint32_t msg, int xButton = 0) {
        Event e;
        if (kbm::ButtonEvent(held, msg, (uint64_t)xButton << 16, (int64_t)(((uint32_t)(int)mouse.y << 16) | (uint16_t)(int)mouse.x), Base(), e)) {
            e.clicks = 1;
            events.push_back(e);
        }
    }
    void Wheel(uint32_t msg, int delta) {
        Event e;
        if (kbm::WheelEvent(msg, (uint64_t)(uint16_t)(int16_t)delta << 16, Base(), e)) events.push_back(e);
    }
    void Char(const char* utf8) {   // WM_CHAR while text input is on: a TextInput event, no key
        Event e = Base(); e.type = EventType::TextInput; e.text = utf8; events.push_back(e);
    }
    void Move(int x, int y) {   // WM_MOUSEMOVE at client (x, y); the window's centre is (200, 150)
        const kbm::Move m = kbm::MouseMove(relative, focused, x, y, 200, 150, lastX, lastY);
        if (!m.emit) return;
        if (m.accumulate) { relAccX += m.dx; relAccY += m.dy; }
        lastX = m.recentre ? 200 : x; lastY = m.recentre ? 150 : y;
        if (!relative) mouse = Vec2{(float)x, (float)y};
    }
    void LoseFocus() {   // WM_ACTIVATEAPP(FALSE) and WM_KILLFOCUS to another program's window
        focused = false;
        if (kbm::ReleaseOnFocusMessage(kbm::kWmActivateApp, 0, false)) held.ReleaseAll(Base(), events);
        if (kbm::ReleaseOnFocusMessage(kbm::kWmKillFocus, 0, false)) held.ReleaseAll(Base(), events);
        Event f = Base(); f.type = EventType::WindowFocusLost; events.push_back(f);
    }

    // One player frame: the event part of player/PlayerRun.cpp's loop, then the held keys, the mouse and the tick.
    void Frame(float dt = 1.0f / 60.0f) {
        Input::ClearTypedText();
        for (const Event& e : events) {
            if (e.type == EventType::KeyDown && !e.repeat) {
                std::vector<char> tapped;
                TapCharsForKey(e.key, [](char c) { return KeyForLetter(Key::Unknown, c); }, tapped);   // a US layout
                for (char c : tapped) Input::FeedKeyTap(c);
            }
            if (e.type == EventType::MouseButtonDown) Input::FeedMouseTap(InputMouseButton(e.button));
            if (e.type == EventType::TextInput) Input::FeedText(e.text);
            FeedMouseWheelEvent(e);
        }
        events.clear();
        std::vector<char> down;
        auto isHeld = [this](Key k) { return held.KeyDown(k); };
        AppendHeldMainKeys(isHeld, [](char c) { return KeyForLetter(Key::Unknown, c); }, held.KeyDown(Key::Escape), down);
        AppendExtendedKeys(isHeld, down);
        Input::FeedKeys(down);
        if (relative) {
            virtualMouse.x += (float)relAccX; virtualMouse.y += (float)relAccY;
            relAccX = relAccY = 0;
            Input::FeedMouse(virtualMouse, InputMouseMask(held.Buttons()));
        } else {
            Input::FeedMouse(mouse, InputMouseMask(held.Buttons()));
        }
        InputActions::Tick(dt);
    }
};

// Set-1 scan codes (Microsoft's keyboard scan code specification).
constexpr int kW = 0x11, kA = 0x1E, kS = 0x1F, kD = 0x20, kZ = 0x2C, kE = 0x12, kSpace = 0x39, kLShift = 0x2A, kLCtrl = 0x1D,
              kLAlt = 0x38, kTab = 0x0F, kEsc = 0x01, kF5 = 0x3F, kUp = 0x48, kKp7 = 0x47, kRShift = 0x36;

void Reset() {
    Prefs::Clear();
    InputRuntime::Reset();
    InputActions::Restore();
    InputActions::ClearContexts();
    Input::SetTextFocused(false);
    Input::DropKeyTaps();
    Input::ClearTypedText();
    Input::FeedKeys({});
    Input::FeedMouse({0, 0}, 0);
    InputActions::Tick(0.0f);
    Input::FeedMouse({0, 0}, 0);
    InputActions::Tick(0.0f);
}

} // namespace

int main() {
    RUN_SUITE("input_keyboard_mouse");

    std::printf("[case] press, held, release, repeat\n");
    {
        Reset();
        FakeWindows os;
        os.Down(kSpace); os.Frame();
        CHECK(Input::GetKeyDown(' ') && Input::GetKey(' ') && InputActions::Down("Jump") && InputActions::Get("Jump"));
        for (int i = 0; i < 4; ++i) {   // Windows' auto-repeat: more WM_KEYDOWNs with bit 30; one press, held
            os.KeyMsg(kbm::kWmKeyDown, kSpace, false, true);
            CHECK(os.events.back().repeat);
            os.Frame();
            CHECK(Input::GetKey(' ') && !Input::GetKeyDown(' ') && InputActions::Get("Jump") && !InputActions::Down("Jump"));
        }
        os.Frame();   // no message at all: still held
        CHECK(Input::GetKey(' ') && InputActions::Get("Jump"));
        os.Up(kSpace); os.Frame();
        CHECK(!Input::GetKey(' ') && Input::GetKeyUp(' ') && InputActions::Up("Jump") && !InputActions::Get("Jump"));
        os.Frame();
        CHECK(!InputActions::Up("Jump"));
        // A tap shorter than a frame (down and up between two polls) is still one press.
        os.Down(kE); os.Up(kE); os.Frame();
        CHECK(Input::GetKeyDown('e') && InputActions::Down("Interact"));
        os.Frame();
        CHECK(!Input::GetKey('e') && !InputActions::Get("Interact"));
    }

    std::printf("[case] movement and arrows\n");
    {
        Reset();
        FakeWindows os;
        os.Down(kW); os.Down(kD); os.Frame();
        Vec2 v = InputActions::Vector("Move");
        CHECK(v.y > 0.5f && v.x > 0.5f);
        os.Up(kW); os.Up(kD); os.Down(kUp, true); os.Frame();   // the up arrow (extended scan 0x48)
        v = InputActions::Vector("Move");
        CHECK(v.y > 0.99f && Input::GetKey(Input::KeyUp));
        os.Up(kUp, true); os.Frame();
        CHECK(InputActions::Vector("Move").y == 0.0f);
    }

    std::printf("[case] modifiers\n");
    {
        Reset();
        FakeWindows os;
        os.Down(kLShift); os.Down(kW); os.Frame();
        CHECK(InputActions::Get("Sprint") && InputActions::Vector("Move").y > 0.99f);
        CHECK(Input::GetKey(Input::KeyShift) && Input::GetKey(Input::KeyLShift) && !Input::GetKey(Input::KeyRShift));
        CHECK(os.held.HeldMods() == platform::ModShift);
        // Both Shifts, the first let go without a key-up (Windows), then the last: the Sync on the last key-up releases both.
        os.Down(kRShift); os.Frame();
        os.Up(kRShift);
        std::vector<Event> extra;
        os.held.Sync(Key::LShift, false, os.Base(), extra);
        os.Up(kW); os.Frame();
        CHECK(!Input::GetKey(Input::KeyShift) && !InputActions::Get("Sprint") && extra.size() == 1);
        os.Down(kLCtrl); os.Frame();
        CHECK(InputActions::Get("Crouch") && Input::GetKey(Input::KeyCtrl) && Input::GetKey(Input::KeyLCtrl));
        os.Up(kLCtrl); os.Down(kLAlt); os.Frame();
        CHECK(!InputActions::Get("Crouch") && Input::GetKey(Input::KeyAlt) && Input::GetKey(Input::KeyLAlt));
        os.Up(kLAlt); os.Frame();
        CHECK(!Input::GetKey(Input::KeyAlt));
    }

    std::printf("[case] actions with several keys and chords\n");
    {
        Reset();
        FakeWindows os;
        InputActions::Define("Dash", {"key:q", "key:z"});
        InputActions::Define("Undo", {"chord:ctrl+z"});
        os.Down(kZ); os.Frame();
        CHECK(InputActions::Down("Dash") && !InputActions::Get("Undo"));
        os.Down(0x10 /* Q */); os.Frame();
        CHECK(InputActions::Get("Dash") && !InputActions::Down("Dash"));     // the second key adds no new press
        os.Up(kZ); os.Frame();
        CHECK(InputActions::Get("Dash") && !InputActions::Up("Dash"));       // still held by Q
        os.Up(0x10); os.Frame();
        CHECK(InputActions::Up("Dash"));
        os.Down(kLCtrl); os.Down(kZ); os.Frame();
        CHECK(InputActions::Get("Undo") && InputActions::Down("Undo"));
        CHECK(!InputActions::Get("Dash") && !InputActions::Get("Crouch"));   // the chord claims Ctrl and Z
        os.Up(kZ); os.Frame();
        CHECK(!InputActions::Get("Undo") && InputActions::Get("Crouch"));
        os.Up(kLCtrl); os.Frame();
        CHECK(!InputActions::Get("Crouch"));
    }

    std::printf("[case] extended keys (F-keys, Tab, Escape, numpad)\n");
    {
        Reset();
        FakeWindows os;
        InputActions::Define("QuickSave", {"key:f5"});
        InputActions::Define("Pad7", {"key:kp7"});
        os.Down(kF5); os.Down(kTab); os.Down(kKp7); os.Down(kEsc); os.Frame();
        CHECK(InputActions::Down("QuickSave") && InputActions::Down("Pad7") && InputActions::Get("Inventory") && InputActions::Get("Pause"));
        CHECK(Input::GetKey(Input::KeyF(5)) && Input::GetKey('\t') && Input::GetKey(Input::KeyKp(7)) && Input::GetKey((char)27));
        os.Up(kF5); os.Up(kTab); os.Up(kKp7); os.Up(kEsc); os.Frame();
        CHECK(!InputActions::Get("QuickSave") && !InputActions::Get("Pad7") && !Input::AnyKey());
    }

    std::printf("[case] all five mouse buttons\n");
    {
        Reset();
        FakeWindows os;
        InputActions::Define("Back", {"mouse:x1"});
        InputActions::Define("Forward", {"mouse:x2"});
        struct B { uint32_t down, up; int x; int input; };
        const B bs[] = {{kbm::kWmLButtonDown, kbm::kWmLButtonUp, 0, 0}, {kbm::kWmRButtonDown, kbm::kWmRButtonUp, 0, 1},
                        {kbm::kWmMButtonDown, kbm::kWmMButtonUp, 0, 2}, {kbm::kWmXButtonDown, kbm::kWmXButtonUp, 1, 3},
                        {kbm::kWmXButtonDown, kbm::kWmXButtonUp, 2, 4}};
        for (const B& b : bs) {
            os.Button(b.down, b.x); os.Frame();
            CHECK(Input::GetMouseButtonDown(b.input) && Input::GetMouseButton(b.input));
            os.Frame();
            CHECK(Input::GetMouseButton(b.input) && !Input::GetMouseButtonDown(b.input));
            os.Button(b.up, b.x); os.Frame();
            CHECK(Input::GetMouseButtonUp(b.input) && !Input::GetMouseButton(b.input));
        }
        os.Button(kbm::kWmLButtonDown); os.Frame();
        CHECK(InputActions::Down("Fire"));
        os.Button(kbm::kWmLButtonUp); os.Button(kbm::kWmRButtonDown); os.Frame();
        CHECK(!InputActions::Get("Fire") && InputActions::Get("Aim"));
        os.Button(kbm::kWmRButtonUp); os.Button(kbm::kWmXButtonDown, 1); os.Frame();
        CHECK(InputActions::Down("Back") && !InputActions::Get("Forward"));
        os.Button(kbm::kWmXButtonUp, 1); os.Button(kbm::kWmXButtonDown, 2); os.Frame();
        CHECK(!InputActions::Get("Back") && InputActions::Down("Forward"));
        os.Button(kbm::kWmXButtonUp, 2); os.Frame();
        CHECK(!InputActions::Get("Forward"));
        // A click shorter than a frame still lands (the button-down event's tap).
        os.Button(kbm::kWmXButtonDown, 2); os.Button(kbm::kWmXButtonUp, 2); os.Frame();
        CHECK(Input::GetMouseButtonDown(4) && InputActions::Down("Forward"));
        os.Frame();
        CHECK(!Input::GetMouseButton(4));
    }

    std::printf("[case] wheel and sideways wheel\n");
    {
        Reset();
        FakeWindows os;
        InputActions::Define("NextWeapon", {"wheel:up"});
        os.Wheel(kbm::kWmMouseWheel, 120); os.Frame();
        CHECK(Input::MouseWheel() == 1.0f && Input::MouseWheelX() == 0.0f && InputActions::Down("NextWeapon"));
        os.Wheel(kbm::kWmMouseHWheel, -240); os.Frame();
        CHECK(Input::MouseWheel() == 0.0f && Input::MouseWheelX() == -2.0f && !InputActions::Get("NextWeapon"));
        os.Wheel(kbm::kWmMouseWheel, -60); os.Wheel(kbm::kWmMouseWheel, -60); os.Frame();   // two half notches in one frame
        CHECK(Input::MouseWheel() == -1.0f);
        os.Frame();
        CHECK(Input::MouseWheel() == 0.0f && Input::MouseWheelX() == 0.0f);   // one frame only
        // An OS set to natural scrolling: the event's wheel is "up = +y" and wheelFlipped says the OS wants it reversed;
        // Input gets the OS's own direction (both axes), as the player always did.
        Event n; n.type = EventType::MouseWheel; n.wheelY = 1.0f; n.wheelX = 0.5f; n.wheelFlipped = true;
        os.events.push_back(n); os.Frame();
        CHECK(Input::MouseWheel() == -1.0f && Input::MouseWheelX() == -0.5f);
    }

    std::printf("[case] mouse motion and relative (locked) mode\n");
    {
        Reset();
        FakeWindows os;
        os.Move(110, 100); os.Frame();
        os.Move(130, 90); os.Frame();
        CHECK(Input::MouseDelta().x == 20.0f && Input::MouseDelta().y == -10.0f && Input::MousePosition().x == 130.0f);
        os.relative = true; os.lastX = 200; os.lastY = 150; os.virtualMouse = Input::MousePosition();
        os.Frame();
        os.Move(212, 143); os.Move(200, 150);   // a move away from the centre, then our own re-centring (no motion)
        os.Frame();
        CHECK(Input::MouseDelta().x == 12.0f && Input::MouseDelta().y == -7.0f);
        CHECK(InputActions::Vector("Look").x > 0.0f);
        os.Move(195, 150); os.Move(200, 150); os.Move(190, 160); os.Frame();   // two moves in one frame add up
        CHECK(Input::MouseDelta().x == -15.0f && Input::MouseDelta().y == 10.0f);
        // Unfocused (the pointer passes over the locked game in the background): no look.
        os.focused = false;
        os.Move(240, 150); os.Frame();
        CHECK(Input::MouseDelta().x == 0.0f && Input::MouseDelta().y == 0.0f);
    }

    std::printf("[case] focus loss releases everything (alt-tab)\n");
    {
        Reset();
        FakeWindows os;
        os.Down(kW); os.Down(kLShift); os.Button(kbm::kWmLButtonDown); os.Button(kbm::kWmXButtonDown, 1); os.Frame();
        CHECK(InputActions::Get("Sprint") && InputActions::Get("Fire") && InputActions::Vector("Move").y > 0.99f && Input::GetMouseButton(3));
        // Alt goes down in the game, Tab switches program: the Alt, W and Shift key-ups go to the other program.
        os.KeyMsg(kbm::kWmSysKeyDown, kLAlt);
        os.LoseFocus();
        CHECK(!os.held.AnyHeld());
        int ups = 0, buttonUps = 0;
        for (const Event& e : os.events) { if (e.type == EventType::KeyUp) ++ups; if (e.type == EventType::MouseButtonUp) ++buttonUps; }
        CHECK(ups == 3 && buttonUps == 2);   // W, Shift, Alt; left, side button 1: once each, though two messages released
        os.Frame();
        CHECK(!InputActions::Get("Sprint") && !InputActions::Get("Fire") && InputActions::Vector("Move").y == 0.0f);
        CHECK(InputActions::Up("Sprint") && InputActions::Up("Fire") && Input::GetKeyUp('w') && Input::GetMouseButtonUp(3));
        CHECK(!Input::AnyKey() && !Input::GetKey(Input::KeyAlt) && !Input::GetMouseButton(0));
        for (int i = 0; i < 3; ++i) { os.Frame(); CHECK(!Input::AnyKey() && !InputActions::Get("Jump")); }   // nothing comes back
        // Back in the game with W still physically down: its next auto-repeat (bit 30 set) is a fresh press.
        os.focused = true;
        os.KeyMsg(kbm::kWmKeyDown, kW, false, true);
        CHECK(!os.events.back().repeat);
        os.Frame();
        CHECK(Input::GetKeyDown('w') && InputActions::Vector("Move").y > 0.99f);
    }

    std::printf("[case] text input stays apart from key actions\n");
    {
        Reset();
        FakeWindows os;
        os.Char("w"); os.Char("\xC3\xA9"); os.Frame();   // typed text alone presses no key
        CHECK(Input::TypedText() == "w\xC3\xA9" && !Input::GetKey('w') && InputActions::Vector("Move").y == 0.0f);
        // A focused text field: the key still reaches the field (raw GetKey) but not the game's actions.
        Input::SetTextFocused(true);
        os.Down(kW); os.Char("w"); os.Down(kSpace); os.Char(" "); os.Frame();
        CHECK(Input::TypedText() == "w " && Input::GetKey('w') && !Input::GetKeyGame('w'));
        CHECK(InputActions::Vector("Move").y == 0.0f && !InputActions::Get("Jump"));
        os.Down(kEsc); os.Frame();
        CHECK(Input::GetKeyGame((char)27));   // Escape still comes through (it closes the field)
        os.Up(kEsc); os.Up(kW); os.Up(kSpace);
        Input::SetTextFocused(false);
        os.Frame();
        CHECK(Input::TypedText().empty() && !Input::AnyKey());
    }

    std::printf("[case] editor Game view buttons (shared rule)\n");
    {
        unsigned from = 0;
        CHECK(GameViewButtons(1u, 1u, false, from) == 0u);           // pressed outside the game: not the game's
        CHECK(GameViewButtons(1u, 0u, true, from) == 0u);            // moved onto the game while held: still not
        CHECK(GameViewButtons(0u, 0u, true, from) == 0u);
        CHECK(GameViewButtons(0x18u, 0x18u, true, from) == 0x18u);   // both side buttons pressed on the game
        CHECK(GameViewButtons(0x18u, 0u, false, from) == 0x18u);     // dragged out: kept until let go
        CHECK(GameViewButtons(0x08u, 0u, false, from) == 0x08u);     // X2 let go
        CHECK(GameViewButtons(0u, 0u, true, from) == 0u && from == 0u);
        CHECK(GameViewButtons(0x05u, 0x05u, true, from) == 0x05u);   // left and middle at once
    }

    std::printf("[case] a key held across a scene reload\n");
    {
        Reset();
        namespace fs = std::filesystem;
        const std::string path = (fs::temp_directory_path() / "okay_input_kbm_reload.okayscene").string();
        {
            Scene s("Level");
            auto* lp = s.CreateGameObject("Player")->AddComponent<LocalPlayerInput>();
            lp->device = LocalPlayerInput::Device::Keyboard;
            CHECK(SceneSerializer::SaveToFile(s, path));
        }
        Scene scene("Level");
        CHECK(SceneSerializer::LoadFromFile(scene, path));
        scene.Start();
        FakeWindows os;
        os.Down(kW); os.Down(kSpace); os.Frame(); scene.Update(1.0f / 60.0f);
        os.Frame(); scene.Update(1.0f / 60.0f);
        auto player = [&scene]() -> LocalPlayerInput* {
            GameObject* go = scene.Find("Player");
            return go ? go->GetComponent<LocalPlayerInput>() : nullptr;
        };
        CHECK(player() && player()->Set() && player()->Set()->Held("Jump"));
        // The game reloads its level (the frame order of player/PlayerRun.cpp: feed, tick, then the scene, which applies the load).
        scene.CreateGameObject("MadeAtRunTime");   // gone after the reload: proves the scene was really replaced
        scene.RequestLoad(path);
        os.Frame(); scene.Update(1.0f / 60.0f);
        CHECK(!scene.HasPendingLoad() && scene.Find("MadeAtRunTime") == nullptr);
        os.Frame(); scene.Update(1.0f / 60.0f);   // the new scene's components start
        os.Frame(); scene.Update(1.0f / 60.0f);
        CHECK(player() != nullptr);
        CHECK(Input::GetKey(' ') && !Input::GetKeyDown(' ') && Input::GetKey('w'));   // still held, no second press
        CHECK(InputActions::Get("Jump") && !InputActions::Down("Jump") && InputActions::Vector("Move").y > 0.99f);
        ActionSet* set = player() ? player()->Set() : nullptr;
        CHECK(set && set->Held("Jump") && !set->Pressed("Jump") && set->Vector("Move").y > 0.99f);
        os.Up(kSpace); os.Up(kW); os.Frame(); scene.Update(1.0f / 60.0f);
        set = player() ? player()->Set() : nullptr;
        CHECK(!Input::GetKey(' ') && InputActions::Up("Jump") && set && set->Released("Jump") && !set->Held("Jump"));
        std::error_code ec;
        fs::remove(path, ec);
    }

    TEST_MAIN_RESULT();
}
