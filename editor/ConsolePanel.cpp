// The Console panel. Every tool writes with ConsoleLog; the window draws
// ConsoleModel::Rows() so filters, collapse and the source link are the model's.
#include "EditorCommon.hpp"
#include "ConsolePanel.hpp"
#include <atomic>
#include "EditorWidgets.hpp"
#include "EditorLayoutMath.hpp"     // PlanSearchRow: the search box gets its own row when the tools need the width
#include "MainShared.hpp"
#include "ProblemsPanel.hpp"
#include "ConsoleScriptLink.hpp"   // shared/: which script and line an entry points to (also used by the OkayUI port)
#include "CrashContext.hpp"        // shared/: the last 200 lines are kept for the crash report (docs/online/crash_reports.md)
#include "okay/Core/CommandLine.hpp"
#include "okay/Core/ConsoleHost.hpp"   // the command line: typed line, history, completion, --cvar, standard cvars
#include "okay/Core/LoopConsole.hpp"
#include "okay/Core/Paths.hpp"     // LogDir: Console > Save with no project open
#include "../shared/ProjectCreate.hpp"   // okayproj::layout::LogFile, WriteTextAtomic

#include <cstdlib>
#include <ctime>
#include <set>


namespace oked {

int g_consoleCounts[3] = {0, 0, 0};

namespace {

okay::ConsoleModel g_model(2000);
bool g_clockSet = false;
bool g_errorPause = false;
std::string g_preferCategory;
bool g_preferPending = false;

okay::Log::Level ToLevel(int level) {
    if (level >= 2) return okay::Log::Level::Error;
    if (level == 1) return okay::Log::Level::Warning;
    return okay::Log::Level::Info;
}

int FromLevel(okay::Log::Level level) {
    if (level == okay::Log::Level::Error) return 2;
    if (level == okay::Log::Level::Warning) return 1;
    return 0;
}

void RefreshCounts() {
    okay::ConsoleCounts c = g_model.Counts();
    g_consoleCounts[0] = (int)(c.info + c.trace);
    g_consoleCounts[1] = (int)c.warning;
    g_consoleCounts[2] = (int)c.error;
}

double WallClock() {
    std::time_t t = std::time(nullptr);
    std::tm* lt = std::localtime(&t);
    if (!lt) return 0.0;
    return lt->tm_hour * 3600.0 + lt->tm_min * 60.0 + lt->tm_sec;
}

std::string ClockText(double sec) {
    int s = (int)sec;
    if (s < 0) s = 0;
    char b[16];
    std::snprintf(b, sizeof(b), "%02d:%02d:%02d", (s / 3600) % 24, (s / 60) % 60, s % 60);
    return b;
}

// A leading `[tag] ` is a category. Tags with ':' or '/' are source references.
bool SplitCategory(const std::string& msg, std::string& category, std::string& rest) {
    if (msg.size() < 3 || msg[0] != '[') return false;
    std::size_t close = msg.find(']');
    if (close == std::string::npos || close < 2 || close > 33) return false;
    for (std::size_t i = 1; i < close; ++i) {
        char c = msg[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                  c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    category = msg.substr(1, close - 1);
    std::size_t r = close + 1;
    if (r < msg.size() && msg[r] == ' ') ++r;
    rest = msg.substr(r);
    return true;
}

void MergeSource(okay::ConsoleSource& src, const okay::ConsoleSource& extra) {
    if (src.kind == okay::ConsoleSource::Kind::None && extra.kind != okay::ConsoleSource::Kind::None)
        src.kind = extra.kind;
    else if (extra.kind == okay::ConsoleSource::Kind::Object || extra.kind == okay::ConsoleSource::Kind::Script ||
             extra.kind == okay::ConsoleSource::Kind::Graph)
        src.kind = extra.kind;
    if (!extra.path.empty()) src.path = extra.path;
    if (!extra.guid.empty()) src.guid = extra.guid;
    if (!extra.component.empty()) src.component = extra.component;
    if (!extra.nodeId.empty()) src.nodeId = extra.nodeId;
    if (extra.line) src.line = extra.line;
    if (extra.column) src.column = extra.column;
}

std::string RowLabel(const okay::ConsoleRow& row, int lead = 5) {
    const okay::ConsoleEntry& e = row.entry;
    // A merged row shows the time of the NEWEST message and an "x37" count badge. `lead` spaces leave room for the level dot.
    std::string label = std::string((std::size_t)std::max(0, lead), ' ') + ClockText(row.repeat > 1 ? row.lastTimeSec : e.timeSec) + "  ";
    if (row.repeat > 1) label += "x" + std::to_string(row.repeat) + "  ";
    if (!e.category.empty()) label += "[" + e.category + "] ";
    label += e.message;
    return label;
}

} // namespace

void ConsolePreferCategory(const std::string& category) {
    g_preferCategory = category;
    g_preferPending = true;
}

static void (*g_consoleMirror)(const std::string&, int) = nullptr;
static std::string g_consoleProjectDir;   // ConsoleSetProjectDir
void ConsoleSetProjectDir(const std::string& dir) { g_consoleProjectDir = dir; }
// Console > Save: the project's Logs folder (the working folder before, which is the editor's own folder on Windows).
static void SaveConsoleLog(const std::string& text) {
    const std::filesystem::path f = okayproj::layout::LogFile(g_consoleProjectDir, okay::Paths::LogDir(), "console_log.txt");
    std::error_code ec;
    std::filesystem::create_directories(f.parent_path(), ec);
    std::string err;
    if (okayproj::WriteTextAtomic(f.string(), text, &err)) ConsoleLog("Console saved to " + f.string());
    else ConsoleLog("Couldn't save the Console: " + err, 2);
}
void ConsoleSetMirror(void (*fn)(const std::string&, int)) { g_consoleMirror = fn; }
static std::atomic<unsigned long long> g_consoleSerial{0};   // ConsoleLineSerial (atomic: a worker thread may log)
unsigned long long ConsoleLineSerial() { return g_consoleSerial.load(std::memory_order_relaxed); }

void ConsoleLog(const std::string& msg, int level) {
    if (level < 0) level = 0;
    if (level > 2) level = 2;
    g_consoleSerial.fetch_add(1, std::memory_order_relaxed);
    okaycrash::ctx::ConsoleLine(level, msg.c_str());   // a copy for the crash report, kept as logged
    if (!g_clockSet) { g_model.SetClock(WallClock); g_clockSet = true; }
    std::string category, text = msg;
    std::string cat, rest;
    if (SplitCategory(msg, cat, rest)) { category = std::move(cat); text = std::move(rest); }
    okay::ConsoleSource src = okay::ParseConsoleSource(text);
    MergeSource(src, okay::ActiveConsoleSource());
    g_model.SetPauseOnError(g_errorPause);
    g_model.Add(ToLevel(level), text, category, src);
    if (g_model.ConsumePauseRequest()) g_paused = true;
    RefreshCounts();
    if (g_consoleMirror) g_consoleMirror(msg, level);
}

void ConsoleClear() {
    g_model.Clear();
    RefreshCounts();
}

namespace {
okay::ConsoleInput g_cmdLine;   // the panel's command line (history and completion come from okay::Console)

void LogResult(const okay::Console::Result& r) {
    std::size_t pos = 0;
    const std::string& out = r.output;
    while (pos < out.size()) {   // one log row per output line, an "error:" result in red
        std::size_t nl = out.find('\n', pos);
        ConsoleLog("[console] " + out.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos), r.ok ? 0 : 2);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
}

// Up / Down walk the history, Tab completes the command or variable name (ConsoleInput does both).
int CmdLineCallback(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory && data->EventFlag != ImGuiInputTextFlags_CallbackCompletion)
        return 0;
    g_cmdLine.text.assign(data->Buf, (std::size_t)data->BufTextLen);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        if (data->EventKey == ImGuiKey_UpArrow) g_cmdLine.HistoryPrev();
        else if (data->EventKey == ImGuiKey_DownArrow) g_cmdLine.HistoryNext();
    } else {
        const std::vector<std::string> m = g_cmdLine.Complete();
        if (m.size() > 1) {   // several: show them in the log
            std::string list;
            for (const std::string& n : m) { if (!list.empty()) list += "  "; list += n; }
            ConsoleLog("[console] " + list);
        }
    }
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, g_cmdLine.text.c_str());
    return 0;
}

// The one-line command box under the log. Enter runs it.
void DrawCommandLine() {
    static char buf[256] = "";
    static bool refocus = false;
    ImGui::SetNextItemWidth(-1.0f);
    if (refocus) { ImGui::SetKeyboardFocusHere(); refocus = false; }
    const ImGuiInputTextFlags fl = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
                                   ImGuiInputTextFlags_CallbackCompletion;
    if (ImGui::InputTextWithHint("##ccmd", "Command (help, list, time.stats, game.speed 0.5 ...)  Tab completes, Up/Down history",
                                 buf, sizeof(buf), fl, CmdLineCallback)) {
        g_cmdLine.text = buf;
        buf[0] = '\0';
        refocus = true;   // keep typing after Enter
        ConsoleRunLine(g_cmdLine.text);
        g_cmdLine.text.clear();
    }
}
}  // namespace

void ConsoleRunLine(const std::string& line) {
    g_cmdLine.text = line;
    if (line.find_first_not_of(" \t") == std::string::npos) { g_cmdLine.text.clear(); return; }
    ConsoleLog("[console] > " + line);
    LogResult(g_cmdLine.Submit());
}

std::unique_ptr<okay::LoopConsole> ConsoleAttachHost(okay::GameLoop& loop, int argc, char** argv) {
    okay::consolehost::RegisterStandard();
    std::unique_ptr<okay::LoopConsole> cmds(new okay::LoopConsole(loop));
    okay::CommandLine cl;
    okay::consolehost::DeclareOptions(cl);
    cl.AllowUnknown();
    if (!cl.Parse(argc, argv)) ConsoleLog("[console] command line: " + cl.Error(), 1);
    for (const std::string& a : cl.GetAll("cvar")) ConsoleLog("[console] --cvar " + a);
    for (const std::string& w : okay::consolehost::ApplyCvarArgs(cl, true)) ConsoleLog("[console] " + w, 1);
    return cmds;
}


void DrawConsole() {
    static char filter[96] = "";
    static bool autoScroll = true;
    static bool showInfo = true, showWarn = true, showError = true;
    static std::uint64_t selectedSeq = ~0ull;
    static int catSel = 0;

    char conTitle[64];
    // The title carries the counts; the "###Console" id keeps it one window (and one dock tab) while they change.
    if (g_consoleCounts[2] > 0)
        std::snprintf(conTitle, sizeof(conTitle), "Console  [x %d]###Console", g_consoleCounts[2]);
    else if (g_consoleCounts[1] > 0)
        std::snprintf(conTitle, sizeof(conTitle), "Console  [! %d]###Console", g_consoleCounts[1]);
    else
        std::snprintf(conTitle, sizeof(conTitle), "Console###Console");
    g_model.SetPauseOnError(g_errorPause);
    if (g_model.ConsumePauseRequest()) g_paused = true;

    if (ImGui::Begin(conTitle, &g_showConsole)) {
        const ImVec4 cInfo(0.82f, 0.84f, 0.88f, 1.0f);
        const ImVec4 cWarn(0.95f, 0.80f, 0.35f, 1.0f);
        const ImVec4 cErr (0.96f, 0.45f, 0.42f, 1.0f);
        const ImGuiStyle& cst = ImGui::GetStyle();

        std::vector<std::string> cats;
        cats.push_back("All");
        {
            std::set<std::string> seen;
            for (const okay::ConsoleEntry& e : g_model.Entries())
                if (!e.category.empty() && seen.insert(e.category).second) cats.push_back(e.category);
        }
        if (g_preferPending) {
            catSel = 0;
            for (int i = 1; i < (int)cats.size(); ++i)
                if (cats[i] == g_preferCategory) { catSel = i; break; }
            g_preferPending = false;
        }
        if (catSel < 0 || catSel >= (int)cats.size()) catSel = 0;

        const float catW = ImGui::GetFontSize() * 8.0f;   // (128 at 100%; it grows with the UI scale as its text does)
        auto pillW = [&](int count) {
            char b[16]; std::snprintf(b, sizeof(b), "%d", count);
            return ImGui::CalcTextSize(b).x + ImGui::GetFontSize() * 0.9f + cst.FramePadding.x * 2.0f;
        };
        float moreW = ImGui::GetFrameHeight();
        const float collapseW = ImGui::CalcTextSize("Collapse").x + cst.FramePadding.x * 2.0f;
        // The search box takes what the tools leave; when that is too little to read its hint it gets a row of its own above them,
        // and when the tools do not fit that row either the level pills and Collapse move into the "..." menu from the right
        // (okay::edlayout::PlanSearchRow: the tools ran past the panel's right edge at 125% and 150%).
        const float clearW = ImGui::GetFrameHeight();
        const float fixedW = clearW + catW + moreW + cst.ItemSpacing.x * 3.0f;   // Clear, the category list, "..." and their gaps
        std::vector<okay::edlayout::ToolbarItem> movable;                         // the three level pills, then Collapse
        for (int k = 0; k < 3; ++k) { const float w = pillW(g_consoleCounts[k]); movable.push_back({w, w, 0}); }
        movable.push_back({collapseW, collapseW, 1});
        const okay::edlayout::SearchRow sr = okay::edlayout::PlanSearchRow(ImGui::GetContentRegionAvail().x, fixedW, movable,
                                                                          cst.ItemSpacing.x * 0.5f, cst.ItemSpacing.x, ImGui::GetFontSize() * 7.0f);
        const ImVec4 levelCol[3] = {cInfo, cWarn, cErr};
        bool* const levelOn[3] = {&showInfo, &showWarn, &showError};
        static const char* const kPillId[3] = {"##cinfo", "##cwarn", "##cerr"};
        static const char* const kPillTip[3] = {"Show / hide messages", "Show / hide warnings", "Show / hide errors"};
        static const char* const kLevelName[3] = {"Messages", "Warnings", "Errors"};
        if (sr.ownRow) SearchField("##cfilter", filter, sizeof(filter), "Search log", sr.searchW);
        if (IconButton("##cclear", TbIcon::Clear, "Clear the console")) { ConsoleClear(); selectedSeq = ~0ull; }
        ImGui::SameLine();
        if (!sr.ownRow) { SearchField("##cfilter", filter, sizeof(filter), "Search log", sr.searchW); ImGui::SameLine(); }
        ImGui::SetNextItemWidth(catW);
        if (ImGui::BeginCombo("##ccat", cats[catSel].c_str())) {
            for (int i = 0; i < (int)cats.size(); ++i) {
                if (ImGui::Selectable(cats[i].c_str(), catSel == i)) catSel = i;
                if (catSel == i) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show one category");

        auto pill = [&](const char* id, bool& on, const ImVec4& col, int count, const char* tip) {
            char buf[32]; std::snprintf(buf, sizeof(buf), "%d%s", count, id);
            float dotR = ImGui::GetFontSize() * 0.2f;
            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(1.0f, 0.5f));
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(on ? ImGuiCol_ButtonActive : ImGuiCol_FrameBg));
            ImGui::PushStyleColor(ImGuiCol_Text, on ? col : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::Button(buf, ImVec2(pillW(count), 0))) on = !on;
            ImGui::PopStyleColor(2);
            ImGui::PopStyleVar();
            ImVec2 mn = ImGui::GetItemRectMin();
            ImGui::GetWindowDrawList()->AddCircleFilled(
                ImVec2(mn.x + cst.FramePadding.x + dotR, (mn.y + ImGui::GetItemRectMax().y) * 0.5f), dotR,
                ImGui::GetColorU32(on ? col : ImVec4(col.x, col.y, col.z, 0.35f)));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
        };
        bool firstPill = true;
        for (int k = 0; k < 3; ++k) {
            if (!sr.tools.shown[(std::size_t)k]) continue;   // (in the "..." menu)
            ImGui::SameLine(0, firstPill ? -1.0f : cst.ItemSpacing.x * 0.5f);
            pill(kPillId[k], *levelOn[k], levelCol[k], g_consoleCounts[k], kPillTip[k]);
            firstPill = false;
        }
        if (sr.tools.shown[3]) {   // Collapse: lit while on, remembered between sessions (okay_settings.txt)
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(g_consoleCollapse ? ImGuiCol_ButtonActive : ImGuiCol_FrameBg));
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(g_consoleCollapse ? ImGuiCol_Text : ImGuiCol_TextDisabled));
            if (ImGui::Button("Collapse##ccollapse", ImVec2(collapseW, 0))) { g_consoleCollapse = !g_consoleCollapse; SaveSettings(); }
            ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Merge identical messages into one row with a count");
        }
        ImGui::SameLine();
        if (IconButton("##cmore", TbIcon::More, "Console options")) ImGui::OpenPopup("##conopts");
        if (ImGui::BeginPopup("##conopts")) {
            if (sr.tools.overflowed > 0) {   // the tools the narrow row had no room for
                for (int k = 0; k < 3; ++k) {
                    if (sr.tools.shown[(std::size_t)k]) continue;
                    char lbl[48]; std::snprintf(lbl, sizeof(lbl), "%s (%d)", kLevelName[k], g_consoleCounts[k]);
                    ImGui::MenuItem(lbl, nullptr, levelOn[k]);
                }
                if (!sr.tools.shown[3] && ImGui::MenuItem("Collapse identical messages", nullptr, &g_consoleCollapse)) SaveSettings();
                ImGui::Separator();
            }
            ImGui::MenuItem("Auto-scroll", nullptr, &autoScroll);
            ImGui::MenuItem("Clear on Play", nullptr, &g_clearConsoleOnPlay);
            ImGui::MenuItem("Pause on error", nullptr, &g_errorPause);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Pause Play mode whenever a new error is logged");
            ImGui::Separator();
            if (ImGui::MenuItem("Copy all")) ImGui::SetClipboardText(g_model.CopyAll().c_str());
            if (ImGui::MenuItem("Save to Logs/console_log.txt")) SaveConsoleLog(g_model.CopyAll(false));
            ImGui::EndPopup();
        }
        ImGui::Separator();

        okay::ConsoleFilter f;
        f.levelMask = 0;
        if (showInfo) f.levelMask |= okay::ConsoleModel::LevelBit(okay::Log::Level::Info) |
                                     okay::ConsoleModel::LevelBit(okay::Log::Level::Trace);
        if (showWarn) f.levelMask |= okay::ConsoleModel::LevelBit(okay::Log::Level::Warning);
        if (showError) f.levelMask |= okay::ConsoleModel::LevelBit(okay::Log::Level::Error);
        f.text = filter;
        f.category = catSel == 0 ? std::string() : cats[catSel];
        g_model.SetFilter(f);
        g_model.SetCollapse(g_consoleCollapse);
        const std::vector<okay::ConsoleRow> rows = g_model.Rows();

        float detailsH = 90.0f + ImGui::GetFrameHeightWithSpacing();   // the details and the command line under the log
        ImGui::BeginChild("log", ImVec2(0, -detailsH));
        ImGuiListClipper clipper;
        clipper.Begin((int)rows.size());
        const okay::ConsoleRow* selected = nullptr;
        // The level dot in front of each row and the room before the time (UI round 9: at 150% the dot touched the time, and it sat above
        // the row's middle). The time starts at least 6 px (times the UI scale) after the dot; at 100% it is where it was.
        const float rowDotR = ImGui::GetFontSize() * 0.22f;
        const int rowLead = okay::edlayout::LeadSpaces(UiPx(7.0f) + 2.0f * rowDotR + UiPx(6.0f), ImGui::CalcTextSize(" ").x, 5);
        while (clipper.Step())
        for (int vi = clipper.DisplayStart; vi < clipper.DisplayEnd; ++vi) {
            const okay::ConsoleRow& row = rows[(std::size_t)vi];
            const okay::ConsoleEntry& e = row.entry;
            const int lvl = FromLevel(e.level);
            ImVec2 rp = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Text, levelCol[lvl]);
            std::string label = RowLabel(row, rowLead) + "##c" + std::to_string(e.seq);
            const bool isSel = selectedSeq == e.seq;
            if (ImGui::Selectable(label.c_str(), isSel, 0, ImVec2(0, ImGui::GetTextLineHeight() + UiPx(10.0f)))) {   // the row's air grows with the UI scale
                selectedSeq = e.seq;
                if (e.source.Valid()) ActivateBoundConsoleSource(e.source);
            }
            if (selectedSeq == e.seq) selected = &row;
            {   // centred on the row as drawn (its box), level with the text
                const float dr = rowDotR;
                const float rowMidY = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(rp.x + dr + UiPx(7.0f), rowMidY), dr, ImGui::GetColorU32(levelCol[lvl]));
            }
            if (ImGui::BeginPopupContextItem()) {
                selectedSeq = e.seq;
                if (ImGui::MenuItem("Copy Entry"))
                    ImGui::SetClipboardText((ClockText(e.timeSec) + "  " + e.message).c_str());
                if (ImGui::MenuItem("Copy All Visible"))
                    ImGui::SetClipboardText(g_model.CopyAll().c_str());
                ImGui::EndPopup();
            }
            ImVec2 rmn = ImGui::GetItemRectMin(), rmx = ImGui::GetItemRectMax();
            ImDrawList* cdl = ImGui::GetWindowDrawList();
            if (lvl > 0) {
                const ImVec4& lc = levelCol[lvl];
                cdl->AddRectFilled(rmn, ImVec2(rmx.x, rmx.y),
                                   ImGui::GetColorU32(ImVec4(lc.x, lc.y, lc.z, lvl == 2 ? 0.09f : 0.05f)));
            }
            cdl->AddRectFilled(rmn, ImVec2(rmn.x + UiPx(3.0f), rmx.y), ImGui::GetColorU32(levelCol[lvl]));
            ImGui::PopStyleColor();
        }
        clipper.End();
        if (!selected)
            for (const okay::ConsoleRow& row : rows)
                if (row.entry.seq == selectedSeq) { selected = &row; break; }
        if (autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();

        DrawCommandLine();
        ImGui::Separator();
        ImGui::BeginChild("details", ImVec2(0, 0));
        if (selected) {
            const okay::ConsoleEntry& e = selected->entry;
            const int lvl = FromLevel(e.level);
            ImGui::PushStyleColor(ImGuiCol_Text, levelCol[lvl]);
            ImGui::TextWrapped("%s", e.message.c_str());
            ImGui::PopStyleColor();
            std::string when = ClockText(selected->repeat > 1 ? selected->lastTimeSec : e.timeSec);
            if (selected->repeat > 1) when += "  (" + std::to_string(selected->repeat) + " times, first at " + ClockText(e.timeSec) + ")";
            if (!e.category.empty())
                ImGui::TextDisabled("%s  [%s]  at %s", lvl == 2 ? "Error" : lvl == 1 ? "Warning" : "Info",
                                    e.category.c_str(), when.c_str());
            else
                ImGui::TextDisabled("%s at %s", lvl == 2 ? "Error" : lvl == 1 ? "Warning" : "Info", when.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy##cdet")) ImGui::SetClipboardText(e.message.c_str());
            std::string spath;
            int sline = 0;
            const bool scriptish = okayconsole::ScriptLink(e, spath, sline);   // shared with the OkayUI port of this panel
            if (scriptish) {
                ImGui::SameLine();
                char ob[64];
                std::snprintf(ob, sizeof(ob), sline > 0 ? "Open Script (line %d)##cdet" : "Open Script##cdet", sline);
                if (ImGui::SmallButton(ob)) OpenScriptFileInEditorAt(spath, sline > 0 ? sline : 1);
            }
        } else {
            ImGui::TextDisabled("Select a log entry to see details.");
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

} // namespace oked
