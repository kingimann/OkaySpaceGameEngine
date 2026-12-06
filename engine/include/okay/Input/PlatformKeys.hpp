#pragma once
// Physical keys the char-based keyboard feed does not cover: function keys, the
// navigation block, Tab, the left / right modifiers, punctuation, the numpad and the
// lock keys. They are read by physical position through okay::platform, so they are
// the same on every keyboard layout and on either backend. (Replaces the
// SDL-scancode version of this header.)
//
// The decisions here can run in OkayScript in an engine built with it (OKAY_OKAYSCRIPT_INPUT, chosen at start:
// okayscript/engine/input/input.okay); their C++ versions are in InputLogic.hpp (docs/status/okayscript_migration.md).
#include "okay/Input/Input.hpp"
#include "okay/Input/InputLogic.hpp"
#include "okay/Platform/Platform.hpp"
#include <vector>

namespace okay {

// InputLogic.hpp writes the key numbers out (it includes no engine header): they must be these.
namespace inputlogic {
static_assert(hid::A == (int)platform::Key::A && hid::N1 == (int)platform::Key::N1 && hid::N0 == (int)platform::Key::N0 &&
              hid::Return == (int)platform::Key::Return && hid::Escape == (int)platform::Key::Escape &&
              hid::Backspace == (int)platform::Key::Backspace && hid::Tab == (int)platform::Key::Tab &&
              hid::Space == (int)platform::Key::Space && hid::Minus == (int)platform::Key::Minus &&
              hid::Equals == (int)platform::Key::Equals && hid::LeftBracket == (int)platform::Key::LeftBracket &&
              hid::RightBracket == (int)platform::Key::RightBracket && hid::Backslash == (int)platform::Key::Backslash &&
              hid::Semicolon == (int)platform::Key::Semicolon && hid::Apostrophe == (int)platform::Key::Apostrophe &&
              hid::Grave == (int)platform::Key::Grave && hid::Comma == (int)platform::Key::Comma &&
              hid::Period == (int)platform::Key::Period && hid::Slash == (int)platform::Key::Slash &&
              hid::CapsLock == (int)platform::Key::CapsLock && hid::F1 == (int)platform::Key::F1 &&
              (int)platform::Key::F12 == hid::F1 + 11 && hid::PrintScreen == (int)platform::Key::PrintScreen &&
              hid::ScrollLock == (int)platform::Key::ScrollLock && hid::Pause == (int)platform::Key::Pause &&
              hid::Insert == (int)platform::Key::Insert && hid::Home == (int)platform::Key::Home &&
              hid::PageUp == (int)platform::Key::PageUp && hid::Delete == (int)platform::Key::Delete &&
              hid::End == (int)platform::Key::End && hid::PageDown == (int)platform::Key::PageDown &&
              hid::Right == (int)platform::Key::Right && hid::Left == (int)platform::Key::Left &&
              hid::Down == (int)platform::Key::Down && hid::Up == (int)platform::Key::Up &&
              hid::NumLock == (int)platform::Key::NumLock && hid::KpDivide == (int)platform::Key::KpDivide &&
              hid::KpMultiply == (int)platform::Key::KpMultiply && hid::KpMinus == (int)platform::Key::KpMinus &&
              hid::KpPlus == (int)platform::Key::KpPlus && hid::KpEnter == (int)platform::Key::KpEnter &&
              hid::Kp1 == (int)platform::Key::Kp1 && (int)platform::Key::Kp9 == hid::Kp1 + 8 &&
              hid::Kp0 == (int)platform::Key::Kp0 && hid::KpPeriod == (int)platform::Key::KpPeriod &&
              hid::Application == (int)platform::Key::Application && hid::LCtrl == (int)platform::Key::LCtrl &&
              hid::LShift == (int)platform::Key::LShift && hid::LAlt == (int)platform::Key::LAlt &&
              hid::LGui == (int)platform::Key::LGui && hid::RCtrl == (int)platform::Key::RCtrl &&
              hid::RShift == (int)platform::Key::RShift && hid::RAlt == (int)platform::Key::RAlt &&
              hid::RGui == (int)platform::Key::RGui,
              "InputLogic.hpp's key numbers differ from okay::platform::Key");
static_assert((char)ch::Up == Input::KeyUp && (char)ch::Down == Input::KeyDown && (char)ch::Left == Input::KeyLeft &&
              (char)ch::Right == Input::KeyRight && (char)ch::Shift == Input::KeyShift && (char)ch::Ctrl == Input::KeyCtrl &&
              (char)ch::Cmd == Input::KeyCmd && (char)ch::F1 == Input::KeyF(1) && (char)(ch::F1 + 11) == Input::KeyF(12) &&
              (char)ch::Kp0 == Input::KeyKp(0) && (char)(ch::Kp0 + 9) == Input::KeyKp(9) &&
              (char)ch::Insert == Input::KeyInsert && (char)ch::Delete == Input::KeyDelete && (char)ch::Home == Input::KeyHome &&
              (char)ch::End == Input::KeyEnd && (char)ch::PageUp == Input::KeyPageUp && (char)ch::PageDown == Input::KeyPageDown &&
              (char)ch::LShift == Input::KeyLShift && (char)ch::RShift == Input::KeyRShift && (char)ch::LCtrl == Input::KeyLCtrl &&
              (char)ch::RCtrl == Input::KeyRCtrl && (char)ch::LAlt == Input::KeyLAlt && (char)ch::RAlt == Input::KeyRAlt &&
              (char)ch::KpDivide == Input::KeyKpDivide && (char)ch::KpMultiply == Input::KeyKpMultiply &&
              (char)ch::KpMinus == Input::KeyKpMinus && (char)ch::KpPlus == Input::KeyKpPlus &&
              (char)ch::KpEnter == Input::KeyKpEnter && (char)ch::KpPeriod == Input::KeyKpPeriod &&
              (char)ch::CapsLock == Input::KeyCapsLock && (char)ch::PrintScreen == Input::KeyPrintScreen &&
              (char)ch::ScrollLock == Input::KeyScrollLock && (char)ch::Pause == Input::KeyPause &&
              (char)ch::NumLock == Input::KeyNumLock && (char)ch::Menu == Input::KeyMenu,
              "InputLogic.hpp's key chars differ from okay::Input's");
static_assert(MouseLeft == platform::MouseLeft && MouseMiddle == platform::MouseMiddle && MouseRight == platform::MouseRight &&
              MouseX1 == platform::MouseX1 && MouseX2 == platform::MouseX2, "InputLogic.hpp's mouse buttons differ from okay::platform's");
} // namespace inputlogic

/// The key a letter or digit is on. `found` is what the layout reported for that character
/// (Backend::KeyForChar). Layouts with no Latin letters (Russian, Greek, Arabic, Hebrew...)
/// report "unknown" for 'w', which used to leave W A S D dead; then the key at that letter's
/// place on a US keyboard is used instead, so the game stays playable. Latin layouts (AZERTY,
/// QWERTZ, Dvorak) are unchanged: the key labelled W is still W, unless the player turned on
/// Input::SetKeysByPosition (then every letter and digit is read at its US key position).
inline platform::Key KeyForLetter(platform::Key found, char c) {
    // "by position" (Input::SetKeysByPosition): always the US place
    return (platform::Key)inputlogic::KeyForLetter((int)found, c, Input::KeysByPosition());
}
inline platform::Key KeyForLetter(platform::Backend& pb, char c) { return KeyForLetter(pb.KeyForChar(c), c); }

/// The characters Input.FeedKeys uses for platform key `k`, for Input::FeedKeyTap: the letter
/// or digit on that key, Space, Enter, Escape, Backspace, and an arrow key as itself (Input::FeedKeys
/// adds its W A S D letter for the raw reads, as for a held arrow). `charKey(c)` gives the key for a character
/// (KeyForLetter on the backend). Empty when the key means nothing to the game.
template <class CharKey>
inline void TapCharsForKey(platform::Key k, CharKey charKey, std::vector<char>& out) {
    char chars[inputlogic::kMaxChars];
    auto key = [&charKey](char c) { return (int)charKey(c); };
    const int n = inputlogic::TapChars((int)k, key, chars);
    out.insert(out.end(), chars, chars + n);
}

/// Add the characters Input::FeedKeys takes for the main keys held right now: letters and digits by the layout
/// (`charKey(c)`, normally KeyForLetter on the backend), Space, Shift, Ctrl, Command (Gui), Backspace, Enter, the
/// arrows as themselves and as W A S D, and Escape when `escape` is true (the caller decides: the player feeds the
/// held key, the editor its own release rule). `held(key)` says whether a physical key is down. The one copy used
/// by the player and the editor's Play (and their tests, with faked keys). Extended keys: AppendExtendedKeys.
template <class Held, class CharKey>
inline void AppendHeldMainKeys(Held held, CharKey charKey, bool escape, std::vector<char>& down) {
    // Arrows are fed as themselves; Input::FeedKeys adds W A S D for the raw reads (and not for bindings).
    char chars[inputlogic::kMaxChars];
    auto isHeld = [&held](int k) { return (bool)held((platform::Key)k); };
    auto key = [&charKey](char c) { return (int)charKey(c); };
    const int n = inputlogic::HeldMainKeys(isHeld, key, escape, chars);
    down.insert(down.end(), chars, chars + n);
}
/// The same on a backend: held keys from Backend::IsKeyDown, letters by KeyForLetter, Escape when it is held.
inline void AppendHeldMainKeys(platform::Backend& pb, std::vector<char>& down) {
    AppendHeldMainKeys([&pb](platform::Key k) { return pb.IsKeyDown(k); }, [&pb](char c) { return KeyForLetter(pb, c); },
                       pb.IsKeyDown(platform::Key::Escape), down);
}

/// Add every held extended key to `down` (the vector given to Input::FeedKeys): F1-F12, Tab, the navigation block,
/// left / right modifiers, punctuation (as its US character: the key right of P is '[' on every layout), the numpad
/// (digits and signs with codes of their own; numpad Enter as itself, and as Enter through AppendHeldMainKeys), Caps
/// Lock, Print Screen, Scroll Lock, Pause, Num Lock and Menu. `held(key)` says whether a physical key is down.
/// The generic Shift / Ctrl / Alt codes are derived by Input::FeedKeys from the left / right ones.
template <class Held>
inline void AppendExtendedKeys(Held held, std::vector<char>& down) {
    char chars[inputlogic::kMaxChars];
    auto isHeld = [&held](int k) { return (bool)held((platform::Key)k); };
    const int n = inputlogic::ExtendedKeys(isHeld, chars);
    down.insert(down.end(), chars, chars + n);
}
/// The same on a backend (Backend::IsKeyDown).
inline void AppendExtendedKeys(platform::Backend& pb, std::vector<char>& down) {
    AppendExtendedKeys([&pb](platform::Key k) { return pb.IsKeyDown(k); }, down);
}

/// The Input::FeedMouse button mask (bit 0 left, 1 right, 2 middle, 3 and 4 the side buttons) for a platform mouse
/// mask (Backend::MouseState / RelativeMouseState: MouseMask bits).
inline unsigned InputMouseMask(uint32_t platformMask) { return inputlogic::MouseMask(platformMask); }
/// The Input mouse button (0..4) of a platform MouseButton (an event's `button`), or -1.
inline int InputMouseButton(int platformButton) { return inputlogic::MouseButton(platformButton); }

/// Feed one MouseWheel event to Input: both axes (the sideways wheel too), in the operating system's own scrolling
/// direction (an OS set to "natural" scrolling gets its flipped wheel back, as the game's UI expects): what player/main.cpp
/// feeds (it keeps its own two calls, which tests/test_input_wiring.cpp checks by text), used by the editor's Play.
inline void FeedMouseWheelEvent(const platform::Event& e) {
    if (e.type != platform::EventType::MouseWheel) return;
    Input::FeedMouseWheel(e.wheelFlipped ? -e.wheelY : e.wheelY);
    Input::FeedMouseWheelX(e.wheelFlipped ? -e.wheelX : e.wheelX);
}

/// The mouse buttons a game shown inside a bigger window gets (the editor's Game view), as Input::FeedMouse bits (0 left,
/// 1 right, 2 middle, 3 and 4 the side buttons). A button counts only when it went down over the game, and then stays
/// held until it is let go, even if the pointer leaves the view: clicking Stop or the Inspector during Play does not also
/// click in the game, and a drag begun in the game keeps its button. `down` = held now, `pressed` = went down this frame,
/// `fromGame` = the state kept between frames (start at 0).
inline unsigned GameViewButtons(unsigned down, unsigned pressed, bool overGame, unsigned& fromGame) {
    return inputlogic::GameViewButtons(down, pressed, overGame, fromGame);   // a button let go forgets where it began
}

} // namespace okay
