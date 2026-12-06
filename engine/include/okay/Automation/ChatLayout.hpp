#pragma once
// The chat window's text layout, without any window code: a Markdown reply (chat::ParseMarkdown's blocks) laid out at a
// width into positioned runs (words, list markers, code lines, boxes, rules), with the code blocks' positions for their
// Copy buttons and where the text ends (the typing cursor). The editor's Connect to Claude window
// (editor/AutomationPanel.cpp) measures with its font and draws the runs; the tests measure with a fixed width per byte.
// Laid out once per message change, so drawing a long chat is a replay of runs, not a re-wrap.
//
// Written from the general greedy line-breaking method (fill a line word by word, break before the word that does not
// fit, cut a word longer than the line where it fits, never inside a UTF-8 sequence) and the block kinds of Chat.hpp.
// Our own code.
#include "okay/Automation/Chat.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace okay::automation::chat {

struct TextRun {
    enum class Kind : std::uint8_t {
        Text,       ///< a word (or the piece of one) in the text colour
        Bold,
        Italic,
        CodeSpan,   ///< `code` inside a line (drawn on a small dark box)
        Heading,    ///< a heading's word
        Marker,     ///< a numbered list's "3." (muted)
        Lang,       ///< a code block's language name (muted)
        CodeLine,   ///< one line of a code block
        QuoteBar,   ///< the bar left of a quote (a box: x, y, w, h)
        CodeBox,    ///< a code block's background (a box)
        Rule,       ///< a horizontal line (x, y, w)
        Dot,        ///< a bullet (centre x, y; radius w)
    };
    Kind kind = Kind::Text;
    float x = 0, y = 0, w = 0, h = 0;
    std::string text;
};

struct TextLayout {
    float width = 0;     ///< the width it was laid out at
    float height = 0;    ///< the height of all of it
    float usedW = 0;     ///< the widest line (a short question gets a narrow bubble)
    float endX = 0, endY = 0;   ///< where the text ends: the typing cursor goes there
    std::vector<TextRun> runs;
    struct Code { float y = 0, barH = 0; std::string text; std::string lang; };
    std::vector<Code> code;   ///< each code block: the top of its box, its top bar's height, its code
};

struct LayoutMetrics {
    std::function<float(const char* b, const char* e)> measure;   ///< the drawn width of a piece of text (already scaled)
    float lineHeight = 16.0f;   ///< one line of text (already scaled)
    float barHeight = 20.0f;    ///< a code block's top bar (its language and Copy button)
    float scale = 1.0f;         ///< the text size (gaps and indents grow with it)
};

namespace layoutdetail {
inline float W(const LayoutMetrics& m, const std::string& s, std::size_t b, std::size_t e) {
    return e <= b ? 0.0f : m.measure(s.data() + b, s.data() + e);
}
/// Step back to the first byte of a UTF-8 character (never below floor + 1).
inline std::size_t CharStart(const std::string& s, std::size_t cut, std::size_t floor) {
    while (cut > floor + 1 && cut < s.size() && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return cut;
}
/// The longest piece s[b, cut) with cut <= e that fits in `room`, at least one whole character.
inline std::size_t Fit(const LayoutMetrics& m, const std::string& s, std::size_t b, std::size_t e, float room) {
    std::size_t lo = b + 1, hi = e;
    while (lo < hi) {
        const std::size_t mid = (lo + hi + 1) / 2;
        if (W(m, s, b, mid) <= room) lo = mid; else hi = mid - 1;
    }
    std::size_t cut = CharStart(s, lo, b);
    if (cut <= b) {   // one character wider than the room: take it whole
        cut = b + 1;
        while (cut < e && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) ++cut;
    }
    return cut;
}
}  // namespace layoutdetail

/// Lay out `text` (Markdown) at `width`.
inline TextLayout LayoutMarkdown(const std::string& text, float width, const LayoutMetrics& m) {
    using namespace layoutdetail;
    using K = TextRun::Kind;
    TextLayout L;
    L.width = width;
    const float lh = m.lineHeight, fs = m.scale;
    const float gap = 4.0f * fs;
    const std::string space = " ";
    const float spaceW = std::max(1.0f, W(m, space, 0, 1));
    float y = 0.0f;
    auto push = [&](K kind, float x, float yy, float w, float h, std::string t = std::string()) {
        TextRun r;
        r.kind = kind; r.x = x; r.y = yy; r.w = w; r.h = h; r.text = std::move(t);
        L.runs.push_back(std::move(r));
    };
    // Words flow from x0 and wrap at the width; a hard line break ("\n" in a paragraph) starts a new line.
    auto flow = [&](const std::vector<Span>& spans, float x0, K base) {
        float x = x0;
        bool lineHasWord = false;
        for (const Span& sp : spans) {
            const K kind = sp.code ? K::CodeSpan : sp.bold ? (base == K::Heading ? K::Heading : K::Bold) : sp.italic ? K::Italic : base;
            const std::string& t = sp.text;
            std::size_t i = 0;
            while (i < t.size()) {
                if (t[i] == ' ' || t[i] == '\n') {
                    if (t[i] == '\n') { x = x0; y += lh; lineHasWord = false; }
                    else if (lineHasWord) x += spaceW;
                    ++i;
                    continue;
                }
                std::size_t e = i;
                while (e < t.size() && t[e] != ' ' && t[e] != '\n') ++e;
                if (lineHasWord && x + W(m, t, i, e) > width) { x = x0; y += lh; lineHasWord = false; }
                std::size_t b = i;
                while (b < e) {   // a word longer than the line (a path, a URL) is cut where it fits
                    std::size_t cut = e;
                    float w = W(m, t, b, cut);
                    if (x + w > width) { cut = Fit(m, t, b, e, std::max(1.0f, width - x)); w = W(m, t, b, cut); }
                    push(kind, x, y, w, lh, t.substr(b, cut - b));
                    x += w;
                    L.usedW = std::max(L.usedW, x);
                    lineHasWord = true;
                    b = cut;
                    if (b < e) { x = x0; y += lh; lineHasWord = false; }
                }
                i = e;
            }
        }
        L.endX = x;
        L.endY = y;
        y += lh;
    };
    const std::vector<MdBlock> blocks = ParseMarkdown(text);
    for (std::size_t bi = 0; bi < blocks.size(); ++bi) {
        const MdBlock& b = blocks[bi];
        if (bi > 0) y += gap;
        switch (b.kind) {
        case MdBlock::Kind::Heading:
            flow(b.spans, 0.0f, K::Heading);
            if (b.level <= 2) { push(K::Rule, 0.0f, y + 1.0f, width, 0.0f); y += 3.0f * fs; }
            break;
        case MdBlock::Kind::Bullet: {
            const float indent = (12.0f + 14.0f * (float)b.level) * fs;
            push(K::Dot, indent - 7.0f * fs, y + lh * 0.5f, 2.2f * fs, 0.0f);
            flow(b.spans, indent, K::Text);
            break;
        }
        case MdBlock::Kind::Numbered: {
            const float indent = (22.0f + 14.0f * (float)b.level) * fs;
            const float mw = W(m, b.marker, 0, b.marker.size());
            push(K::Marker, indent - mw - 5.0f * fs, y, mw, lh, b.marker);
            flow(b.spans, indent, K::Text);
            break;
        }
        case MdBlock::Kind::Quote: {
            const float top = y;
            flow(b.spans, 10.0f * fs, K::Italic);
            push(K::QuoteBar, 0.0f, top, 3.0f * fs, y - top);
            break;
        }
        case MdBlock::Kind::Rule:
            push(K::Rule, 0.0f, y + lh * 0.5f, width, 0.0f);
            y += lh;
            break;
        case MdBlock::Kind::Code: {
            const float pad = 6.0f * fs, top = y;
            const std::size_t box = L.runs.size();
            push(K::CodeBox, 0.0f, top, width, 0.0f);
            if (!b.lang.empty()) push(K::Lang, pad, top + (m.barHeight - lh) * 0.5f, W(m, b.lang, 0, b.lang.size()), lh, b.lang);
            y = top + m.barHeight;
            const float inner = std::max(8.0f, width - 2.0f * pad);
            const std::string& code = b.text;
            std::size_t ls = 0;
            while (true) {
                std::size_t le = code.find('\n', ls);
                if (le == std::string::npos) le = code.size();
                std::string line = code.substr(ls, le - ls);
                for (char& c : line) if (c == '\t') c = ' ';
                std::size_t p = 0;
                do {   // a long code line wraps at the box's width
                    std::size_t cut = line.size();
                    float w = W(m, line, p, cut);
                    if (w > inner) { cut = Fit(m, line, p, line.size(), inner); w = W(m, line, p, cut); }
                    if (cut > p) push(K::CodeLine, pad, y, w, lh, line.substr(p, cut - p));
                    L.endX = pad + w;
                    L.endY = y;
                    y += lh;
                    p = cut;
                } while (p < line.size());
                if (le >= code.size()) break;
                ls = le + 1;
            }
            y += pad;
            L.runs[box].h = y - top;
            L.usedW = width;
            L.code.push_back({top, m.barHeight, b.text, b.lang});
            break;
        }
        case MdBlock::Kind::Paragraph:
        default:
            flow(b.spans, 0.0f, K::Text);
            break;
        }
    }
    if (blocks.empty()) { L.endX = 0.0f; L.endY = 0.0f; y = lh; }
    L.height = y;
    return L;
}

}  // namespace okay::automation::chat
