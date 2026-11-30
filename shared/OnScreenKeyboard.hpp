#pragma once
// The on-screen keyboard: the one set of key rows and key kinds every program uses, and the controller's keyboard built on
// them. The editor's device emulator draws the phone keyboard from these rows (editor/DeviceEmulatorModel.cpp
// LayoutKeyboard); OkayConsole types messages, searches and friend names with PadKeyboard, moving over the keys with the
// D-pad or stick, and the launcher can use the same model (it has no UI library in it). No drawing here: the model, the
// moves and where each key goes (a box per key on a rectangle of any size). Tests: tests/test_onscreen_keyboard.cpp.
//
// The controller's keyboard: four rows of characters and a bottom row on a grid ten keys wide:
//   1 2 3 4 5 6 7 8 9 0
//   q w e r t y u i o p
//    a s d f g h j k l
//   Shift z x c v b n m Delete
//   &123   Space            Done
// "&123" swaps the letters for symbols (and back with "ABC"). Up / down go to the key of the next row nearest under the
// focused key's middle; left / right step along the row and wrap. A types the focused key, X deletes, Y types a space,
// LB / the left stick press is Shift, Start is Done, B cancels. Shift gives one capital; pressed twice it stays on (caps).
// Written from plain grid arithmetic and the UTF-8 encoding rules (Unicode chapter 3); the layout is the common QWERTY
// order. Our own code, no other keyboard's code or artwork.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace okaykb {

/// What a key does.
enum class KeyKind : unsigned char { Char, Shift, Backspace, Space, Enter, Symbols, Hide };

/// The three character rows of the phone keyboard (row 0..2): letters, or digits and symbols. "" past the last row.
inline const char* KeyRowChars(bool symbols, int row) {
    static const char* const kLetters[3] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
    static const char* const kSymbols[3] = {"1234567890", "-/:;()$&@", ".,?!'\"#"};
    if (row < 0 || row > 2) return "";
    return symbols ? kSymbols[row] : kLetters[row];
}

// ---- The controller's keyboard -----------------------------------------------------------------------------------------

/// One key of the controller's keyboard: what it does, what it types (Char), its words, and where it sits in its row in
/// key widths (the rows are 10 wide).
struct PadKey { KeyKind kind = KeyKind::Char; std::string text, label; float x = 0.0f, w = 1.0f; };

constexpr float kPadRowUnits = 10.0f;
constexpr int kPadRows = 5;

/// The keys, row by row (always 5 rows). `shift` gives capitals, `symbols` the digits-and-symbols set.
inline std::vector<std::vector<PadKey>> PadRows(bool shift, bool symbols) {
    std::vector<std::vector<PadKey>> rows((std::size_t)kPadRows);
    auto chars = [&](int r, const char* s, float x0) {
        for (int i = 0; s[i]; ++i) {
            char c = s[i];
            if (shift && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            PadKey k; k.text = std::string(1, c); k.label = k.text; k.x = x0 + (float)i; k.w = 1.0f;
            rows[(std::size_t)r].push_back(k);
        }
    };
    auto special = [&](int r, KeyKind kind, const char* label, float x, float w, const char* text = "") {
        PadKey k; k.kind = kind; k.label = label; k.text = text; k.x = x; k.w = w;
        rows[(std::size_t)r].push_back(k);
    };
    chars(0, "1234567890", 0.0f);
    if (!symbols) {
        chars(1, KeyRowChars(false, 0), 0.0f);
        chars(2, KeyRowChars(false, 1), 0.5f);
        special(3, KeyKind::Shift, "Shift", 0.0f, 1.5f);
        chars(3, KeyRowChars(false, 2), 1.5f);
    } else {
        chars(1, KeyRowChars(true, 1), 0.5f);   // - / : ; ( ) $ & @
        chars(2, "_+=*%<>[]", 0.5f);
        special(3, KeyKind::Shift, "Shift", 0.0f, 1.5f);
        chars(3, KeyRowChars(true, 2), 1.5f);   // . , ? ! ' " #
    }
    special(3, KeyKind::Backspace, "Delete", 8.5f, 1.5f);
    special(4, KeyKind::Symbols, symbols ? "ABC" : "&123", 0.0f, 2.0f);
    special(4, KeyKind::Space, "Space", 2.0f, 5.0f, " ");
    special(4, KeyKind::Enter, "Done", 7.0f, 3.0f);
    return rows;
}

/// The bytes of the last character of a UTF-8 string (1 for ASCII; 0 for "").
inline std::size_t LastCharBytes(const std::string& s) {
    if (s.empty()) return 0;
    std::size_t n = 1;
    while (n < s.size() && n < 4 && ((unsigned char)s[s.size() - n] & 0xC0) == 0x80) ++n;
    return n;
}

/// This frame's presses for the keyboard (edges and repeats; from the pad and the physical keyboard).
struct PadInput {
    bool up = false, down = false, left = false, right = false;
    bool accept = false;     ///< A (or Enter on the focused key)
    bool back = false;       ///< B: cancel
    bool backspace = false;  ///< X
    bool space = false;      ///< Y
    bool shift = false;      ///< LB / left stick press
    bool done = false;       ///< Start
    bool Any() const { return up || down || left || right || accept || back || backspace || space || shift || done; }
};
enum class PadResult { None, Moved, Typed, Accepted, Cancelled };

class PadKeyboard {
public:
    /// Open over `text` (the field's value so far). `maxBytes` caps what can be typed (0 = no cap). The focus starts on "q".
    void Open(std::string text = {}, std::size_t maxBytes = 0, std::string title = {}) {
        open_ = true; text_ = std::move(text); max_ = maxBytes; title_ = std::move(title);
        shift_ = caps_ = symbols_ = false; row_ = 1; col_ = 0;
        if (max_ && text_.size() > max_) text_.resize(max_);
        Rebuild();
    }
    void Close() { open_ = false; }
    bool IsOpen() const { return open_; }
    const std::string& Text() const { return text_; }
    const std::string& Title() const { return title_; }
    bool ShiftOn() const { return shift_ || caps_; }
    bool CapsLock() const { return caps_; }
    bool Symbols() const { return symbols_; }
    int Row() const { return row_; }
    int Col() const { return col_; }
    const std::vector<std::vector<PadKey>>& Rows() const { return rows_; }
    const PadKey* Focused() const {
        if (row_ < 0 || row_ >= (int)rows_.size() || col_ < 0 || col_ >= (int)rows_[(std::size_t)row_].size()) return nullptr;
        return &rows_[(std::size_t)row_][(std::size_t)col_];
    }
    /// Put the focus on a key (the mouse hovering it).
    void FocusKey(int row, int col) {
        if (row >= 0 && row < (int)rows_.size() && col >= 0 && col < (int)rows_[(std::size_t)row].size()) { row_ = row; col_ = col; }
    }

    /// Type text (a key, or what the physical keyboard typed). False when the cap stops it.
    bool Type(const std::string& s) {
        if (s.empty() || (max_ && text_.size() + s.size() > max_)) return false;
        text_ += s;
        return true;
    }
    /// Delete the last character (a whole UTF-8 sequence). False when there was nothing.
    bool Backspace() {
        const std::size_t n = LastCharBytes(text_);
        if (!n) return false;
        text_.resize(text_.size() - n);
        return true;
    }

    /// One frame of presses.
    PadResult Step(const PadInput& in) {
        if (!open_ || !in.Any()) return PadResult::None;
        if (in.back) { open_ = false; return PadResult::Cancelled; }
        if (in.done) { open_ = false; return PadResult::Accepted; }
        if (in.backspace) return Backspace() ? PadResult::Typed : PadResult::None;
        if (in.space) return Type(" ") ? PadResult::Typed : PadResult::None;
        if (in.shift) { PressShift(); return PadResult::Moved; }
        if (in.accept) return Press();
        if (in.up || in.down) { MoveRow(in.down ? 1 : -1); return PadResult::Moved; }
        if (in.left || in.right) {
            const int n = (int)rows_[(std::size_t)row_].size();
            col_ = (col_ + (in.right ? 1 : -1) + n) % n;
            return PadResult::Moved;
        }
        return PadResult::None;
    }
    /// What A does on the focused key (also a mouse click after FocusKey).
    PadResult Press() {
        const PadKey* k = Focused();
        if (!k) return PadResult::None;
        switch (k->kind) {
            case KeyKind::Char: {
                const bool ok = Type(k->text);
                if (ok && shift_ && !caps_) { shift_ = false; Rebuild(); }   // one capital
                return ok ? PadResult::Typed : PadResult::None;
            }
            case KeyKind::Space: return Type(" ") ? PadResult::Typed : PadResult::None;
            case KeyKind::Backspace: return Backspace() ? PadResult::Typed : PadResult::None;
            case KeyKind::Shift: PressShift(); return PadResult::Moved;
            case KeyKind::Symbols: symbols_ = !symbols_; Rebuild(); return PadResult::Moved;
            case KeyKind::Enter: open_ = false; return PadResult::Accepted;
            case KeyKind::Hide: open_ = false; return PadResult::Cancelled;
        }
        return PadResult::None;
    }

private:
    void PressShift() {
        if (caps_) { caps_ = false; shift_ = false; }
        else if (shift_) { caps_ = true; }
        else shift_ = true;
        Rebuild();
    }
    void Rebuild() {
        rows_ = PadRows(shift_ || caps_, symbols_);
        row_ = std::clamp(row_, 0, (int)rows_.size() - 1);
        col_ = std::clamp(col_, 0, (int)rows_[(std::size_t)row_].size() - 1);
    }
    // To the next row's key whose middle is nearest the focused key's middle (rows wrap top to bottom).
    void MoveRow(int d) {
        const PadKey* k = Focused();
        const float mid = k ? k->x + k->w * 0.5f : 0.0f;
        row_ = (row_ + d + (int)rows_.size()) % (int)rows_.size();
        const auto& r = rows_[(std::size_t)row_];
        int best = 0; float bestD = 1e9f;
        for (int i = 0; i < (int)r.size(); ++i) {
            const PadKey& c = r[(std::size_t)i];
            const float dd = mid < c.x ? c.x - mid : mid > c.x + c.w ? mid - (c.x + c.w) : 0.0f;   // 0 when the middle is over the key
            if (dd < bestD - 1e-4f) { bestD = dd; best = i; }
        }
        col_ = best;
    }

    bool open_ = false;
    std::string text_, title_;
    std::size_t max_ = 0;
    bool shift_ = false, caps_ = false, symbols_ = false;
    int row_ = 1, col_ = 0;
    std::vector<std::vector<PadKey>> rows_ = PadRows(false, false);
};

// ---- Where the keys go -------------------------------------------------------------------------------------------------

struct KbBox { float x = 0, y = 0, w = 0, h = 0; float R() const { return x + w; } float B() const { return y + h; } };
struct PadKeyboardLayout {
    KbBox panel;                          ///< everything
    KbBox title, field;                   ///< the heading and the text being typed
    std::vector<std::vector<KbBox>> keys; ///< one box per key, as PadKeyboard::Rows()
    float keyH = 0.0f, gap = 0.0f;
};
/// The keyboard on a panel at (x, y) w x h: a heading, the field, then the five rows, keys square-ish and centred.
inline PadKeyboardLayout LayoutPadKeyboard(const KbBox& panel, const std::vector<std::vector<PadKey>>& rows, float titleH, float fieldH) {
    PadKeyboardLayout lo;
    lo.panel = panel;
    const float pad = std::round(std::max(8.0f, panel.w * 0.025f));
    lo.title = {panel.x + pad, panel.y + pad, panel.w - 2 * pad, titleH};
    lo.field = {panel.x + pad, lo.title.B() + pad * 0.5f, panel.w - 2 * pad, fieldH};
    const float top = lo.field.B() + pad, availH = panel.B() - pad - top, availW = panel.w - 2 * pad;
    lo.gap = std::round(std::max(4.0f, availW * 0.008f));
    const float n = (float)std::max<std::size_t>(1, rows.size());
    lo.keyH = std::max(1.0f, std::floor((availH - lo.gap * (n - 1)) / n));
    const float unit = std::min(availW / kPadRowUnits, lo.keyH * 1.6f);   // keys never wider than 1.6 x their height
    const float x0 = panel.x + pad + (availW - unit * kPadRowUnits) * 0.5f;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        std::vector<KbBox> line;
        const float y = top + (float)r * (lo.keyH + lo.gap);
        for (const PadKey& k : rows[r])
            line.push_back({std::round(x0 + k.x * unit + lo.gap * 0.5f), y, std::round(k.w * unit - lo.gap), lo.keyH});
        lo.keys.push_back(line);
    }
    return lo;
}

}  // namespace okaykb
