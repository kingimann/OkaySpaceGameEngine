// The Connect to Claude window (View > Automation Link), the one home of the editor's AI features, in two tabs:
//   AI Agent         a chat with Claude about the project, which can also do things in the editor with the automation
//                    commands (okay/Automation/Agent.hpp, run by TheEditorAgent in AutomationEditor.cpp): a list of chats,
//                    message bubbles with the steps Claude took folded under each reply, text shown as it is written,
//                    approval of each change (Allow / Allow all this chat / Deny), Stop, Retry, Edit, Copy, Undo this reply,
//                    and a Settings page (connection, model, reply length, tools, limits, look, history).
//   Claude apps      the link's switch, "Allow scripts from Automation", setting up Claude Desktop and Claude Code in one
//                    click (shared/ClaudeConnect.hpp, the one copy of that code), and a status line.
//
// Why it does not lag (the old one-box panel did): nothing here waits. The network and Claude Code run on workers (the
// agent's transport, EditorAgent::CheckBackendsAsync); the frame only reads the chat model. Work the old panel did every
// frame is cached: the saved API key's file (read and decrypted at most every 30 seconds, and at once after Save /
// Forget), the okay program's search on disk, Claude Desktop's settings path. The transcript is laid out once per message
// change (its Markdown parsed and its words measured and wrapped into a cache keyed by the message's revision, the width
// and the text size) and only the messages inside the visible part of the list are drawn.
//
// Written from the editor's own ImGui-named calls (OkayUI underneath) and Chat.hpp's Markdown blocks. Our own code.
#include "AutomationEditor.hpp"

#include "ClaudeConnect.hpp"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace oked::automation {

namespace {

namespace ch = okay::automation::chat;

std::string s_exeDir;   // the editor's folder (where okay.exe is looked for), from DrawConnectPanel
const ImVec4 kMuted(0.66f, 0.68f, 0.72f, 1.0f);
const ImVec4 kGood(0.45f, 0.85f, 0.50f, 1.0f);
const ImVec4 kBad(0.96f, 0.50f, 0.45f, 1.0f);
const ImVec4 kAsk(0.98f, 0.82f, 0.40f, 1.0f);

ImU32 Rgba(int r, int g, int b, int a = 255) { return ((ImU32)a << 24) | ((ImU32)b << 16) | ((ImU32)g << 8) | (ImU32)r; }
const ImU32 kText = Rgba(225, 228, 234);
const ImU32 kTextMuted = Rgba(150, 155, 165);
const ImU32 kBold = Rgba(255, 255, 255);
const ImU32 kItalic = Rgba(200, 210, 235);
const ImU32 kCode = Rgba(240, 190, 120);
const ImU32 kCodeBg = Rgba(20, 22, 27, 230);
const ImU32 kHeading = Rgba(140, 190, 255);
const ImU32 kUserBg = Rgba(46, 74, 120, 235);
const ImU32 kClaudeBg = Rgba(40, 43, 50, 235);
const ImU32 kQuoteBar = Rgba(110, 115, 130);

// ---- Things the old panel recomputed every frame, cached ---------------------------------------------------------------

struct Cached {
    std::string okayExe;            ///< FindOkayProgram (several file checks): once per exe folder
    std::string okayExeFor = "\x01";
    std::string desktopConfig;
    bool desktopConfigKnown = false;
    std::string keySource;          ///< where the key comes from; the key itself is never kept here
    bool haveKey = false;
    double keyCheckedAt = -1.0;
};
Cached& Cache() { static Cached c; return c; }

const std::string& OkayExe() {
    Cached& c = Cache();
    if (c.okayExeFor != s_exeDir) { c.okayExe = okay::claudeconnect::FindOkayProgram(s_exeDir); c.okayExeFor = s_exeDir; }
    return c.okayExe;
}
const std::string& DesktopConfig() {
    Cached& c = Cache();
    if (!c.desktopConfigKnown) { c.desktopConfig = okay::claudeconnect::DesktopConfigPath(); c.desktopConfigKnown = true; }
    return c.desktopConfig;
}
/// Whether there is an API key, checked at most every 30 seconds (and at once after Save / Forget: ForgetKeyCache).
bool HaveKey(EditorAgent& a, std::string* source) {
    Cached& c = Cache();
    const double now = ImGui::GetTime();
    if (c.keyCheckedAt < 0.0 || now - c.keyCheckedAt > 30.0) {
        std::string src;
        c.haveKey = a.findKey && !a.findKey(&src).empty();   // the key itself is dropped right away
        c.keySource = src;
        c.keyCheckedAt = now;
    }
    if (source) *source = c.keySource;
    return c.haveKey;
}
void ForgetKeyCache() { Cache().keyCheckedAt = -1.0; }

// ---- The transcript's layout cache -------------------------------------------------------------------------------------

/// One piece of drawn text or a shape, at a position relative to the message body's top-left corner.
struct Run {
    enum Kind : unsigned char { Text, Bold, CodeSpan, Rect, Line, Dot };
    Kind kind = Text;
    float x = 0, y = 0, w = 0, h = 0;
    std::string text;
    ImU32 col = 0;
};
struct CodeBox { float y = 0, h = 0; int index = 0; };
struct Layout {
    std::uint64_t revision = ~0ull;
    float width = -1, scale = -1;
    float height = 0;
    float usedW = 0;            ///< the widest line (a short question gets a narrow bubble)
    float endX = 0, endY = 0;   ///< where the text ends (the typing cursor goes there)
    std::vector<Run> runs;
    std::vector<CodeBox> code;
    std::vector<std::string> codeText;
};

float TextW(const std::string& s, std::size_t b, std::size_t e, float fs) {
    if (e <= b) return 0.0f;
    return ImGui::CalcTextSize(s.c_str() + b, s.c_str() + e).x * fs;
}
std::size_t BackToCharStart(const std::string& s, std::size_t cut, std::size_t floor) {
    while (cut > floor + 1 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return cut;
}
/// The longest prefix of s[b, e) that fits in `room` (at least one character).
std::size_t FitCut(const std::string& s, std::size_t b, std::size_t e, float room, float fs) {
    std::size_t lo = b + 1, hi = e;   // binary search on the byte length
    while (lo < hi) {
        const std::size_t mid = (lo + hi + 1) / 2;
        if (TextW(s, b, mid, fs) <= room) lo = mid; else hi = mid - 1;
    }
    std::size_t cut = BackToCharStart(s, lo, b);
    if (cut <= b) cut = std::min(e, b + 1);
    return cut;
}

/// Lay out one Markdown text: words flow and wrap at `width`; headings, lists, quotes, rules and code blocks get their
/// own lines. Everything is measured here once; drawing only replays the runs.
void LayoutMarkdown(const std::string& text, float width, float fs, Layout& L) {
    L.runs.clear();
    L.code.clear();
    L.codeText.clear();
    const float lh = ImGui::GetTextLineHeight() * fs;
    const float gap = 4.0f * fs;
    const float spaceW = std::max(2.0f, TextW(" ", 0, 1, fs));
    float y = 0.0f, endX = 0.0f, endY = 0.0f, usedW = 0.0f;
    auto flow = [&](const std::vector<ch::Span>& spans, float x0, ImU32 base) {
        float x = x0;
        bool lineHasWord = false;
        for (const ch::Span& sp : spans) {
            const ImU32 col = sp.code ? kCode : sp.bold ? kBold : sp.italic ? kItalic : base;
            const Run::Kind kind = sp.code ? Run::CodeSpan : sp.bold ? Run::Bold : Run::Text;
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
                float w = TextW(t, i, e, fs);
                if (lineHasWord && x + w > width) { x = x0; y += lh; lineHasWord = false; }
                std::size_t b = i;
                while (b < e) {   // a word longer than the line (a path, a URL) is cut where it fits
                    std::size_t cut = e;
                    w = TextW(t, b, cut, fs);
                    if (x + w > width) { cut = FitCut(t, b, e, std::max(1.0f, width - x), fs); w = TextW(t, b, cut, fs); }
                    Run r;
                    r.kind = kind; r.x = x; r.y = y; r.w = w; r.h = lh; r.col = col;
                    r.text = t.substr(b, cut - b);
                    L.runs.push_back(std::move(r));
                    x += w;
                    usedW = std::max(usedW, x);
                    lineHasWord = true;
                    b = cut;
                    if (b < e) { x = x0; y += lh; lineHasWord = false; }
                }
                i = e;
            }
        }
        endX = x; endY = y;
        y += lh;
    };
    const std::vector<ch::MdBlock> blocks = ch::ParseMarkdown(text);
    int codeIndex = 0;
    for (std::size_t bi = 0; bi < blocks.size(); ++bi) {
        const ch::MdBlock& b = blocks[bi];
        if (bi > 0) y += gap;
        switch (b.kind) {
        case ch::MdBlock::Kind::Heading: {
            std::vector<ch::Span> spans = b.spans;
            for (ch::Span& s : spans) s.bold = true;
            flow(spans, 0.0f, kHeading);
            if (b.level <= 2) { Run r; r.kind = Run::Line; r.x = 0; r.y = y + 1.0f; r.w = width; r.col = Rgba(80, 90, 110); L.runs.push_back(r); y += 3.0f; }
            break;
        }
        case ch::MdBlock::Kind::Bullet: {
            const float indent = (12.0f + 14.0f * (float)b.level) * fs;
            Run d; d.kind = Run::Dot; d.x = indent - 7.0f * fs; d.y = y + lh * 0.5f; d.w = 2.2f * fs; d.col = kTextMuted;
            L.runs.push_back(d);
            flow(b.spans, indent, kText);
            break;
        }
        case ch::MdBlock::Kind::Numbered: {
            const float indent = (22.0f + 14.0f * (float)b.level) * fs;
            Run m; m.kind = Run::Text; m.x = indent - TextW(b.marker, 0, b.marker.size(), fs) - 5.0f * fs; m.y = y; m.h = lh; m.col = kTextMuted; m.text = b.marker;
            L.runs.push_back(m);
            flow(b.spans, indent, kText);
            break;
        }
        case ch::MdBlock::Kind::Quote: {
            const float top = y;
            flow(b.spans, 10.0f * fs, kItalic);
            Run bar; bar.kind = Run::Rect; bar.x = 0; bar.y = top; bar.w = 3.0f * fs; bar.h = y - top; bar.col = kQuoteBar;
            L.runs.push_back(bar);
            break;
        }
        case ch::MdBlock::Kind::Rule: {
            Run r; r.kind = Run::Line; r.x = 0; r.y = y + lh * 0.5f; r.w = width; r.col = Rgba(80, 85, 95);
            L.runs.push_back(r);
            y += lh;
            break;
        }
        case ch::MdBlock::Kind::Code: {
            // A box with a bar on top (its language, and a Copy code button drawn by DrawMessage), then the code, each
            // line wrapped at the box's width.
            const float pad = 6.0f * fs, barH = ImGui::GetFrameHeight();
            const float top = y;
            Run bg; bg.kind = Run::Rect; bg.x = 0; bg.y = top; bg.w = width; bg.col = kCodeBg;
            const std::size_t bgIndex = L.runs.size();
            L.runs.push_back(bg);
            if (!b.lang.empty()) { Run lang; lang.kind = Run::Text; lang.x = pad; lang.y = top + (barH - lh) * 0.5f; lang.h = lh; lang.col = kTextMuted; lang.text = b.lang; L.runs.push_back(lang); }
            y = top + barH;
            const float inner = std::max(40.0f, width - 2.0f * pad);
            const std::string& code = b.text;
            std::size_t ls = 0;
            while (true) {
                std::size_t le = code.find('\n', ls);
                if (le == std::string::npos) le = code.size();
                std::string line = code.substr(ls, le - ls);
                for (char& c : line) if (c == '\t') c = ' ';
                std::size_t p = 0;
                do {
                    std::size_t cut = line.size();
                    float w = TextW(line, p, cut, fs);
                    if (w > inner) { cut = FitCut(line, p, line.size(), inner, fs); w = TextW(line, p, cut, fs); }
                    if (cut > p) { Run r; r.kind = Run::Text; r.x = pad; r.y = y; r.w = w; r.h = lh; r.col = kCode; r.text = line.substr(p, cut - p); L.runs.push_back(std::move(r)); }
                    endX = pad + w; endY = y;
                    y += lh;
                    p = cut;
                } while (p < line.size());
                if (le >= code.size()) break;
                ls = le + 1;
            }
            y += pad;
            L.runs[bgIndex].h = y - top;
            usedW = width;
            L.code.push_back({top, barH, codeIndex++});
            L.codeText.push_back(b.text);
            break;
        }
        case ch::MdBlock::Kind::Paragraph:
        default:
            flow(b.spans, 0.0f, kText);
            break;
        }
    }
    if (blocks.empty()) { endX = 0; endY = 0; y = lh; }
    L.height = y;
    L.usedW = usedW;
    L.endX = endX;
    L.endY = endY;
}

struct View {
    std::map<std::size_t, Layout> layouts;              ///< message index -> its laid-out text (of chat layoutChat)
    std::set<std::pair<std::string, std::size_t>> stepsToggled;   ///< replies whose steps the person folded / unfolded
    std::string layoutChat;
    bool follow = true;              ///< stay at the bottom as text arrives (off once the person scrolls up)
    bool settingsOpen = false;
    bool sidebar = true;
    char input[8192] = "";
    bool focusInput = false;
    std::string note;
    char renameBuf[128] = "";
    std::string renameId;
    char keyBuf[256] = "";
    char modelBuf[96] = "";
    char instructions[2048] = "";
    bool instructionsLoaded = false;
    bool confirmClear = false;
    bool attachSelection = false;
    bool details = false;
};
View& V() { static View v; return v; }

Layout& LayoutFor(const ch::Conversation& c, std::size_t i, float width, float fs) {
    View& v = V();
    if (v.layoutChat != c.id) { v.layouts.clear(); v.layoutChat = c.id; }
    Layout& L = v.layouts[i];
    const ch::Message& m = c.messages[i];
    if (L.revision != m.revision || std::fabs(L.width - width) > 0.5f || L.scale != fs) {
        LayoutMarkdown(m.text, width, fs, L);
        L.revision = m.revision;
        L.width = width;
        L.scale = fs;
    }
    return L;
}

std::string Clock(std::int64_t t) {
    if (t <= 0) return std::string();
    std::time_t tt = (std::time_t)t;
    std::tm tmv{};
#if defined(_WIN32)
    localtime_s(&tmv, &tt);
#else
    localtime_r(&tt, &tmv);
#endif
    char b[32];
    std::strftime(b, sizeof b, "%H:%M", &tmv);
    return b;
}

const char* StepMark(int state) {
    switch (state) {   // AgentStep::State: WaitingApproval, Running, Done, Failed, Skipped
    case 0: return "waiting";
    case 1: return "running";
    case 2: return "done";
    case 3: return "failed";
    default: return "skipped";
    }
}
ImU32 StepColor(int state) {
    switch (state) {
    case 0: return Rgba(250, 210, 100);
    case 1: return Rgba(120, 170, 255);
    case 2: return Rgba(115, 215, 130);
    case 3: return Rgba(245, 128, 115);
    default: return Rgba(150, 155, 165);
    }
}

/// A message's rows: a header (who, time, buttons), the body box, then for Claude's replies the steps and a usage line.
struct Geo { float header, body, steps, usage, total; };
Geo Measure(const EditorAgent& a, const ch::Message& m, const Layout& L, bool stepsOpen) {
    const float fs = a.settings.chat.fontScale;
    const float lh = ImGui::GetTextLineHeight() * fs;
    Geo g{};
    const bool notice = m.role == ch::Message::Role::Notice;
    g.header = notice ? 0.0f : ImGui::GetFrameHeight();
    g.body = L.height + (notice ? 8.0f : 16.0f) * fs;
    if (m.role == ch::Message::Role::Assistant) {
        if (!m.steps.empty()) g.steps = ImGui::GetFrameHeight() + (stepsOpen ? (float)m.steps.size() * lh : 0.0f);
        if (a.settings.chat.showUsage && !m.streaming && m.usage.Total() > 0) g.usage = lh;
    }
    g.total = g.header + g.body + g.steps + g.usage + 10.0f * fs;
    return g;
}

void DrawRuns(ImDrawList* dl, const Layout& L, ImVec2 o, float fs) {
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * fs;
    for (const Run& r : L.runs) {
        const char* b = r.text.c_str();
        const char* e = b + r.text.size();
        switch (r.kind) {
        case Run::Rect: dl->AddRectFilled(ImVec2(o.x + r.x, o.y + r.y), ImVec2(o.x + r.x + r.w, o.y + r.y + r.h), r.col, 4.0f); break;
        case Run::Line: dl->AddLine(ImVec2(o.x + r.x, o.y + r.y), ImVec2(o.x + r.x + r.w, o.y + r.y), r.col, 1.0f); break;
        case Run::Dot: dl->AddCircleFilled(ImVec2(o.x + r.x, o.y + r.y), r.w, r.col); break;
        case Run::CodeSpan:
            dl->AddRectFilled(ImVec2(o.x + r.x - 2.0f, o.y + r.y), ImVec2(o.x + r.x + r.w + 2.0f, o.y + r.y + r.h), kCodeBg, 3.0f);
            dl->AddText(font, size, ImVec2(o.x + r.x, o.y + r.y), r.col, b, e);
            break;
        case Run::Bold:   // no bold face in the editor's font: the word twice, a little apart
            dl->AddText(font, size, ImVec2(o.x + r.x, o.y + r.y), r.col, b, e);
            dl->AddText(font, size, ImVec2(o.x + r.x + 0.8f, o.y + r.y), r.col, b, e);
            break;
        case Run::Text:
        default: dl->AddText(font, size, ImVec2(o.x + r.x, o.y + r.y), r.col, b, e); break;
        }
    }
}

/// One message at `pos` (the top-left of its row), `w` wide. Buttons are real items placed with SetCursorScreenPos;
/// what one asks for goes back in `action` and runs after the list is drawn.
void DrawMessage(EditorAgent& a, ch::Conversation& c, std::size_t i, ImVec2 pos, float w, const Layout& L, const Geo& g,
                 bool stepsOpen, bool isLastReply, std::string& action, std::size_t& actionIndex) {
    const ch::Message& m = c.messages[i];
    const ch::ChatSettings& cs = a.settings.chat;
    const float fs = cs.fontScale;
    const float lh = ImGui::GetTextLineHeight() * fs;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    ImGui::PushID((int)i);
    if (m.role == ch::Message::Role::Notice) {
        DrawRuns(dl, L, ImVec2(pos.x + 12.0f, pos.y + 4.0f * fs), fs);
        ImGui::PopID();
        return;
    }
    const bool user = m.role == ch::Message::Role::User;
    const float bubbleW = (user ? L.usedW : L.width) + 20.0f * fs;
    const float bx = user ? pos.x + w - bubbleW : pos.x;
    // Header: who and when, and the message's buttons (right-aligned to the bubble).
    std::string who = user ? "You" : (m.onPlan ? "Claude  \xC2\xB7  your Claude plan" : "Claude");
    if (!user && !m.model.empty() && !m.onPlan) who += "  \xC2\xB7  " + m.model;
    if (cs.showTimes && m.time > 0) who += "  \xC2\xB7  " + Clock(m.time);
    std::vector<const char*> buttons;
    const bool running = a.Running();
    if (!m.streaming && !m.text.empty()) buttons.push_back("Copy");
    if (user && !running) buttons.push_back("Edit");
    if (!user && isLastReply && !running) buttons.push_back("Retry");
    if (!user && isLastReply && !running && m.undoSteps > 0 && a.agent && a.agentChat == c.id && a.agent->undoSteps() > 0) buttons.push_back("Undo this reply");
    float x = user ? bx + bubbleW : pos.x + w;
    float buttonsW = 0.0f;
    for (std::size_t k = buttons.size(); k-- > 0;) {
        const float bw = ImGui::CalcTextSize(buttons[k]).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        x -= bw + 4.0f;
        buttonsW += bw + 4.0f;
        ImGui::SetCursorScreenPos(ImVec2(x, pos.y));
        if (ImGui::SmallButton(buttons[k])) { action = buttons[k]; actionIndex = i; }
    }
    const float whoX = user ? std::min(bx + 2.0f, pos.x + w - buttonsW - ImGui::CalcTextSize(who.c_str()).x - 10.0f) : bx + 2.0f;
    dl->AddText(ImVec2(whoX, pos.y + (g.header - ImGui::GetTextLineHeight()) * 0.5f), kTextMuted, who.c_str());
    // The bubble.
    const float by = pos.y + g.header;
    dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bubbleW, by + g.body), m.failed ? Rgba(90, 40, 40, 235) : user ? kUserBg : kClaudeBg, 8.0f);
    const ImVec2 o(bx + 10.0f * fs, by + 8.0f * fs);
    DrawRuns(dl, L, o, fs);
    if (m.streaming) {   // the typing cursor, blinking at the end of the text
        if (m.text.empty()) {
            const bool asking = a.agent && a.agent->state() == okay::automation::Agent::State::WaitingApproval;
            const char* t = asking ? "waiting for you..." : (m.steps.empty() ? "thinking..." : "working...");
            dl->AddText(font, ImGui::GetFontSize() * fs, ImVec2(o.x, o.y), kTextMuted, t, t + std::strlen(t));
        } else if (std::fmod(ImGui::GetTime(), 1.0) < 0.6) {
            dl->AddRectFilled(ImVec2(o.x + L.endX + 3.0f, o.y + L.endY + 2.0f), ImVec2(o.x + L.endX + 3.0f + 7.0f * fs, o.y + L.endY + lh - 2.0f), kText, 1.0f);
        }
    }
    // Copy buttons on the code blocks.
    for (const CodeBox& cb : L.code) {
        const char* label = "Copy code";
        const float bw = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetCursorScreenPos(ImVec2(o.x + L.width - bw - 2.0f, o.y + cb.y + 1.0f));
        ImGui::PushID(cb.index + 1000);
        if (ImGui::SmallButton(label) && cb.index < (int)L.codeText.size()) ImGui::SetClipboardText(L.codeText[cb.index].c_str());
        ImGui::PopID();
    }
    float y = by + g.body;
    // The steps Claude took for this reply (folded or open).
    if (g.steps > 0.0f) {
        int done = 0, failed = 0;
        for (const ch::StepView& s : m.steps) { if (s.state == 2) ++done; else if (s.state == 3) ++failed; }
        std::string label = std::string(stepsOpen ? "v " : "> ") + std::to_string(m.steps.size()) + (m.steps.size() == 1 ? " step" : " steps") + " (" +
                            std::to_string(done) + " done" + (failed ? ", " + std::to_string(failed) + " failed" : std::string()) + ")";
        ImGui::SetCursorScreenPos(ImVec2(bx + 4.0f, y + 2.0f));
        if (ImGui::SmallButton(label.c_str())) { action = "steps"; actionIndex = i; }
        y += ImGui::GetFrameHeight();
        if (stepsOpen) {
            for (const ch::StepView& s : m.steps) {
                dl->AddCircleFilled(ImVec2(bx + 14.0f * fs, y + lh * 0.5f), 3.5f * fs, StepColor(s.state));
                std::string line = s.plain + "  (" + StepMark(s.state) + ")";
                if (!s.detail.empty()) line += ": " + s.detail;
                if (line.size() > 220) line = line.substr(0, 217) + "...";
                dl->AddText(font, ImGui::GetFontSize() * fs, ImVec2(bx + 24.0f * fs, y), s.state == 3 ? Rgba(245, 160, 150) : kTextMuted,
                            line.c_str(), line.c_str() + line.size());
                y += lh;
            }
        }
    }
    if (g.usage > 0.0f) {
        std::string u = ch::UsageLine(m);
        if (m.undoSteps > 0) u += "  \xC2\xB7  " + std::to_string(m.undoSteps) + (m.undoSteps == 1 ? " undo step" : " undo steps");
        dl->AddText(font, ImGui::GetFontSize() * fs * 0.9f, ImVec2(bx + 4.0f, y), kTextMuted, u.c_str(), u.c_str() + u.size());
    }
    ImGui::PopID();
}

// ---- The chat ----------------------------------------------------------------------------------------------------------

void DrawSidebar(EditorAgent& a, float height) {
    View& v = V();
    ImGui::BeginChild("##chatlist", ImVec2(190.0f, height), ImGuiChildFlags_Borders);
    if (ImGui::Button("+ New chat", ImVec2(-1.0f, 0.0f)) && !a.Running()) { a.NewChat(); v.focusInput = true; }
    ImGui::Separator();
    const std::vector<const ch::Conversation*> order = a.chats.Ordered();
    std::string toDelete;
    for (const ch::Conversation* c : order) {
        ImGui::PushID(c->id.c_str());
        if (v.renameId == c->id) {
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::InputText("##rename", v.renameBuf, sizeof v.renameBuf, ImGuiInputTextFlags_EnterReturnsTrue)) {
                a.chats.Rename(c->id, v.renameBuf);
                v.renameId.clear();
            }
        } else {
            const bool sel = c->id == a.chats.currentId();
            std::string label = c->title.empty() ? std::string("New chat") : c->title;
            if (a.Running() && a.runningChat == c->id) label = "* " + label;
            if (ImGui::Selectable(label.c_str(), sel) && !a.Running()) a.chats.Select(c->id);
            if (ImGui::BeginPopupContextItem("##chatmenu")) {
                if (ImGui::MenuItem("Rename")) { v.renameId = c->id; std::snprintf(v.renameBuf, sizeof v.renameBuf, "%s", c->title.c_str()); }
                if (ImGui::MenuItem("Delete", nullptr, false, !(a.Running() && a.runningChat == c->id))) toDelete = c->id;
                ImGui::EndPopup();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Right-click: Rename or Delete.");
        }
        ImGui::PopID();
    }
    if (!toDelete.empty()) {
        if (a.agentChat == toDelete) a.agentChat.clear();
        a.chats.Delete(toDelete);
        v.layouts.clear();
    }
    ImGui::EndChild();
}

void DrawApproval(EditorAgent& a) {
    using okay::automation::AgentStep;
    const AgentStep* w = a.agent ? a.agent->WaitingStep() : nullptr;
    if (!w) return;
    View& v = V();
    ImGui::TextColored(kAsk, "%s", "Claude wants to:");
    ImGui::SameLine();
    ImGui::TextWrapped("%s", w->plain.c_str());
    if (ImGui::Button("Allow")) a.agent->Approve(true);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Run this step.");
    ImGui::SameLine();
    if (ImGui::Button("Allow all this chat")) {
        a.agent->Approve(true, true);
        if (ch::Conversation* c = a.chats.Find(a.runningChat)) c->allowAll = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Allow this step and every later change in this chat without asking\n(scripts still ask unless Settings allow them).");
    ImGui::SameLine();
    if (ImGui::Button("Deny")) a.agent->Approve(false);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Do not run this step; Claude is told you said no and goes on.");
    ImGui::SameLine();
    ImGui::Checkbox("Details", &v.details);
    if (v.details) {
        std::string params = okay::json::Write(w->params);
        if (params.size() > 600) params = params.substr(0, 600) + "...";
        ImGui::TextColored(kMuted, "%s", w->command.c_str());
        ImGui::TextWrapped("%s", params.c_str());
    }
}

void SendNow(EditorAgent& a, okay::editor::EditorState& ed) {
    View& v = V();
    std::string text = v.input;
    if (v.attachSelection) {
        if (okay::GameObject* go = ed.selected()) text += "\n\n(The selected object is \"" + go->name + "\".)";
    }
    std::string err;
    if (a.Send(ed, text, err)) { v.input[0] = '\0'; v.note.clear(); v.follow = true; }
    else v.note = err;
    v.focusInput = true;
}

void DrawTranscript(EditorAgent& a, okay::editor::EditorState& ed, float height) {
    View& v = V();
    ch::Conversation* c = a.chats.Current();
    ImGui::BeginChild("##transcript", ImVec2(0.0f, height), ImGuiChildFlags_Borders);
    if (!c || c->messages.empty()) {
        ImGui::Spacing();
        ImGui::TextWrapped("%s", "Ask Claude anything about your game, or ask it to do something in this editor: \"add a cube at 0,2,0\", "
                                 "\"why does my player fall through the floor?\", \"write a script that spins the selected object\".");
        ImGui::Spacing();
        ImGui::TextColored(kMuted, "%s", "Each change Claude makes is one Undo step. Settings (top right) choose what it may do.");
        ImGui::EndChild();
        return;
    }
    const ch::ChatSettings& cs = a.settings.chat;
    const float fs = cs.fontScale;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float fullW = ImGui::GetContentRegionAvail().x;
    const float rowW = fullW - 12.0f;
    const float bodyW = std::max(120.0f, rowW * 0.86f - 20.0f * fs);
    const float scrollY = ImGui::GetScrollY();
    const float viewH = ImGui::GetWindowHeight();
    const float viewTop = scrollY - 40.0f, viewBottom = scrollY + viewH + 40.0f;
    std::size_t lastReply = static_cast<std::size_t>(-1);
    for (std::size_t i = c->messages.size(); i-- > 0;) if (c->messages[i].role == ch::Message::Role::Assistant) { lastReply = i; break; }
    std::string action;
    std::size_t actionIndex = 0;
    float y = 6.0f;
    for (std::size_t i = 0; i < c->messages.size(); ++i) {
        const ch::Message& m = c->messages[i];
        const bool notice = m.role == ch::Message::Role::Notice;
        const Layout& L = LayoutFor(*c, i, notice ? rowW - 24.0f : bodyW, fs);
        const bool toggled = v.stepsToggled.count({c->id, i}) != 0;
        const bool stepsOpen = (cs.showSteps != toggled) || m.streaming;
        const Geo g = Measure(a, m, L, stepsOpen);
        if (y + g.total >= viewTop && y <= viewBottom)   // only what can be seen is drawn
            DrawMessage(a, *c, i, ImVec2(origin.x + 4.0f, origin.y + y), rowW, L, g, stepsOpen, i == lastReply, action, actionIndex);
        y += g.total;
    }
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(fullW, y + 6.0f));
    // Follow the end while text arrives, unless the person scrolled up; then offer a jump back.
    const float maxY = ImGui::GetScrollMaxY();
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel > 0.0f) v.follow = false;
    else if (scrollY >= maxY - 4.0f) v.follow = true;
    if (v.follow && scrollY < maxY) ImGui::SetScrollY(maxY);
    if (!v.follow) {
        const char* label = "Jump to latest";
        const float bw = ImGui::CalcTextSize(label).x + 16.0f;
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - bw - 24.0f,
                                         ImGui::GetWindowPos().y + viewH - ImGui::GetFrameHeight() - 8.0f));
        if (ImGui::Button(label)) { v.follow = true; ImGui::SetScrollY(maxY); }
    }
    ImGui::EndChild();
    // What a message's button asked for (after the list, so the list never changes while it is drawn).
    if (action == "Copy") ImGui::SetClipboardText(c->messages[actionIndex].text.c_str());
    else if (action == "steps") {
        const auto key = std::make_pair(c->id, actionIndex);
        if (v.stepsToggled.count(key)) v.stepsToggled.erase(key); else v.stepsToggled.insert(key);
    } else if (action == "Edit") {
        std::string text;
        if (a.EditMessage(actionIndex, text)) { std::snprintf(v.input, sizeof v.input, "%s", text.c_str()); v.focusInput = true; v.layouts.clear(); }
    } else if (action == "Retry") {
        std::string err;
        if (!a.Retry(ed, err)) v.note = err; else { v.note.clear(); v.layouts.clear(); v.follow = true; }
    } else if (action == "Undo this reply" && a.agent) {
        if (!a.agent->UndoRun()) v.note = a.agent->error(); else v.note = "The reply's changes were undone.";
        ch::Message& m = c->messages[actionIndex];
        m.undoSteps = 0;
        ++m.revision;
    }
}

void DrawInput(EditorAgent& a, okay::editor::EditorState& ed) {
    View& v = V();
    const ch::ChatSettings& cs = a.settings.chat;
    const bool running = a.Running();
    // The reply going on: its state, steps and tokens so far.
    if (a.agent && running) {
        const okay::automation::Agent& g = *a.agent;
        const ch::Usage u = g.usage();
        std::string line = okay::automation::Agent::StateName(g.state());
        if (!g.steps().empty()) line += "  \xC2\xB7  step " + std::to_string(g.steps().size());
        if (u.Total() > 0) line += "  \xC2\xB7  " + ch::Grouped(u.Total()) + " tokens";
        ImGui::TextColored(g.state() == okay::automation::Agent::State::WaitingApproval ? kAsk : kMuted, "%s", line.c_str());
    }
    DrawApproval(a);
    // A chip for the selected object: ticked, the next message tells Claude which object is selected.
    if (okay::GameObject* sel = ed.selected()) {
        const std::string chip = (v.attachSelection ? "[x] " : "[ ] ") + std::string("Selected: ") + sel->name;
        if (ImGui::SmallButton(chip.c_str())) v.attachSelection = !v.attachSelection;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Tell Claude which object is selected with your next message.");
    } else {
        v.attachSelection = false;
    }
    // The input grows with its text up to eight lines. Enter sends and Shift+Enter breaks the line (or, with the other
    // setting, Ctrl+Enter sends and Enter breaks the line).
    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    int lines = 1;
    for (const char* p = v.input; *p; ++p) if (*p == '\n') ++lines;
    lines = std::max(2, std::min(8, lines));
    const float buttonsW = 84.0f;
    unsigned flags = ImGuiInputTextFlags_WordWrap;
    if (cs.enterSends) { if (!ImGui::GetIO().KeyShift) flags |= ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine; }
    else flags |= ImGuiInputTextFlags_EnterReturnsTrue;   // Enter breaks the line; Ctrl+Enter answers true
    if (v.focusInput) { ImGui::SetKeyboardFocusHere(); v.focusInput = false; }
    const bool entered = ImGui::InputTextMultiline("##chatinput", v.input, sizeof v.input,
                                                   ImVec2(ImGui::GetContentRegionAvail().x - buttonsW, (float)lines * lineH + 8.0f), flags);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", cs.enterSends ? "Enter sends; Shift+Enter starts a new line." : "Ctrl+Enter sends; Enter starts a new line.");
    ImGui::SameLine();
    if (running) {
        if (ImGui::Button("Stop", ImVec2(buttonsW - 8.0f, 0.0f))) a.agent->Stop();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Stop now: the answer so far is kept; steps not run yet are skipped.");
    } else if (ImGui::Button("Send", ImVec2(buttonsW - 8.0f, 0.0f)) || (entered && v.input[0])) {
        SendNow(a, ed);
    }
    if (!v.note.empty()) ImGui::TextColored(kBad, "%s", v.note.c_str());
}

// ---- Settings ----------------------------------------------------------------------------------------------------------

bool PickCombo(const char* id, const char* const* items, int count, std::string& value, float width) {
    bool changed = false;
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(id, value.c_str())) {
        for (int k = 0; k < count; ++k)
            if (ImGui::Selectable(items[k], value == items[k])) { value = items[k]; changed = true; }
        ImGui::EndCombo();
    }
    return changed;
}

void DrawSettings(EditorAgent& a) {
    using okay::automation::AgentBackend;
    View& v = V();
    okay::automation::AgentSettings& st = a.settings;
    ch::ChatSettings& cs = st.chat;
    bool changed = false;
    const bool running = a.Running();
    ImGui::BeginChild("##chatsettings", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    if (running) ImGui::TextColored(kAsk, "%s", "A reply is going on: changes apply to the next message.");

    if (ImGui::CollapsingHeader("Connection", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::RadioButton("Claude Code (your Claude plan)", st.backend == AgentBackend::ClaudeCode)) { st.backend = AgentBackend::ClaudeCode; a.backendChosen = true; changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Runs the Claude Code on this computer, signed in with your Claude plan. It works in this editor\nthrough its own commands only (no shell, no other files). No API key is used.");
        ImGui::SameLine();
        if (ImGui::RadioButton("API key", st.backend == AgentBackend::Api)) { st.backend = AgentBackend::Api; a.backendChosen = true; changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Calls the Anthropic API with your API key, billed per token.");
        if (st.backend == AgentBackend::ClaudeCode) {
            if (a.checkingBackends()) ImGui::TextColored(kMuted, "%s", "Looking for Claude Code...");
            else {
                ImGui::TextColored(a.claude.found && a.claude.signedIn ? kGood : kAsk, "%s", a.claude.message.empty() ? "Not checked yet." : a.claude.message.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Check again")) a.CheckBackendsAsync();
            }
        } else {
            std::string source;
            if (HaveKey(a, &source)) {
                ImGui::TextColored(kGood, "Key: %s.", source.c_str());
                if (source.find("saved") != std::string::npos) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Forget key")) { v.note = okay::automation::SaveAgentKey("") ? "The saved key was removed." : "The saved key could not be removed."; ForgetKeyCache(); }
                }
            } else {
                ImGui::TextColored(kAsk, "%s", "No API key yet (make one at console.anthropic.com).");
            }
            ImGui::TextWrapped("%s", "Paste a key and save it: it is kept for this computer's user only, protected by the operating system "
                                     "(Windows: DPAPI), never written into a project or a log. Or set OKAY_AI_API_KEY (or ANTHROPIC_API_KEY) "
                                     "before starting the editor.");
            ImGui::SetNextItemWidth(-90.0f);
            ImGui::InputTextWithHint("##agentkey", "sk-ant-...", v.keyBuf, sizeof v.keyBuf, ImGuiInputTextFlags_Password);
            ImGui::SameLine();
            if (ImGui::Button("Save key") && v.keyBuf[0]) {
                v.note = okay::automation::SaveAgentKey(v.keyBuf) ? "Key saved for this user." : "The key could not be saved.";
                std::memset(v.keyBuf, 0, sizeof v.keyBuf);
                ForgetKeyCache();
            }
        }
    }
    if (ImGui::CollapsingHeader("Model and replies", ImGuiTreeNodeFlags_DefaultOpen)) {
        static const char* const kModels[] = {"claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5", "claude-fable-5-2"};
        if (!v.modelBuf[0]) std::snprintf(v.modelBuf, sizeof v.modelBuf, "%s", st.model.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Model");
        ImGui::SameLine();
        if (PickCombo("##model", kModels, 4, st.model, 220.0f)) { std::snprintf(v.modelBuf, sizeof v.modelBuf, "%s", st.model.c_str()); changed = true; }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::InputText("##modelfree", v.modelBuf, sizeof v.modelBuf, ImGuiInputTextFlags_EnterReturnsTrue) && v.modelBuf[0]) { st.model = v.modelBuf; changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Any other model id; press Enter. Opus is the most capable, Haiku the quickest and cheapest.");
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Reply length");
        ImGui::SameLine();
        if (ImGui::RadioButton("Short", cs.style == 0)) { cs.style = 0; changed = true; }
        ImGui::SameLine();
        if (ImGui::RadioButton("Normal", cs.style == 1)) { cs.style = 1; changed = true; }
        ImGui::SameLine();
        if (ImGui::RadioButton("Detailed", cs.style == 2)) { cs.style = 2; changed = true; }
        if (st.backend == AgentBackend::Api) {
            static const char* const kEffort[] = {"model default", "low", "medium", "high", "xhigh", "max"};
            std::string effort = cs.effort.empty() ? std::string("model default") : cs.effort;
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Effort");
            ImGui::SameLine();
            if (PickCombo("##effort", kEffort, 6, effort, 150.0f)) { cs.effort = effort == "model default" ? std::string() : effort; changed = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "How hard Claude thinks: low is quicker and cheaper, high is more thorough.");
            ImGui::SameLine(0.0f, 18.0f);
            ImGui::TextUnformatted("Max output tokens");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(130.0f);
            if (ImGui::InputInt("##maxout", &st.maxOutputTokens, 1000, 8000)) { st.maxOutputTokens = std::max(256, std::min(128000, st.maxOutputTokens)); changed = true; }
            if (ImGui::Checkbox("Temperature", &cs.useTemperature)) changed = true;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Off by default: Claude 4.7 and newer models refuse a temperature (the request fails).\nOnly for older models.");
            if (cs.useTemperature) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::SliderFloat("##temp", &cs.temperature, 0.0f, 1.0f)) changed = true;
            }
            ImGui::SameLine(0.0f, 18.0f);
            if (ImGui::Checkbox("Show text as it is written", &cs.stream)) changed = true;
        }
        ImGui::TextUnformatted("Custom instructions (added to every message of every chat)");
        if (!v.instructionsLoaded) { std::snprintf(v.instructions, sizeof v.instructions, "%s", cs.instructions.c_str()); v.instructionsLoaded = true; }
        if (ImGui::InputTextMultiline("##instructions", v.instructions, sizeof v.instructions,
                                      ImVec2(-1.0f, ImGui::GetTextLineHeightWithSpacing() * 3.0f + 8.0f), ImGuiInputTextFlags_WordWrap)) {
            cs.instructions = v.instructions;
            changed = true;
        }
    }
    if (ImGui::CollapsingHeader("Tools and permissions", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Claude may");
        ImGui::SameLine();
        if (ImGui::RadioButton("Only chat", cs.toolMode == ch::ToolMode::ChatOnly)) { cs.toolMode = ch::ToolMode::ChatOnly; changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "No tools: it answers questions only. The cheapest: no tool list is sent.");
        ImGui::SameLine();
        if (ImGui::RadioButton("Look (read-only)", cs.toolMode == ch::ToolMode::LookOnly)) { cs.toolMode = ch::ToolMode::LookOnly; changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "It can look at the scene and the project but never change them.");
        ImGui::SameLine();
        if (ImGui::RadioButton("Look and change", cs.toolMode == ch::ToolMode::LookAndChange)) { cs.toolMode = ch::ToolMode::LookAndChange; changed = true; }
        if (cs.toolMode == ch::ToolMode::LookAndChange) {
            if (ImGui::RadioButton("Ask before every change", st.askFirst)) { st.askFirst = true; changed = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Each step that would change the scene or files waits for Allow or Deny. Looking around never waits.");
            ImGui::SameLine();
            if (ImGui::RadioButton("Auto", !st.askFirst)) { st.askFirst = false; changed = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Steps run without asking, until the reply is done or a limit below is reached.");
            ImGui::SameLine();
            if (ImGui::Checkbox("Allow scripts without asking", &st.allowScripts)) changed = true;
        }
        if (cs.toolMode != ch::ToolMode::ChatOnly) {
            ImGui::TextColored(kMuted, "%s", "Tool groups offered to Claude (fewer groups: fewer tokens on every request):");
            int n = 0;
            for (unsigned g = 1; g < ch::kGroupAll; g <<= 1, ++n) {
                bool on = (cs.toolGroups & g) != 0;
                if (n % 4 != 0) ImGui::SameLine();
                if (ImGui::Checkbox(ch::ToolGroupName(g), &on)) { cs.toolGroups = on ? (cs.toolGroups | g) : (cs.toolGroups & ~g); changed = true; }
            }
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Step limit");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::InputInt("##agentsteps", &st.maxSteps, 1, 10)) { st.maxSteps = std::max(1, st.maxSteps); changed = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "A reply stops after this many commands.");
        if (st.backend == AgentBackend::Api) {
            ImGui::SameLine(0.0f, 18.0f);
            ImGui::TextUnformatted("Cost limit ($)");
            ImGui::SameLine();
            float cost = (float)st.maxCostUsd;
            ImGui::SetNextItemWidth(130.0f);
            if (ImGui::InputFloat("##agentcost", &cost, 0.5f, 1.0f, "%.2f")) { st.maxCostUsd = cost < 0.05f ? 0.05f : cost; changed = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "A reply stops when its estimated price (from the model's list price) reaches this.");
        }
    }
    if (ImGui::CollapsingHeader("Look", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Text size");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::SliderFloat("##fontscale", &cs.fontScale, 0.8f, 1.6f)) { changed = true; v.layouts.clear(); }
        if (ImGui::Checkbox("Enter sends (Shift+Enter: new line)", &cs.enterSends)) changed = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Off: Ctrl+Enter sends and Enter starts a new line.");
        if (ImGui::Checkbox("Show times", &cs.showTimes)) changed = true;
        ImGui::SameLine();
        if (ImGui::Checkbox("Show steps open", &cs.showSteps)) changed = true;
        ImGui::SameLine();
        if (ImGui::Checkbox("Show tokens per reply", &cs.showUsage)) changed = true;
    }
    if (ImGui::CollapsingHeader("History", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::Checkbox("Save chats on this computer", &cs.saveHistory)) {
            changed = true;
            a.chats.SetFolder(a.chatFolder());
            if (cs.saveHistory) a.chats.SaveAll();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "Kept in this user's editor folder (ai_chats), one file per chat. Never in the project; never the API key.");
        if (!v.confirmClear) {
            if (ImGui::Button("Clear all chats...")) v.confirmClear = true;
        } else {
            ImGui::TextColored(kAsk, "%s", "Delete every chat and its file?");
            ImGui::SameLine();
            if (ImGui::Button("Yes, delete all") && !running) {
                a.chats.SetFolder(a.chatFolder());
                a.chats.Clear();
                a.agentChat.clear();
                v.layouts.clear();
                v.confirmClear = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) v.confirmClear = false;
        }
    }
    if (!v.note.empty()) ImGui::TextWrapped("%s", v.note.c_str());
    ImGui::EndChild();
    if (changed) a.SaveSettings();
}

void DrawAgentTab(okay::editor::EditorState& ed) {
    EditorAgent& a = TheEditorAgent();
    View& v = V();
    a.LoadChats();
    if (!a.claudeChecked && !a.checkingBackends()) a.CheckBackendsAsync();   // on a worker: opening the window never waits
    a.PollBackends();
    if (a.okayProgram.empty() && !OkayExe().empty()) a.okayProgram = {OkayExe()};

    // The top bar: the chat list toggle, the chat's title and how Claude is reached; New chat and Settings on the right.
    ch::Conversation* c = a.chats.Current();
    if (ImGui::SmallButton(v.sidebar ? "<< Chats" : ">> Chats")) v.sidebar = !v.sidebar;
    ImGui::SameLine();
    ImGui::TextUnformatted(c && !c->title.empty() ? c->title.c_str() : "New chat");
    ImGui::SameLine();
    ImGui::TextColored(kMuted, "  %s", a.settings.backend == okay::automation::AgentBackend::ClaudeCode ? "Claude Code (your plan)" : a.settings.model.c_str());
    const float right = ImGui::GetWindowWidth() - 170.0f;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8.0f, right));
    if (ImGui::SmallButton("New chat") && !a.Running()) { a.NewChat(); v.focusInput = true; v.settingsOpen = false; }
    ImGui::SameLine();
    if (ImGui::SmallButton(v.settingsOpen ? "Back to chat" : "Settings")) v.settingsOpen = !v.settingsOpen;

    if (v.settingsOpen) { DrawSettings(a); return; }

    // No way to reach Claude yet: say what to do, and offer the settings.
    if (a.settings.backend == okay::automation::AgentBackend::ClaudeCode) {
        if (a.checkingBackends() && !a.claudeChecked) { ImGui::TextColored(kMuted, "%s", "Looking for Claude Code..."); return; }
        if (a.claudeChecked && (!a.claude.found || !a.claude.signedIn)) {
            ImGui::TextColored(kAsk, "%s", a.claude.found ? "Claude Code is not signed in." : "Claude Code was not found on this computer.");
            ImGui::TextWrapped("%s", a.claude.message.c_str());
            if (ImGui::Button("Open Settings (use an API key instead)")) v.settingsOpen = true;
            ImGui::SameLine();
            if (ImGui::Button("Check again")) a.CheckBackendsAsync();
            return;
        }
    } else if (!HaveKey(a, nullptr)) {
        ImGui::TextWrapped("%s", "Chat with Claude about your game and let it do things in this editor. It needs an Anthropic API key, or "
                                 "Claude Code signed in with your Claude plan.");
        if (ImGui::Button("Open Settings to add a key")) v.settingsOpen = true;
        return;
    }

    const float inputH = ImGui::GetTextLineHeightWithSpacing() * 3.0f + ImGui::GetFrameHeight() * 2.0f + 30.0f +
                         (a.agent && a.agent->WaitingStep() ? ImGui::GetFrameHeight() * 2.0f : 0.0f) + (a.Running() ? ImGui::GetTextLineHeightWithSpacing() : 0.0f);
    const float listH = std::max(120.0f, ImGui::GetContentRegionAvail().y - inputH);
    if (v.sidebar) {
        DrawSidebar(a, listH);
        ImGui::SameLine();
    }
    ImGui::BeginGroup();
    DrawTranscript(a, ed, listH);
    ImGui::EndGroup();
    DrawInput(a, ed);
}

}  // namespace

void DrawConnectPanel(okay::editor::EditorState& ed, const std::string& exeDir) {
    s_exeDir = exeDir;
    bool& open = PanelFlag();
    if (!open) return;
    ImGui::SetNextWindowSize(ImVec2(820, 700), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Connect to Claude", &open)) { ImGui::End(); return; }
    if (!ImGui::BeginTabBar("##claudetabs")) { ImGui::End(); return; }
    if (ImGui::BeginTabItem("AI Agent")) {
        DrawAgentTab(ed);
        ImGui::EndTabItem();
    }
    if (!ImGui::BeginTabItem("Claude apps")) { ImGui::EndTabBar(); ImGui::End(); return; }
    static std::string note;   // what the last button did
    const std::string& okayExe = OkayExe();

    ImGui::Checkbox("Automation Link", &LinkFlag());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Let an AI agent (Claude) work in this editor through okay mcp: its scene, selection, Undo and Play.\n"
                          "This computer only (127.0.0.1), with a new secret token each time. Remembered.");
    ImGui::Checkbox("Allow scripts from Automation", &ScriptsFlag());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Let the agent run OkayScript, Lua or JavaScript here (script.run). Each run is one Undo step and\n"
                          "writes a line in the Console. Lua and JavaScript have no file, network or program access.");

    ImGui::Separator();
    const std::string status = LinkStatus();
    ImGui::TextUnformatted(status.empty() ? "Automation link off." : status.c_str());
    ImGui::PushTextWrapPos(0.0f);   // long folder names wrap instead of running past the window's edge
    if (!LinkProject().empty()) ImGui::Text("Project: %s", LinkProject().c_str());
    else if (!ed.projectDir().empty()) ImGui::TextDisabled("Project: %s", ed.projectDir().c_str());
    ImGui::PopTextWrapPos();
    ImGui::Text("Agents connected: %d", LinkClients());
    ImGui::Text("Last command: %s", LinkLastCommand().empty() ? "none yet" : LinkLastCommand().c_str());

    ImGui::Separator();
    const std::string& config = DesktopConfig();
    if (ImGui::Button("Set up Claude Desktop")) {
        const okay::claudeconnect::SetupResult r = okay::claudeconnect::AddToDesktopConfig(config, okayExe);
        note = r.message;
        if (r.ok) LinkFlag() = true;   // Claude needs the link on to find this editor
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Adds (or updates) only the \"okayspace\" server in Claude Desktop's settings file, keeps everything else,\n"
                          "and saves a copy of the old file first (claude_desktop_config.json.bak). It also turns the link on.");
    ImGui::SameLine();
    if (ImGui::Button("Copy Claude Code command")) {
        if (okayExe.empty()) note = "The okay program (okay.exe) was not found beside the editor or in its Tools folder.";
        else {
            const std::string line = okay::claudeconnect::ClaudeCodeCommand(okayExe);
            ImGui::SetClipboardText(line.c_str());
            note = "Copied: " + line + "  (paste it into a terminal, then start Claude Code in any folder).";
        }
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Claude Desktop settings: %s", config.empty() ? "(not found on this computer)" : config.c_str());
    ImGui::TextDisabled("okay program: %s", okayExe.empty() ? "(not found)" : okayExe.c_str());
    ImGui::PopTextWrapPos();
    if (!note.empty()) { ImGui::Spacing(); ImGui::TextWrapped("%s", note.c_str()); }
    ImGui::EndTabItem();
    ImGui::EndTabBar();
    ImGui::End();
}

}  // namespace oked::automation
