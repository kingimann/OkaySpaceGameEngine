// Script Editor (ScriptIdeApp.hpp): the sidebar. Its pages, picked from a strip of tabs at its top: Files (the project tree, with
// New File, New Folder, Rename, Delete and Reveal on a row's right-click menu and the buttons above it), Outline (the shown file's
// functions, classes and fields; a click goes there), Problems (the checks, the same list as the Problems panel), Search (Find in
// Files, the same search and results as its panel), Run (Run as, frames, arguments, working folder, the compiler, recent runs) and
// Examples (the shipped OkayScript examples). The sidebar is dragged wider or narrower at its right edge, collapsed to a thin rail
// (Alt+1 or its chevron), and its page and width are kept in the settings.
//
// Written from general editor behaviour (a side bar of pages beside the code) and the OkayUI interface; no code, names, icons or look
// from any other editor (rule 19a).
#include "ScriptIdeAppImpl.hpp"

namespace scriptide {

namespace {
const char* const kSideNames[ScriptIdeApp::Side_Count] = {"Files", "Outline", "Problems", "Search", "Run", "Examples"};
} // namespace

// The rail (the strip of page buttons at the sidebar's left, all that shows when it is folded) is sz.railW: 34 px at 100%. The widths
// follow the host's UI scale (UI round 11); a dragged width is kept in the settings at 100% and drawn at the scale, so the editor at
// 150% and the standalone program share one setting.
float ScriptIdeApp::Impl::sideWidthFor(float W) const {
    if (!settings.showTree) return std::min(sz.railW, W * 0.5f);
    const float lo = sz.sideMin, hi = std::max(lo, W * 0.6f);
    if (settings.sideWidth > 0) return std::min(hi, std::max(lo, px((float)settings.sideWidth)));
    return std::min(sz.sideMax, std::max(lo, W * 0.22f));
}

// ---- paths inside the project ------------------------------------------------------------------------------------------------

std::string ScriptIdeApp::Impl::relativeIn(const std::string& path) const {
    const std::string p = Normal(path);
    if (p == folder) return std::string();
    if (!folder.empty() && p.size() > folder.size() + 1 && p.compare(0, folder.size(), folder) == 0 && p[folder.size()] == '/')
        return p.substr(folder.size() + 1);
    return p;
}

bool ScriptIdeApp::Impl::insideProject(const std::string& path) const {
    if (folder.empty()) return false;
    const std::string p = Normal(path);
    return p.size() > folder.size() + 1 && p.compare(0, folder.size(), folder) == 0 && p[folder.size()] == '/';
}

namespace {
// A relative name a person typed: '\' as '/', no leading '/', no "." or ".." parts, no empty parts. "" when it is not one.
std::string CleanRelative(std::string rel) {
    for (char& c : rel) if (c == '\\') c = '/';
    while (!rel.empty() && (rel.front() == '/' || rel.front() == ' ')) rel.erase(rel.begin());
    while (!rel.empty() && (rel.back() == '/' || rel.back() == ' ')) rel.pop_back();
    if (rel.empty() || rel.find(':') != std::string::npos) return std::string();
    std::size_t start = 0;
    for (std::size_t i = 0; i <= rel.size(); ++i)
        if (i == rel.size() || rel[i] == '/') {
            const std::string part = rel.substr(start, i - start);
            if (part.empty() || part == "." || part == "..") return std::string();
            start = i + 1;
        }
    return rel;
}
} // namespace

bool ScriptIdeApp::Impl::createFileAt(const std::string& typed) {
    if (folder.empty()) { notice = "Open a folder first (File > Open Folder)"; return false; }
    const std::string rel = CleanRelative(typed);
    if (rel.empty()) { notice = "Not a file name inside the project: " + typed; return false; }
    const fs::path p = fs::u8path(folder) / fs::u8path(rel);
    std::error_code ec;
    if (fs::exists(p, ec)) { notice = rel + " is there already"; return false; }
    fs::create_directories(p.parent_path(), ec);
    if (!WriteText(p.u8string(), std::string())) { notice = "Could not make " + rel; return false; }
    madeFolders.erase(Normal(p.parent_path().u8string()));
    scan();
    treeSel = Normal(p.u8string());
    openFile(p.u8string(), 0);
    notice = "Made " + rel;
    return true;
}

bool ScriptIdeApp::Impl::createFolderAt(const std::string& typed) {
    if (folder.empty()) { notice = "Open a folder first (File > Open Folder)"; return false; }
    const std::string rel = CleanRelative(typed);
    if (rel.empty()) { notice = "Not a folder name inside the project: " + typed; return false; }
    const fs::path p = fs::u8path(folder) / fs::u8path(rel);
    std::error_code ec;
    if (fs::exists(p, ec)) { notice = rel + " is there already"; return false; }
    if (!fs::create_directories(p, ec) || ec) { notice = "Could not make the folder " + rel; return false; }
    madeFolders.insert(Normal(p.u8string()));
    treeSel = Normal(p.u8string());
    notice = "Made the folder " + rel + " (it shows in the tree until a script is in it)";
    return true;
}

bool ScriptIdeApp::Impl::renamePath(const std::string& path, const std::string& typed) {
    if (!insideProject(path)) { notice = "Only files and folders inside the project can be renamed here"; return false; }
    const std::string rel = CleanRelative(typed);
    if (rel.empty()) { notice = "Not a name inside the project: " + typed; return false; }
    const std::string from = Normal(path);
    const fs::path to = fs::u8path(folder) / fs::u8path(rel);
    const std::string toN = Normal(to.u8string());
    if (toN == from) return true;
    if (toN.size() > from.size() && toN.compare(0, from.size(), from) == 0 && toN[from.size()] == '/') { notice = "A folder cannot go inside itself"; return false; }
    std::error_code ec;
    if (fs::exists(to, ec)) { notice = rel + " is there already"; return false; }
    auto under = [&](const std::string& p) { return p == from || (p.size() > from.size() && p.compare(0, from.size(), from) == 0 && p[from.size()] == '/'); };
    for (const auto& d : docs)
        if (!d->path.empty() && under(d->path) && dirty(*d)) { notice = "Save " + d->label + " first: it has changes"; return false; }
    fs::create_directories(to.parent_path(), ec);
    fs::rename(fs::u8path(from), to, ec);
    if (ec) { notice = "Could not rename " + relativeIn(from) + ": " + ec.message(); return false; }
    // open tabs follow the file: closed at the old name, opened at the new one
    std::vector<std::pair<std::string, int>> reopen;
    const std::string activeKey = activeDoc() ? activeDoc()->key : std::string();
    std::string newActive;
    for (int i = (int)docs.size() - 1; i >= 0; --i) {
        const Doc& d = *docs[(std::size_t)i];
        if (d.path.empty() || !under(d.path)) continue;
        const std::string moved = toN + d.path.substr(from.size());
        if (d.key == activeKey) newActive = moved;
        reopen.push_back({moved, d.code.Edit().Caret().line + 1});
        docs.erase(docs.begin() + i);
        if (active >= (int)docs.size()) active = (int)docs.size() - 1;
        else if (active > i) --active;
    }
    for (const auto& r : reopen) openFile(r.first, r.second);
    if (!newActive.empty()) showKey(newActive, 0);
    std::set<std::string> made;
    for (const std::string& f : madeFolders) made.insert(under(f) ? toN + f.substr(from.size()) : f);
    madeFolders.swap(made);
    treeSel = toN;
    scan();
    indexedScripts.clear();
    notice = "Renamed " + relativeIn(from) + " to " + rel;
    return true;
}

bool ScriptIdeApp::Impl::deletePath(const std::string& path) {
    if (!insideProject(path)) { notice = "Only files and folders inside the project can be deleted here"; return false; }
    const std::string p = Normal(path);
    const std::string rel = relativeIn(p);
    if (rel == ".okay" || rel.rfind(".okay/", 0) == 0) { notice = "The project's .okay folder (Local History) is not deleted here"; return false; }
    std::error_code ec;
    const fs::path fp = fs::u8path(p);
    // a Local History copy of every script first, so a deleted script can still be found and restored
    auto keep = [&](const fs::path& f) {
        bool ok = false;
        const std::string text = FileText(f.u8string(), ok);
        if (ok && !LanguageForPath(f.u8string()).empty()) history.Record(Normal(f.u8string()), text, now(), "Before delete");
    };
    if (fs::is_directory(fp, ec)) {
        for (fs::recursive_directory_iterator it(fp, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec)) keep(it->path());
    } else keep(fp);
    const std::uintmax_t n = fs::remove_all(fp, ec);
    if (ec || n == 0) { notice = "Could not delete " + rel + (ec ? ": " + ec.message() : std::string()); return false; }
    auto under = [&](const std::string& q) { return q == p || (q.size() > p.size() && q.compare(0, p.size(), p) == 0 && q[p.size()] == '/'); };
    for (int i = (int)docs.size() - 1; i >= 0; --i)
        if (!docs[(std::size_t)i]->path.empty() && under(docs[(std::size_t)i]->path)) {
            docs.erase(docs.begin() + i);
            if (active >= (int)docs.size()) active = (int)docs.size() - 1;
            else if (active > i) --active;
        }
    for (auto it = madeFolders.begin(); it != madeFolders.end();) it = under(*it) ? madeFolders.erase(it) : std::next(it);
    if (under(treeSel)) treeSel.clear();
    scan();
    indexedScripts.clear();
    notice = "Deleted " + rel + " (scripts keep a Local History copy)";
    return true;
}

void ScriptIdeApp::Impl::openFileOp(int op, const std::string& path) {
    if (folder.empty()) { notice = "Open a folder first (File > Open Folder)"; return; }
    fileOp = op;
    fileOpPath = path;
    fileOpFocus = true;
    std::string start;
    if (op == 1 || op == 2) {   // in the selected folder, or the selected file's folder
        std::error_code ec;
        std::string base = path.empty() ? std::string() : relativeIn(path);
        if (!path.empty() && !fs::is_directory(fs::u8path(path), ec)) {
            const std::size_t slash = base.find_last_of('/');
            base = slash == std::string::npos ? std::string() : base.substr(0, slash);
        }
        if (!path.empty() && !insideProject(path)) base.clear();
        start = (base.empty() ? std::string() : base + "/") + (op == 1 ? "NewScript.okay" : "NewFolder");
    } else if (op == 3) start = relativeIn(path);
    std::snprintf(fileOpBuf, sizeof fileOpBuf, "%s", start.c_str());
}

void ScriptIdeApp::Impl::treeRowMenu(const TreeRow& r) {
    if (!UI::BeginPopupContextItem(("##rowmenu" + r.path).c_str())) return;
    treeSel = r.path;
    if (!r.folder && UI::MenuItem("Open")) openFile(r.path, 0);
    if (UI::MenuItem("New File...")) openFileOp(1, r.path);
    if (UI::MenuItem("New Folder...")) openFileOp(2, r.path);
    UI::MenuSeparator();
    if (UI::MenuItem("Rename...")) openFileOp(3, r.path);
    if (UI::MenuItem("Delete...")) openFileOp(4, r.path);
    if (cfg.reveal) { UI::MenuSeparator(); if (UI::MenuItem("Reveal in File Manager")) cfg.reveal(r.path); }
    UI::EndPopup();
}

void ScriptIdeApp::Impl::drawFileOp(float X, float Y, float W, float H) {
    float bx = 0, by = 0;
    static const char* kTitle[5] = {"", "New File: its name in the project", "New Folder: its name in the project",
                                    "Rename or move (a name in the project)", "Delete"};
    const bool del = fileOp == 4;
    // 480 x 118 (104 to delete) at 100%; at least what the rows need at this UI scale (UI round 12)
    const float opLine = UI::GetTextLineHeight() + (UI::GetFrameHeightWithSpacing() - UI::GetFrameHeight());
    const float opRows = opLine + (del ? px(2.0f) + opLine : px(6.0f) + UI::GetFrameHeightWithSpacing()) + px(6.0f) + UI::GetFrameHeight();
    if (beginDialog(cfg.idPrefix + "_fileop", X, Y, W, H, px(480.0f), std::max(px(del ? 104.0f : 118.0f), std::ceil(px(12.0f) + opRows + px(4.0f))), bx, by)) {
        // UI round 21: the field and the texts are as wide as the box's inside (they were a fixed 450 px, in a box that gets
        // narrower with the app: under about 500 px the field ran out of the box)
        const float inner = okayscriptide::DialogInnerWidth(W, px(480.0f), uiScale);
        auto fitted = [&](const std::string& text, bool dim) { fittedLine(text, inner, std::string(), dim); };
        UI::SetCursorScreenPos(UI::Vec2(bx, by));
        int done = 0;   // 1 do it, 2 cancel
        if (del) {
            std::error_code ec;
            const bool dir = fs::is_directory(fs::u8path(fileOpPath), ec);
            fitted("Delete " + relativeIn(fileOpPath) + (dir ? " and everything in it?" : "?"), false);
            UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(2.0f)));
            fitted("Scripts keep a copy in Local History.", true);
            UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
            if (UI::Button("Delete##fileop")) done = 1;
        } else {
            fitted(kTitle[fileOp], false);
            UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
            UI::SetNextItemWidth(std::max(1.0f, std::min(px(450.0f), inner)));
            if (fileOpFocus) { UI::SetKeyboardFocusHere(); fileOpFocus = false; }
            const bool enter = UI::InputText("##fileopname", fileOpBuf, (int)sizeof fileOpBuf, UI::InputText_EnterReturnsTrue);
            UI::SetCursorScreenPos(UI::Vec2(bx, UI::GetCursorScreenPos().y + px(6.0f)));
            if (UI::Button(fileOp == 3 ? "Rename##fileop" : "Make##fileop") || enter) done = 1;
        }
        UI::SameLine();
        if (UI::Button("Cancel##fileop") || UI::IsKeyPressed(UI::KeyId_Escape, false)) done = 2;
        if (done == 1) {
            const int op = fileOp;
            fileOp = 0;
            bool ok = false;
            if (op == 1) ok = createFileAt(fileOpBuf);
            else if (op == 2) ok = createFolderAt(fileOpBuf);
            else if (op == 3) ok = renamePath(fileOpPath, fileOpBuf);
            else ok = deletePath(fileOpPath);
            if (!ok && op != 4) fileOp = op;   // a bad name: the box stays, the status line says why
        } else if (done == 2) fileOp = 0;
    }
    UI::End();
}

// ---- Outline ---------------------------------------------------------------------------------------------------------------

std::vector<std::string> ScriptIdeApp::Impl::outlineRows(std::vector<int>* lines) {
    std::vector<std::string> rows;
    Doc* d = activeDoc();
    if (!d) return rows;
    std::vector<Symbol> syms = outlineOf(*d);
    std::stable_sort(syms.begin(), syms.end(), [](const Symbol& a, const Symbol& b) { return a.line < b.line; });
    for (const Symbol& s : syms) {
        // a member ("Gun.Fire", "Script:Update") under its owner, by two spaces
        const bool member = s.display.find_first_of(".:") != std::string::npos && s.display != s.name;
        rows.push_back(std::string(member ? "  " : "") + s.kind + " " + (member ? s.name : s.display) + "  :" + std::to_string(s.line));
        if (lines) lines->push_back(s.line);
    }
    return rows;
}

void ScriptIdeApp::Impl::drawOutlinePage(float X, float Y, float W, float H, bool modal) {
    Doc* d = activeDoc();
    UI::SetCursorScreenPos(UI::Vec2(X + 8, Y + 6));
    UI::TextUnformatted(d ? Fit("Outline of " + d->label, W - 16).c_str() : "Outline");
    UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
    if (UI::BeginChild((cfg.idPrefix + "_outline").c_str(), W - 8, std::max(20.0f, Y + H - UI::GetCursorScreenPos().y - 4), false)) {
        std::vector<int> lines;
        const std::vector<std::string> rows = outlineRows(&lines);
        if (!d) UI::TextDisabled("Open a script");
        else if (rows.empty()) UI::TextDisabled("No functions, classes or fields here");
        const int caretLine = d ? d->code.Edit().Caret().line + 1 : 0;
        int here = -1;   // the row the caret is in: the last one at or above it
        for (std::size_t i = 0; i < lines.size(); ++i) if (lines[i] <= caretLine) here = (int)i;
        const auto& dl = UI::GetWindowDrawList();
        // UI round 21: the kind's box and the row's offsets follow the text line's height (okayscriptide::FitOutlineRow; they were
        // 14 / 14 / 20 / 60 px at every size, so at 150% the letter was bigger than its box and touched the name)
        const float lineH = UI::GetTextLineHeight();
        const okayscriptide::OutlineRowFit of = okayscriptide::FitOutlineRow(lineH);
        int pick = -1;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const std::string& row = rows[i];
            const bool member = row.rfind("  ", 0) == 0;
            const char kind = row[member ? 2 : 0];
            const std::string name = row.substr(member ? 4 : 2, row.rfind("  :") - (member ? 4 : 2));
            if (UI::Selectable(("##outl" + std::to_string(i)).c_str(), (int)i == here) && !modal) pick = (int)i;
            const UI::Rect ir = UI::GetItemRect();
            const float x0 = ir.x + of.pad + (member ? of.memberIndent : 0.0f), cy = ir.y + ir.h * 0.5f, half = of.box * 0.5f;
            // the kind: a small coloured letter in a box (f function, C class or table, E enum, v field or variable)
            const UI::Color32 kc = kind == 'f' ? Rgb(220, 180, 100) : kind == 'C' ? Rgb(120, 180, 230) : kind == 'E' ? Rgb(180, 150, 230) : Rgb(130, 200, 150);
            dl->AddRect(UI::Vec2(x0, cy - half), UI::Vec2(x0 + of.box, cy + half), kc, std::round(of.box * 3.0f / 14.0f), 1.0f);
            const char kt[2] = {kind == 'C' ? 'C' : kind == 'E' ? 'E' : kind == 'f' ? 'f' : 'v', 0};
            dl->AddText(UI::Vec2(x0 + half - UI::CalcTextWidth(kt) * 0.5f, cy - lineH * 0.5f), kc, kt);
            const std::string ln = std::to_string(lines[i]);
            const float lnW = UI::CalcTextWidth(ln.c_str());
            const std::string shown = Fit(name, okayscriptide::OutlineNameRoom(of, ir.w, x0 + of.nameX - ir.x, lnW));
            dl->AddText(UI::Vec2(x0 + of.nameX, cy - lineH * 0.5f), kText, shown.c_str());
            dl->AddText(UI::Vec2(ir.x + ir.w - of.numberPad - lnW, cy - lineH * 0.5f), kDim, ln.c_str());
            if (shown != name && UI::IsItemHovered()) UI::SetTooltip("%s, line %d", TipLines(name).c_str(), lines[i]);
        }
        if (pick >= 0 && d) { notePlace(); d->gotoLine = lines[(std::size_t)pick]; outlineSel = pick; }
    }
    UI::EndChild();
}

// ---- Problems and Search: the panels' lists, drawn in the sidebar too --------------------------------------------------------------

// UI round 21: one row for the Problems list, Find results and Uses (okayscriptide::FitListRow). The rows were one long line,
// "warning line 12: message" or "path:line   code": in the sidebar the first words took the room and the message, the part that
// matters, was cut with no tooltip, and errors and warnings looked the same. Now: a mark in the error or warning colour, the
// message (or the line of code) first and fitted, where it is dim at the right, and all of it in a tooltip.
bool ScriptIdeApp::Impl::drawListRow(const std::string& id, const okayscriptide::ListRowWords& w, bool selected) {
    const bool clicked = UI::Selectable(id.c_str(), selected);
    const UI::Rect ir = UI::GetItemRect();
    const auto& dl = UI::GetWindowDrawList();
    const float lineH = UI::GetTextLineHeight(), ty = ir.y + (ir.h - lineH) * 0.5f;
    const okayscriptide::ListRowFit f = okayscriptide::FitListRow(ir.w, lineH, w.mark != okayscriptide::ListMark_None, UI::CalcTextWidth(w.main.c_str()),
                                                                 UI::CalcTextWidth(w.right.c_str()), UI::CalcTextWidth(w.rightShort.c_str()), uiScale);
    if (f.markR > 0.0f)
        dl->AddCircleFilled(UI::Vec2(ir.x + f.markX, ir.y + ir.h * 0.5f), f.markR,
                            w.mark == okayscriptide::ListMark_Error ? kError : kWarn);
    dl->AddText(UI::Vec2(ir.x + f.mainX, ty), kText, Fit(w.main, f.mainW).c_str());
    if (f.right) dl->AddText(UI::Vec2(ir.x + f.rightX, ty), kDim, (f.right == 2 ? w.right : w.rightShort).c_str());
    if (!w.tip.empty() && UI::IsItemHovered()) UI::SetTooltip("%s", w.tip.c_str());
    return clicked;
}
// In a narrow list (the sidebar) a row has no room for "Player.okay:12" beside its text, and a line number alone does not say
// which file: the file's name stands once, dim, above its rows (okayscriptide::ListGroupsByFile); its path is its tooltip.
void ScriptIdeApp::Impl::drawListFile(const std::string& file, std::string& last) {
    if (file == last) return;
    last = file;
    const UI::Vec2 at = UI::GetCursorScreenPos();
    UI::SetCursorScreenPos(UI::Vec2(at.x + px(6.0f), at.y));
    fittedLine(okayscriptide::ListRowFileName(file), UI::GetContentRegionAvail().x - px(8.0f), file, true);
}

void ScriptIdeApp::Impl::drawProblemsList(const std::string& id, float X, float W, float bottom, bool modal) {
    const Doc* d = activeDoc();
    UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
    if (UI::BeginChild(id.c_str(), W - 8, std::max(20.0f, bottom - UI::GetCursorScreenPos().y - 4), false)) {
        if ((!d || d->problems.empty()) && projectProblems.empty()) UI::TextDisabled("No problems");
        int go = 0;
        if (d)
            for (std::size_t i = 0; i < d->problems.size(); ++i) {
                const Diagnostic& p = d->problems[i];
                if (drawListRow("##pr" + std::to_string(i), okayscriptide::MakeProblemRow(p.severity, p.line, p.message)) && !modal) go = std::max(1, p.line);
            }
        if (go > 0 && activeDoc()) activeDoc()->gotoLine = go;
        // Check All Scripts: every other file's problems below the shown one's
        std::string goFile, lastFile;
        int goLine = 0, row = 0;
        const bool byFile = okayscriptide::ListGroupsByFile(UI::GetContentRegionAvail().x, uiScale);   // the sidebar
        for (const auto& kv : projectProblems) {
            if (d && (kv.first == d->path || kv.first == d->key)) continue;
            for (const Diagnostic& p : kv.second) {
                okayscriptide::ListRowWords words = okayscriptide::MakeProblemRow(p.severity, p.line, p.message, relative(kv.first));
                if (byFile) { drawListFile(relative(kv.first), lastFile); words.right = words.rightShort; }
                if (drawListRow("##pp" + std::to_string(row++), words) && !modal) {
                    goFile = kv.first;
                    goLine = std::max(1, p.line);
                }
            }
        }
        if (!goFile.empty()) jumpTo(goFile, goLine);
    }
    UI::EndChild();
}

void ScriptIdeApp::Impl::drawFindResults(const std::string& id, float X, float W, float bottom, bool modal) {
    UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
    if (UI::BeginChild(id.c_str(), W - 8, std::max(20.0f, bottom - UI::GetCursorScreenPos().y - 4), false)) {
        if (!findError.empty()) {
            const std::string bad = "Bad pattern: " + findError, shown = Fit(bad, UI::GetContentRegionAvail().x);
            UI::TextColored(232, 102, 92, shown.c_str());
            if (shown != bad && UI::IsItemHovered()) UI::SetTooltip("%s", TipLines(bad).c_str());
        }
        const bool byFile = okayscriptide::ListGroupsByFile(UI::GetContentRegionAvail().x, uiScale);   // the sidebar's Search page
        std::string lastFile;
        for (std::size_t i = 0; i < findResults.size(); ++i) {
            const FileMatch& r = findResults[i];
            okayscriptide::ListRowWords words = okayscriptide::MakePlaceRow(relative(r.file), r.match.line, r.lineText);
            if (byFile) { drawListFile(relative(r.file), lastFile); words.right = words.rightShort; }
            if (drawListRow("##fr" + std::to_string(i), words) && !modal) {
                const std::string f = r.file;
                const int ln = r.match.line;
                openFile(f, ln);
            }
        }
    }
    UI::EndChild();
}

void ScriptIdeApp::Impl::drawSearchPage(float X, float Y, float W, float H, bool modal) {
    UI::SetCursorScreenPos(UI::Vec2(X + 8, Y + 6));
    UI::TextUnformatted("Find in Files");   // the feature's name, as in the bottom panel and the Edit menu (the rail calls the page "Search")
    UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 2));
    UI::SetNextItemWidth(W - 16);
    if (findFocus && panel != P_Find) { UI::SetKeyboardFocusHere(); findFocus = false; }
    const bool enter = UI::InputTextWithHint("##sidefind", "text to find (Enter)", findBuf, (int)sizeof findBuf, UI::InputText_EnterReturnsTrue);
    {   // the three options, with the same words and tooltips as the find bar and Find in Files; the short words when they save a
        // line (as the sidebar had them), and they wrap in a narrow sidebar
        float longW[3], shortW[3];
        findOptionWidths(longW, shortW);
        const okayscriptide::FindOptionsFit fit = okayscriptide::FitFindOptions(longW, shortW, px(8.0f), 0.0f, W - 16);
        const float top = UI::GetCursorScreenPos().y + 2, lineStep = UI::GetFrameHeight() + px(2.0f);
        for (int i = 0; i < 3; ++i)
            drawFindOption(i, "sf", findOpt, fit.shortWords, X + 8 + fit.flow.x[(std::size_t)i], top + lineStep * (float)fit.flow.line[(std::size_t)i]);
    }
    {   // UI round 21: Search, Replace... and the count wrap (in the sidebar at its narrowest "Replace..." was cut at the page's
        // edge and the count was not shown). While they fit on one line they are drawn as before; when they do not, the count
        // stays beside Search and Replace... goes under them (okayscriptide::FitFlow).
        const std::string count = std::to_string(findResults.size()) + " found";
        const float wSearch = smallButtonW("Search##sf"), wReplace = smallButtonW("Replace...##sf"), wCount = UI::CalcTextWidth(count.c_str());
        const float room = W - 16, gap = px(8.0f), top = UI::GetCursorScreenPos().y + 2;
        const char* replaceTip = "Open Find in Files at the bottom,\nwhere the found text can be replaced in every file";
        UI::SetCursorScreenPos(UI::Vec2(X + 8, top));
        if ((UI::SmallButton("Search##sf") || enter) && !modal) findInFiles(findBuf, findOpt);
        if (wSearch + gap + wReplace + gap + wCount <= room + 0.5f) {
            UI::SameLine();
            if (UI::SmallButton("Replace...##sf") && !modal) { panel = P_Find; }
            if (UI::IsItemHovered()) UI::SetTooltip("%s", replaceTip);
            UI::SameLine();
            UI::TextDisabled(count.c_str());
        } else {
            const float buttonH = UI::GetItemRect().h, step = buttonH + px(4.0f);
            const okayscriptide::FlowFit flow = okayscriptide::FitFlow({wSearch, wCount, wReplace}, gap, 0.0f, room);
            UI::SetCursorScreenPos(UI::Vec2(X + 8 + flow.x[1], top + step * (float)flow.line[1] + std::floor((buttonH - UI::GetTextLineHeight()) * 0.5f)));
            UI::TextDisabled(count.c_str());
            UI::SetCursorScreenPos(UI::Vec2(X + 8 + flow.x[2], top + step * (float)flow.line[2]));
            if (UI::SmallButton("Replace...##sf") && !modal) { panel = P_Find; }
            if (UI::IsItemHovered()) UI::SetTooltip("%s", replaceTip);
        }
    }
    drawFindResults(cfg.idPrefix + "_sidefind", X, W, Y + H, modal);
}

// ---- Examples ----------------------------------------------------------------------------------------------------------------

std::string ScriptIdeApp::Impl::examplesRoot() const {
    if (!cfg.examplesFolder.empty()) return cfg.examplesFolder;
    std::error_code ec;
    fs::path at = fs::u8path(cfg.exeFolder.empty() ? okayproc::ExecutableFolder() : cfg.exeFolder);
    // beside the program, one up (the Windows package: Tools\..\examples), and further up (a build tree inside a checkout)
    for (int up = 0; up < 6 && !at.empty(); ++up) {
        const fs::path e = at / "examples";
        if (fs::is_directory(e / "okayscript_native", ec) || fs::is_directory(e / "scripting", ec)) return Normal(e.u8string());
        const fs::path parent = at.parent_path();
        if (parent == at) break;
        at = parent;
    }
    return std::string();
}

std::vector<std::string> ScriptIdeApp::Impl::exampleFiles() const {
    std::vector<std::string> out;
    const std::string root = examplesRoot();
    if (root.empty()) return out;
    std::error_code ec;
    std::vector<fs::path> dirs;
    for (fs::directory_iterator it(fs::u8path(root), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec) && it->path().filename().u8string().rfind("okayscript", 0) == 0) dirs.push_back(it->path());
    dirs.push_back(fs::u8path(root) / "scripting" / "okayscript");   // the game script examples
    std::sort(dirs.begin(), dirs.end());
    for (const fs::path& dir : dirs) {
        std::vector<std::string> files;
        for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
            if (it->is_regular_file(ec) && it->path().extension() == ".okay") files.push_back(Normal(it->path().u8string()));
        }
        std::sort(files.begin(), files.end());
        out.insert(out.end(), files.begin(), files.end());
    }
    return out;
}

void ScriptIdeApp::Impl::drawExamplesPage(float X, float Y, float W, float H, bool modal) {
    UI::SetCursorScreenPos(UI::Vec2(X + 8, Y + 6));
    UI::TextUnformatted("OkayScript examples");
    UI::SetCursorScreenPos(UI::Vec2(X + 8, UI::GetCursorScreenPos().y + 2));
    UI::TextDisabled("Click one to open it, then Run (F5)");
    UI::SetCursorScreenPos(UI::Vec2(X + 4, UI::GetCursorScreenPos().y + 2));
    if (UI::BeginChild((cfg.idPrefix + "_examples").c_str(), W - 8, std::max(20.0f, Y + H - UI::GetCursorScreenPos().y - 4), false)) {
        static std::vector<std::pair<std::string, RunKind>> cache;   // listed again (and each file's kind) once a second at most
        static double cachedAt = -10.0;
        static std::string cachedRoot;
        const std::string root = examplesRoot();
        if (UI::GetTime() - cachedAt > 1.0 || root != cachedRoot) {
            cache.clear();
            for (const std::string& f : exampleFiles()) { bool ok = false; cache.push_back({f, DetectRunKind("okayscript", FileText(f, ok))}); }
            cachedAt = UI::GetTime();
            cachedRoot = root;
        }
        if (cache.empty()) UI::TextDisabled(root.empty() ? "No examples folder beside this program" : "No .okay files in the examples folder");
        std::string lastDir;
        int pick = -1;
        for (std::size_t i = 0; i < cache.size(); ++i) {
            const std::string& f = cache[i].first;
            std::string rel = f.size() > root.size() + 1 ? f.substr(root.size() + 1) : f;
            const std::size_t slash = rel.find_last_of('/');
            const std::string dir = slash == std::string::npos ? std::string() : rel.substr(0, slash);
            if (dir != lastDir) { UI::TextDisabled(dir.c_str()); lastDir = dir; }
            UI::Indent(10.0f);
            const std::string label = rel.substr(slash == std::string::npos ? 0 : slash + 1) +
                                      (cache[i].second == RunKind::Program ? "   program" : cache[i].second == RunKind::Module ? "   module" : "   game script") + "##ex" + std::to_string(i);
            if (UI::Selectable(label.c_str(), activeDoc() && activeDoc()->path == f) && !modal) pick = (int)i;
            UI::Unindent(10.0f);
        }
        if (pick >= 0) openFile(cache[(std::size_t)pick].first, 0);
    }
    UI::EndChild();
}

// ---- the sidebar ---------------------------------------------------------------------------------------------------------------

void ScriptIdeApp::Impl::drawSideSplitter(float X, float Y, float H, float W, bool modal) {
    // a thin grip on the sidebar's right edge: drag it to make the sidebar wider or narrower
    UI::BareNextWindow();
    if (UI::Begin((cfg.idPrefix + "_sidegrip").c_str(), X - 3, Y, 6, H)) {
        UI::SetCursorScreenPos(UI::Vec2(X - 3, Y));
        UI::InvisibleButton("##sidegrip", 6, H);
        const bool hot = UI::IsItemHovered() || UI::IsItemActive();
        if (hot) UI::SetMouseCursor(UI::MouseCursor_ResizeEW);
        if (UI::IsItemActive() && !modal) {
            const float mx = UI::GetMousePos().x;
            if (!sideDragging) { sideDragging = true; sideDragStartX = mx; sideDragStartW = W; }
            settings.sideWidth = (int)std::max(170.0f, (sideDragStartW + (mx - sideDragStartX)) / uiScale);   // kept at 100%
        } else if (sideDragging) {
            sideDragging = false;
            saveSettings();
        }
        if (hot) UI::GetWindowDrawList()->AddRectFilled(UI::Vec2(X - 2, Y), UI::Vec2(X + 1, Y + H), kAccent);
    }
    UI::End();
}

namespace {
// The page buttons' pictures, drawn with lines and shapes in a square of `r` around `c` (our own simple marks).
void DrawPageIcon(const OkayUI::DrawList& dl, int page, UI::Vec2 c, UI::Color32 col, float k) {
    // Written for 100% (a square of 8 px around `c`, 1.5-px strokes); `k` is the host's UI scale (UI round 11), 1 in the standalone
    // program. P(dx, dy) is a point dx, dy pixels (at 100%) from the middle.
    const float r = 8.0f, t = 1.5f * k;
    auto P = [&](float dx, float dy) { return UI::Vec2(c.x + dx * k, c.y + dy * k); };
    switch (page) {
        case ScriptIdeApp::Side_Files:      // a folder
            dl.AddRect(P(-r, -r + 4), P(r, r - 1), col, 2.0f * k, t);
            dl.AddLine(P(-r, -r + 4), P(-r + 2, -r + 1), col, t);
            dl.AddLine(P(-r + 2, -r + 1), P(-1, -r + 1), col, t);
            dl.AddLine(P(-1, -r + 1), P(1, -r + 4), col, t);
            break;
        case ScriptIdeApp::Side_Outline:    // a list of members: dots and lines, the inner ones indented
            for (int i = 0; i < 3; ++i) {
                const float y = -6 + 6.0f * (float)i, x = -r + (i ? 4.0f : 0.0f);
                dl.AddRectFilled(P(x, y - 1.5f), P(x + 3, y + 1.5f), col);
                dl.AddLine(P(x + 6, y), P(r, y), col, t);
            }
            break;
        case ScriptIdeApp::Side_Problems:   // a warning triangle with a mark
            dl.AddTriangle(P(0, -r), P(r, r - 1), P(-r, r - 1), col, t);
            dl.AddLine(P(0, -3), P(0, 2), col, t);
            dl.AddRectFilled(P(-0.75f, 4), P(0.75f, 5.5f), col);
            break;
        case ScriptIdeApp::Side_Search:     // a magnifying glass
            dl.AddCircle(P(-2, -2), 5.5f * k, col, 16, t);
            dl.AddLine(P(2, 2), P(r, r), col, 2.0f * k);
            break;
        case ScriptIdeApp::Side_Run:        // a play triangle
            dl.AddTriangleFilled(P(-5, -r + 1), P(-5, r - 1), P(7, 0), col);
            break;
        case ScriptIdeApp::Side_Examples:   // an open book
            dl.AddLine(P(0, -r + 3), P(0, r - 1), col, t);
            dl.AddQuad(P(-r, -r + 1), P(0, -r + 3), P(0, r - 1), P(-r, r - 3), col, t);
            dl.AddQuad(P(0, -r + 3), P(r, -r + 1), P(r, r - 3), P(0, r - 1), col, t);
            break;
        default: break;
    }
}
} // namespace

void ScriptIdeApp::Impl::drawSide(float X, float Y, float W, float H, bool modal) {
    const std::string pre = cfg.idPrefix;
    if (settings.sideTab < 0 || settings.sideTab >= ScriptIdeApp::Side_Count) settings.sideTab = 0;
    // the page buttons, one under the other at the left; a click on the page shown folds the sidebar, any other shows it
    const float railW = std::min(sz.railW, W);
    if (okayuiapp::BeginFilled(pre + "_siderail", X, Y, railW, H, kStrip)) {
        const auto& dl = UI::GetWindowDrawList();
        dl->AddLine(UI::Vec2(X + railW - 1, Y), UI::Vec2(X + railW - 1, Y + H), kLine);
        const float bh = sz.railButtonH;
        for (int t = 0; t < ScriptIdeApp::Side_Count; ++t) {
            const float y = Y + px(4) + bh * (float)t;
            UI::SetCursorScreenPos(UI::Vec2(X, y));
            const bool clicked = UI::InvisibleButton(("##sidepage" + std::to_string(t)).c_str(), railW - 1, bh);
            const bool on = settings.showTree && settings.sideTab == t, hover = UI::IsItemHovered();
            if (hover) {
                std::string tip = kSideNames[t];
                if (t == ScriptIdeApp::Side_Problems) {
                    const Doc* d = activeDoc();
                    std::size_t n = d ? d->problems.size() : 0;
                    for (const auto& kv : projectProblems) if (!d || (kv.first != d->path && kv.first != d->key)) n += kv.second.size();
                    tip += " (" + std::to_string(n) + ")";
                }
                if (on) tip += " (click again to fold the sidebar; Alt+1)";
                UI::SetTooltip("%s", tip.c_str());
            }
            if (on || hover) dl->AddRectFilled(UI::Vec2(X + px(3), y + px(2)), UI::Vec2(X + railW - px(4), y + bh - px(2)), on ? kTabOn : kHover, px(4.0f));
            if (on) dl->AddRectFilled(UI::Vec2(X, y + px(6)), UI::Vec2(X + 2.5f * sz.iconScale, y + bh - px(6)), kAccent);
            UI::Color32 col = on ? kText : kDim;
            if (t == ScriptIdeApp::Side_Run && proc) col = kAdd;   // something runs
            DrawPageIcon(*dl, t, UI::Vec2(X + railW * 0.5f, y + bh * 0.5f), col, sz.iconScale);
            if (t == ScriptIdeApp::Side_Problems) {   // a dot when the shown file has an error
                const Doc* d = activeDoc();
                const bool err = d && std::any_of(d->problems.begin(), d->problems.end(), [](const Diagnostic& p) { return p.severity == 0; });
                if (err) dl->AddCircleFilled(UI::Vec2(X + railW - px(9), y + px(9)), 3.0f * sz.iconScale, kError);
            }
            if (clicked && !modal) {
                if (on) settings.showTree = false;
                else { settings.showTree = true; settings.sideTab = t; if (t == ScriptIdeApp::Side_Search) findFocus = true; }
                saveSettings();
            }
        }
    }
    UI::End();
    if (!settings.showTree || W <= railW + 20) return;
    const float px = X + railW, pw = W - railW;
    if (settings.sideTab == ScriptIdeApp::Side_Files) { drawTree(px, Y, pw, H, modal); return; }
    if (okayuiapp::BeginFilled(pre + "_sidepage", px, Y, pw, H, kPanel)) {
        UI::GetWindowDrawList()->AddLine(UI::Vec2(px + pw - 2, Y), UI::Vec2(px + pw - 2, Y + H), kLine);
        switch (settings.sideTab) {
            case ScriptIdeApp::Side_Outline: drawOutlinePage(px, Y, pw - 2, H, modal); break;
            case ScriptIdeApp::Side_Problems: {
                const Doc* d = activeDoc();
                UI::SetCursorScreenPos(UI::Vec2(px + 8, Y + 6));
                UI::TextUnformatted(d ? Fit("Problems in " + d->label, pw - 16).c_str() : "Problems");
                UI::SetCursorScreenPos(UI::Vec2(px + 8, UI::GetCursorScreenPos().y + 2));
                if (UI::SmallButton("Check All Scripts##side") && !modal && !folder.empty() && !checkAll) startCheckAll();
                drawProblemsList(pre + "_sideprob", px, pw - 2, Y + H, modal);
                break;
            }
            case ScriptIdeApp::Side_Search: drawSearchPage(px, Y, pw - 2, H, modal); break;
            case ScriptIdeApp::Side_Run: drawRunPage(px, Y, pw - 2, H, modal); break;
            case ScriptIdeApp::Side_Examples: drawExamplesPage(px, Y, pw - 2, H, modal); break;
            default: break;
        }
    }
    UI::End();
}

// ---- ScriptIdeApp ------------------------------------------------------------------------------------------------------------

void ScriptIdeApp::ShowSideTab(int tab) {
    m->settings.sideTab = std::min(std::max(tab, 0), (int)Side_Count - 1);
    m->settings.showTree = true;
    m->saveSettings();
}
int ScriptIdeApp::SideTabShown() const { return m->settings.showTree ? m->settings.sideTab : -1; }
std::vector<std::string> ScriptIdeApp::OutlineRows() { return m->outlineRows(nullptr); }
bool ScriptIdeApp::OpenOutlineRow(std::size_t index) {
    std::vector<int> lines;
    m->outlineRows(&lines);
    Impl::Doc* d = m->activeDoc();
    if (!d || index >= lines.size()) return false;
    m->notePlace();
    d->gotoLine = lines[index];
    return true;
}
std::vector<std::string> ScriptIdeApp::ExampleFiles() { return m->exampleFiles(); }
bool ScriptIdeApp::OpenExample(std::size_t index) {
    const std::vector<std::string> files = m->exampleFiles();
    return index < files.size() && m->openFile(files[index], 0);
}
bool ScriptIdeApp::CreateFileAt(const std::string& relative) { return m->createFileAt(relative); }
bool ScriptIdeApp::CreateFolderAt(const std::string& relative) { return m->createFolderAt(relative); }
bool ScriptIdeApp::RenamePath(const std::string& path, const std::string& newRelative) { return m->renamePath(path, newRelative); }
bool ScriptIdeApp::DeletePath(const std::string& path) { return m->deletePath(path); }
std::string ScriptIdeApp::SelectedTreePath() const { return m->treeSel; }
void ScriptIdeApp::SelectTreePath(const std::string& path) { m->treeSel = path.empty() ? std::string() : Normal(path); }

} // namespace scriptide
