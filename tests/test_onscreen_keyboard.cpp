// The on-screen keyboard (shared/OnScreenKeyboard.hpp), headless: the key rows (shared with the editor's phone keyboard), the
// controller's moves over the keys (nearest key up and down, wrapping), typing, Delete (whole UTF-8 characters), Shift (one
// capital, twice for caps), the symbols set, the length cap, Done / Start / B, and where the keys go on a panel.
#include "test_framework.hpp"
#include "OnScreenKeyboard.hpp"

#include <string>

namespace K = okaykb;

namespace {
K::PadInput Press(const std::string& w) {
    K::PadInput in;
    in.up = w == "up"; in.down = w == "down"; in.left = w == "left"; in.right = w == "right";
    in.accept = w == "a"; in.back = w == "b"; in.backspace = w == "x"; in.space = w == "y"; in.shift = w == "lb"; in.done = w == "start";
    return in;
}
std::string FocusedLabel(const K::PadKeyboard& kb) { const K::PadKey* k = kb.Focused(); return k ? k->label : std::string(); }
}  // namespace

int main() {
    RUN_SUITE("key rows");
    CHECK(std::string(K::KeyRowChars(false, 0)) == "qwertyuiop" && std::string(K::KeyRowChars(false, 2)) == "zxcvbnm");
    CHECK(std::string(K::KeyRowChars(true, 0)) == "1234567890" && std::string(K::KeyRowChars(true, 3)).empty());
    {
        const auto rows = K::PadRows(false, false);
        CHECK(rows.size() == 5);
        CHECK(rows[0].size() == 10 && rows[1].size() == 10 && rows[2].size() == 9 && rows[3].size() == 9 && rows[4].size() == 3);
        for (const auto& r : rows) {   // every row fits the 10-key grid, keys in order, never overlapping
            float x = 0.0f;
            for (const K::PadKey& k : r) { CHECK(k.x >= x - 1e-4f && k.w > 0.0f); x = k.x + k.w; }
            CHECK(x <= K::kPadRowUnits + 1e-4f);
        }
        CHECK(rows[3].front().kind == K::KeyKind::Shift && rows[3].back().kind == K::KeyKind::Backspace);
        CHECK(rows[4][0].kind == K::KeyKind::Symbols && rows[4][1].kind == K::KeyKind::Space && rows[4][2].kind == K::KeyKind::Enter && rows[4][2].label == "Done");
        const auto caps = K::PadRows(true, false);
        CHECK(caps[1][0].text == "Q" && caps[0][0].text == "1");
        const auto sym = K::PadRows(false, true);
        CHECK(sym[1][0].text == "-" && sym[4][0].label == "ABC" && sym[3][1].text == ".");
    }

    RUN_SUITE("moving and typing");
    K::PadKeyboard kb;
    CHECK(!kb.IsOpen() && kb.Step(Press("a")) == K::PadResult::None);
    kb.Open("", 0, "Message");
    CHECK(kb.IsOpen() && kb.Title() == "Message" && FocusedLabel(kb) == "q");
    CHECK(kb.Step(Press("a")) == K::PadResult::Typed && kb.Text() == "q");
    kb.Step(Press("right")); kb.Step(Press("right")); CHECK(FocusedLabel(kb) == "e");
    kb.Step(Press("left")); kb.Step(Press("left")); kb.Step(Press("left")); CHECK(FocusedLabel(kb) == "p");   // wraps
    kb.Step(Press("down")); CHECK(FocusedLabel(kb) == "l");    // the nearest key under p's middle
    kb.Step(Press("down")); CHECK(FocusedLabel(kb) == "Delete");
    kb.Step(Press("down")); CHECK(FocusedLabel(kb) == "Done");
    kb.Step(Press("down")); CHECK(kb.Row() == 0 && FocusedLabel(kb) == "9");   // wraps to the top, still under Done
    kb.Step(Press("up")); CHECK(FocusedLabel(kb) == "Done");
    kb.Step(Press("left")); CHECK(FocusedLabel(kb) == "Space");
    CHECK(kb.Step(Press("a")) == K::PadResult::Typed && kb.Text() == "q ");
    CHECK(kb.Step(Press("x")) == K::PadResult::Typed && kb.Text() == "q");     // X deletes
    CHECK(kb.Step(Press("y")) == K::PadResult::Typed && kb.Text() == "q ");    // Y is a space
    kb.Step(Press("x"));

    RUN_SUITE("shift, caps and symbols");
    kb.FocusKey(1, 1);   // w
    CHECK(kb.Step(Press("lb")) == K::PadResult::Moved && kb.ShiftOn() && FocusedLabel(kb) == "W");
    kb.Step(Press("a")); CHECK(kb.Text() == "qW" && !kb.ShiftOn() && FocusedLabel(kb) == "w");   // one capital
    kb.Step(Press("lb")); kb.Step(Press("lb")); CHECK(kb.CapsLock());
    kb.Step(Press("a")); kb.Step(Press("a")); CHECK(kb.Text() == "qWWW" && kb.CapsLock());
    kb.Step(Press("lb")); CHECK(!kb.ShiftOn() && !kb.CapsLock());
    kb.FocusKey(4, 0); CHECK(kb.Press() == K::PadResult::Moved && kb.Symbols() && FocusedLabel(kb) == "ABC");
    kb.FocusKey(1, 8); kb.Press(); CHECK(kb.Text() == "qWWW@");
    kb.FocusKey(4, 0); kb.Press(); CHECK(!kb.Symbols());

    RUN_SUITE("delete, the cap, done and cancel");
    kb.Type("\xC3\xA9");   // é: two bytes
    CHECK(kb.Text() == "qWWW@\xC3\xA9");
    CHECK(kb.Backspace() && kb.Text() == "qWWW@");   // the whole character goes
    CHECK(K::LastCharBytes("a\xE2\x82\xAC") == 3 && K::LastCharBytes("") == 0);
    CHECK(kb.Step(Press("start")) == K::PadResult::Accepted && !kb.IsOpen() && kb.Text() == "qWWW@");
    kb.Open("abc", 4);
    CHECK(kb.Type("d") && !kb.Type("e") && kb.Text() == "abcd");
    CHECK(kb.Step(Press("b")) == K::PadResult::Cancelled && !kb.IsOpen());
    kb.Open("long text", 4); CHECK(kb.Text() == "long");
    kb.FocusKey(4, 2); CHECK(kb.Press() == K::PadResult::Accepted);   // Done
    kb.Open(""); CHECK(!kb.Backspace() && kb.Step(Press("x")) == K::PadResult::None);

    RUN_SUITE("where the keys go");
    {
        const K::KbBox panel{100, 500, 1400, 560};
        const auto rows = K::PadRows(false, false);
        const K::PadKeyboardLayout lo = K::LayoutPadKeyboard(panel, rows, 40, 60);
        CHECK(lo.keys.size() == rows.size());
        CHECK(lo.field.y >= lo.title.B() && lo.field.h == 60);
        for (std::size_t r = 0; r < lo.keys.size(); ++r) {
            CHECK(lo.keys[r].size() == rows[r].size());
            for (std::size_t c = 0; c < lo.keys[r].size(); ++c) {
                const K::KbBox& b = lo.keys[r][c];
                CHECK(b.x >= panel.x && b.R() <= panel.R() + 0.5f && b.y >= lo.field.B() && b.B() <= panel.B() + 0.5f);
                if (c) CHECK(b.x >= lo.keys[r][c - 1].R());   // no overlap
            }
        }
        CHECK(lo.keys[4][1].w > lo.keys[1][0].w * 4.0f);   // Space is wide
        CHECK(lo.keys[1][0].w <= lo.keyH * 1.6f + 0.5f);    // keys never much wider than tall
    }
    TEST_MAIN_RESULT();
}
