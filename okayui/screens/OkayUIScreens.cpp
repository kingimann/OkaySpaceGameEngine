#include "OkayUIScreens.hpp"
#include "ConsoleScriptLink.hpp"   // shared/

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace UI = OkayUI;

namespace okayuiscreens {

namespace {

const unsigned char kGreen[3] = {115, 209, 143};
const unsigned char kRed[3]   = {240, 128, 128};
const unsigned char kAmber[3] = {242, 204, 89};
const unsigned char kInfo[3]  = {209, 214, 224};

// A bullet followed by wrapped text: the bullet stays on the first line. A little room after it so a long list can be read.
void BulletWrapped(const char* text) {
    UI::Bullet();
    UI::Indent(UI::GetFontSize() * 0.35f + 8.0f);   // the wrapped lines line up under the first one
    UI::SameLine();
    UI::TextWrapped(text);
    UI::Unindent(UI::GetFontSize() * 0.35f + 8.0f);
    UI::Spacing(3.0f);
}

// The small heading above a group of notes ("New", "Improved", "Fixed"), in a colour that reads on the page (darker on a light panel).
void SectionLabel(const okay::relnotes::Section& sec, bool lightPage) {
    static const unsigned char kBlue[3] = {128, 176, 255}, kBlueOnLight[3] = {20, 84, 176};
    static const unsigned char kAmberOnLight[3] = {146, 86, 0}, kGreenOnLight[3] = {18, 107, 54};
    const unsigned char* c = nullptr;
    switch (sec.kind) {
    case okay::relnotes::Kind::New: c = lightPage ? kGreenOnLight : kGreen; break;
    case okay::relnotes::Kind::Improved: c = lightPage ? kBlueOnLight : kBlue; break;
    case okay::relnotes::Kind::Fixed: c = lightPage ? kAmberOnLight : kAmber; break;
    default: break;
    }
    if (c) UI::TextColored(c[0], c[1], c[2], sec.heading.c_str());
    else UI::TextDisabled(sec.heading.c_str());
}

// The bullets of one release under their section labels. `filter` (the search words) keeps only the bullets that match, unless
// `all` (the version or date matched). Returns how many bullets were drawn.
int DrawNotes(const okay::relnotes::Notes& n, const char* filter, bool all, bool lightPage) {
    int shown = 0;
    for (const okay::relnotes::Section& sec : n.sections) {
        std::vector<const std::string*> keep;
        for (const std::string& b : sec.bullets) if (all || okay::relnotes::Matches(b, filter)) keep.push_back(&b);
        if (keep.empty()) continue;
        if (!sec.heading.empty()) SectionLabel(sec, lightPage);
        for (const std::string* b : keep) { BulletWrapped(b->c_str()); ++shown; }
        UI::Spacing(2.0f);
    }
    return shown;
}

} // namespace

// ---- What's New ------------------------------------------------------------------------------------------------------------

WhatsNewResult DrawWhatsNew(const WhatsNewModel& m, WhatsNewState& st, float x, float y, float w, float h) {
    WhatsNewResult res;
    UI::BareNextWindow();
    if (UI::Begin("What's New##okayui", x, y, w, h)) {
        UI::Heading(WhatsNewTitle());
        UI::TextDisabled(WhatsNewSubtitle());
        UI::Spacing(4.0f);
        UI::BeginChild("##whatsnew", 0.0f, UI::GetContentRegionAvail().y, false);

        // ---- your version and the update status ----
        UI::BeginCard("##wnver");
        char line[160];
        UI::PushTextScale(1.12f);
        std::snprintf(line, sizeof(line), "You're on v%s", m.currentVersion.c_str());
        UI::Text(line);
        UI::PopTextScale();
        const bool busy = m.state == UpdateState::Checking;
        // Status colours that read on the page: the launcher's Light theme has a light panel, so darker ones there.
        const unsigned char* pn = UI::Style().panel;
        const bool lightPage = pn[0] * 0.2126f + pn[1] * 0.7152f + pn[2] * 0.0722f > 140.0f;
        static const unsigned char kGreenOnLight[3] = {18, 107, 54}, kRedOnLight[3] = {184, 33, 41};
        static const unsigned char kAmberText[3] = {146, 86, 0};
        const unsigned char* green = lightPage ? kGreenOnLight : kGreen;
        const unsigned char* red = lightPage ? kRedOnLight : kRed;
        switch (m.state) {
        case UpdateState::Available:
            std::snprintf(line, sizeof(line), m.availableSkipped ? "v%s is available (skipped)" : "v%s is ready to install.", m.availableVersion.c_str());
            res.statusLine = line;
            UI::TextColored(green[0], green[1], green[2], line);
            if (!m.message.empty()) UI::TextWrapped(m.message.c_str());   // why it is not installed by itself
            break;
        case UpdateState::Checking:
            UI::TextDisabled(m.message.empty() ? "Checking for updates..." : m.message.c_str());
            break;
        case UpdateState::Installed:
            UI::TextColored(green[0], green[1], green[2], "Update installed.");
            break;
        case UpdateState::Failed:
            UI::TextColored(red[0], red[1], red[2], m.message.c_str());
            break;
        case UpdateState::UpToDate:
            res.statusLine = m.message.empty() ? "You're up to date." : m.message;   // (a test build ahead of the release says so)
            UI::TextDisabled(res.statusLine.c_str());
            break;
        case UpdateState::Idle:
            UI::TextDisabled("Updates are checked automatically while the launcher is open.");
            break;
        }
        if (m.state == UpdateState::Available) {
            if (m.availableSkipped ? UI::Button("Install") : UI::PrimaryButton("Install now")) res.installNow = true;
            res.updateButton = UI::GetItemRect();
        } else if (m.state == UpdateState::Installed && m.restartNeeded) {
            if (UI::PrimaryButton("Restart now")) res.restartNow = true;
            res.updateButton = UI::GetItemRect();
        } else {
            UI::BeginDisabled(busy);
            if (UI::Button(busy ? "Checking..." : "Check for updates")) res.checkForUpdates = true;
            res.updateButton = UI::GetItemRect();
            UI::EndDisabled();
        }
        res.updateButtonEnabled = !busy;
        UI::EndCard();
        UI::Spacing(4.0f);

        // ---- the two sections ("Releases" | "Test builds") ----
        if (m.showSections) {
            const char* names[2] = {"Releases", "Test builds"};
            for (int k = 0; k < 2; ++k) {
                if (k) UI::SameLine();
                char lbl[48];
                if (k == 1 && m.testView == WhatsNewModel::TestView::List) std::snprintf(lbl, sizeof(lbl), "%s (%d)", names[k], (int)m.testBuilds.size());
                else std::snprintf(lbl, sizeof(lbl), "%s", names[k]);
                const bool hit = m.section == k ? UI::PrimaryButton(lbl) : UI::Button(lbl);
                res.sectionButtons[k] = UI::GetItemRect();
                if (hit) res.sectionClicked = k;
            }
            UI::Spacing(4.0f);
        }
        const bool testsPage = m.showSections && m.section == 1;
        const bool searchable = testsPage ? m.testView == WhatsNewModel::TestView::List : !m.releases.empty() && !m.placeholder;
        if (searchable) {   // one search box for the page: it filters the releases, or the test builds
            UI::SearchField("##wnsearch", testsPage ? "Search test builds" : "Search release notes", st.search, (int)sizeof(st.search), std::min(380.0f, UI::GetContentRegionAvail().x));
            res.searchField = UI::GetItemRect();
            UI::Spacing(4.0f);
        }
        const bool searching = searchable && !okay::relnotes::Matches("", st.search);   // (an empty or blank box matches nothing special)
        const unsigned char* amber = lightPage ? kAmberText : kAmber;
        const char* filter = searching ? st.search : "";

        if (testsPage) {   // ---- Test builds ----
            using TV = WhatsNewModel::TestView;
            switch (m.testView) {
            case TV::Off:
                UI::Text("Test builds are off");
                UI::TextWrapped("Turn on Settings > Behavior > Get test builds to see and get builds made for testing, before they are released.");
                if (UI::Button("Open update settings")) res.openUpdateSettings = true;
                break;
            case TV::Loading:
                UI::Text("Looking for test builds...");
                UI::TextDisabled("They show here after the next update check.");
                break;
            case TV::Failed:
                UI::Text("Couldn't read the test builds");
                UI::TextWrapped("The list could not be downloaded or was not signed. Check your connection; the next update check tries again.");
                if (UI::Button("Check again")) res.checkAgain = true;
                break;
            case TV::Empty:
                UI::Text("No test builds right now");
                UI::TextDisabled("When a build is made for testing it shows here, newest first.");
                break;
            case TV::List: {
                UI::TextColored(amber[0], amber[1], amber[2], "Test builds can be broken.");
                UI::TextDisabled("Settings > Behavior > Get test builds turns them off.");
                UI::Spacing(4.0f);
                const okay::relnotes::Notes tn = okay::relnotes::Parse(m.testNotes);
                int listed = 0;
                for (std::size_t i = 0; i < m.testBuilds.size(); ++i) {
                    const auto& b = m.testBuilds[i];
                    // a build matches on its version, date, branch or note; the newest also on its change list
                    bool notesMatch = false;
                    if (i == 0 && searching) for (const std::string& n : m.testNotes) notesMatch |= okay::relnotes::Matches(n, filter);
                    if (searching && !(okay::relnotes::Matches(b.version + " " + b.date + " " + b.branch + " " + b.note, filter) || notesMatch)) continue;
                    ++listed;
                    UI::PushID((int)(1000 + i));
                    char id[32]; std::snprintf(id, sizeof(id), "##tb%d", (int)i);
                    UI::BeginCard(id);
                    UI::PushTextScale(1.12f);
                    UI::Text(b.version.c_str());   // (the host passes it with its one "v")
                    UI::PopTextScale();
                    if (b.installed) { UI::SameLine(); UI::Badge("Installed"); }
                    std::string meta = b.date;
                    if (!b.branch.empty()) meta += std::string(meta.empty() ? "" : "  -  ") + "Branch: " + b.branch;
                    if (!meta.empty()) UI::TextDisabled(meta.c_str());
                    UI::Spacing(2.0f);
                    UI::TextWrapped(b.note.empty() ? "No note was given for this build." : b.note.c_str());
                    if (i == 0 && !m.testNotes.empty()) {
                        UI::Spacing(4.0f);
                        UI::TextDisabled("What changed in this build");
                        res.bulletsShown += DrawNotes(tn, filter, !searching || notesMatch == false, lightPage);
                    }
                    UI::EndCard();
                    UI::PopID();
                }
                res.releasesListed = listed;
                if (listed == 0) UI::TextDisabled(("No test build matches \"" + std::string(st.search) + "\".").c_str());
                break;
            }
            }
        } else if (!m.releases.empty()) {   // ---- Releases: the newest open in a card, the rest folded under "Earlier releases" ----
            const std::size_t count = m.releases.size();
            std::vector<okay::relnotes::Notes> parsed(count);
            std::vector<bool> hit(count, true);
            std::vector<bool> versionHit(count, true);
            for (std::size_t i = 0; i < count; ++i) {
                parsed[i] = okay::relnotes::Parse(m.releases[i].notes);
                if (!searching) continue;
                std::string all = m.releases[i].version + " " + m.releases[i].date;
                for (const std::string& n : m.releases[i].notes) all += " " + n;
                versionHit[i] = okay::relnotes::Matches(m.releases[i].version + " " + m.releases[i].date, filter);
                hit[i] = okay::relnotes::Matches(all, filter);
            }
            auto newBadge = [&](const Release& r) { if (r.isNew) { UI::Badge("New"); } };
            int listed = 0;
            bool firstOlder = true;
            for (std::size_t i = 0; i < count; ++i) {
                if (!hit[i]) continue;
                const Release& r = m.releases[i];
                const okay::relnotes::Notes& n = parsed[i];
                UI::PushID((int)i);
                if (i == 0) {
                    UI::BeginCard("##rel0");
                    UI::PushTextScale(1.25f);
                    UI::Text(r.version.c_str());
                    UI::PopTextScale();
                    if (!m.placeholder) { UI::SameLine(); UI::Badge("Latest"); }
                    if (r.isNew) { UI::SameLine(); newBadge(r); }
                    if (!r.date.empty()) UI::TextDisabled(r.date.c_str());
                    if (!n.summary.empty()) { UI::Spacing(2.0f); UI::TextWrapped(n.summary.c_str()); }
                    UI::Spacing(4.0f);
                    res.bulletsShown += DrawNotes(n, filter, !searching || versionHit[i], lightPage);
                    UI::EndCard();
                    if (!m.placeholder) res.openedVersions.push_back(r.version);
                    ++listed;
                    if (m.placeholder) UI::TextDisabled("Notes for each release show up here once the launcher has checked for updates.");
                } else {
                    if (firstOlder) { UI::Spacing(4.0f); UI::SeparatorText("Earlier releases"); }
                    const std::string label = r.version + (r.date.empty() ? std::string() : "    " + r.date);
                    const bool open = st.fold.IsOpen(r.version, (int)i, searching);
                    UI::SetNextItemOpen(open);
                    const bool nowOpen = UI::CollapsingHeader(label.c_str());
                    if (firstOlder) res.firstEarlierHeader = UI::GetItemRect();
                    firstOlder = false;
                    if (!searching) st.fold.Set(r.version, nowOpen);
                    ++listed;
                    UI::Indent(8.0f);
                    if (r.isNew) { newBadge(r); UI::SameLine(); }
                    if (nowOpen) {
                        if (!n.summary.empty()) UI::TextDisabled(n.summary.c_str());
                        else if (r.isNew) UI::TextDisabled("");
                        UI::Spacing(3.0f);
                        res.bulletsShown += DrawNotes(n, filter, !searching || versionHit[i], lightPage);
                        res.openedVersions.push_back(r.version);
                    } else {
                        UI::TextDisabled(okay::relnotes::SummaryLine(n).c_str());
                    }
                    UI::Unindent(8.0f);
                }
                UI::PopID();
            }
            res.releasesListed = listed;
            if (listed == 0) UI::TextDisabled(("No release notes match \"" + std::string(st.search) + "\".").c_str());
        }
        UI::EndChild();   // (no "all releases on GitHub" link: the programs never open GitHub, owner decision 2026-11-20)
    }
    UI::End();
    return res;
}

// ---- Console ----------------------------------------------------------------------------------------------------------------

std::string ConsoleClockText(double sec) {
    int s = (int)sec;
    if (s < 0) s = 0;
    char b[16];
    std::snprintf(b, sizeof(b), "%02d:%02d:%02d", (s / 3600) % 24, (s / 60) % 60, s % 60);
    return b;
}

namespace {

int LevelIndex(okay::Log::Level l) {
    if (l == okay::Log::Level::Error) return 2;
    if (l == okay::Log::Level::Warning) return 1;
    return 0;
}

std::string RowText(const okay::ConsoleRow& row) {
    const okay::ConsoleEntry& e = row.entry;
    std::string s = ConsoleClockText(row.repeat > 1 ? row.lastTimeSec : e.timeSec) + "  ";
    if (row.repeat > 1) s += "x" + std::to_string(row.repeat) + "  ";
    if (!e.category.empty()) s += "[" + e.category + "] ";
    s += e.message;
    return s;
}

} // namespace

ConsoleResult DrawConsole(okay::ConsoleModel& model, ConsoleViewState& st, const ConsoleHost& host,
                          float x, float y, float w, float h) {
    ConsoleResult res;
    res.saveHint = "console_log.txt";
    const unsigned char* levelCol[3] = {kInfo, kAmber, kRed};

    // The category list, "All" first, then each category in the log once.
    std::vector<std::string> cats;
    cats.push_back("All");
    {
        std::set<std::string> seen;
        for (const okay::ConsoleEntry& e : model.Entries())
            if (!e.category.empty() && seen.insert(e.category).second) cats.push_back(e.category);
    }
    if (!st.preferCategory.empty()) {
        st.category = 0;
        for (int i = 1; i < (int)cats.size(); ++i)
            if (cats[(std::size_t)i] == st.preferCategory) { st.category = i; break; }
        st.preferCategory.clear();
    }
    if (st.category < 0 || st.category >= (int)cats.size()) st.category = 0;
    std::vector<const char*> catItems;
    for (const std::string& c : cats) catItems.push_back(c.c_str());

    const okay::ConsoleCounts counts = model.Counts();

    UI::BareNextWindow();
    if (UI::Begin("Console##okayui", x, y, w, h)) {
        // ---- row 1: clear, search, category ----
        if (UI::Button("Clear")) {
            model.Clear();
            st.selectedSeq = ~0ull;
            if (host.cleared) host.cleared();
        }
        res.clearButton = UI::GetItemRect();
        UI::SameLine();
        const float comboW = 150.0f + 8.0f + UI::CalcTextSize("Category").x;
        UI::SetNextItemWidth(std::max(140.0f, UI::GetContentRegionAvail().x - comboW - 12.0f));
        // "Search" is the empty box's hint: as a label after the box it read as part of the category combo next to it.
        UI::InputTextWithHint("##search", "Search", st.filter, (int)sizeof(st.filter));
        res.searchField = UI::GetItemRect();
        UI::SameLine();
        UI::SetNextItemWidth(comboW);
        UI::Combo("Category", catItems.data(), (int)catItems.size(), &st.category);
        res.categoryCombo = UI::GetItemRect();

        // ---- row 2: what to show (with counts) ----
        // An item that does not fit after the previous one starts a new line instead of running off the right edge
        // (a narrow Console cut "Auto-scroll" to "Auto-scro").
        auto nextOrWrap = [](float need) {
            const UI::Vec2 newLine = UI::GetCursorScreenPos();   // where the next line starts
            UI::SameLine();
            if (UI::GetContentRegionAvail().x < need) UI::SetCursorScreenPos(newLine);
        };
        auto checkW = [](const char* label) { return UI::GetTextLineHeight() + 14.0f + UI::CalcTextSize(label).x; };   // box + gap + label (UI::Checkbox)
        auto buttonW = [](const char* label) { return UI::CalcTextSize(label).x + 24.0f; };                         // UI::Button
        char b[48];
        std::snprintf(b, sizeof(b), "Messages %zu", counts.info + counts.trace);
        UI::Checkbox(b, &st.showInfo);
        std::snprintf(b, sizeof(b), "Warnings %zu", counts.warning);
        nextOrWrap(checkW(b));
        UI::Checkbox(b, &st.showWarn);
        res.warnToggle = UI::GetItemRect();
        std::snprintf(b, sizeof(b), "Errors %zu", counts.error);
        nextOrWrap(checkW(b));
        UI::Checkbox(b, &st.showError);
        res.errorToggle = UI::GetItemRect();
        nextOrWrap(checkW("Collapse duplicates"));
        UI::Checkbox("Collapse duplicates", &st.collapse);
        res.collapseToggle = UI::GetItemRect();
        nextOrWrap(checkW("Auto-scroll"));
        UI::Checkbox("Auto-scroll", &st.autoScroll);
        res.autoScrollToggle = UI::GetItemRect();
        // ---- row 3: host options and the two actions ----
        bool any = false;
        if (host.clearOnPlay) { UI::Checkbox("Clear on Play", host.clearOnPlay); res.clearOnPlayToggle = UI::GetItemRect(); any = true; }
        if (host.pauseOnError) {
            if (any) nextOrWrap(checkW("Pause on error"));
            UI::Checkbox("Pause on error", host.pauseOnError);
            res.pauseOnErrorToggle = UI::GetItemRect();
            any = true;
        }
        if (any) nextOrWrap(buttonW("Copy all"));
        UI::BeginDisabled(!host.copyText);
        if (UI::Button("Copy all") && host.copyText) host.copyText(model.CopyAll());
        res.copyAllButton = UI::GetItemRect();
        UI::EndDisabled();
        nextOrWrap(buttonW("Save to console_log.txt"));
        UI::BeginDisabled(!host.saveLog);
        if (UI::Button("Save to console_log.txt") && host.saveLog) host.saveLog(model.CopyAll(false));
        res.saveButton = UI::GetItemRect();
        UI::EndDisabled();
        UI::Separator();

        // ---- the rows ----
        okay::ConsoleFilter f;
        f.levelMask = 0;
        if (st.showInfo) f.levelMask |= okay::ConsoleModel::LevelBit(okay::Log::Level::Info) | okay::ConsoleModel::LevelBit(okay::Log::Level::Trace);
        if (st.showWarn) f.levelMask |= okay::ConsoleModel::LevelBit(okay::Log::Level::Warning);
        if (st.showError) f.levelMask |= okay::ConsoleModel::LevelBit(okay::Log::Level::Error);
        f.text = st.filter;
        f.category = st.category == 0 ? std::string() : cats[(std::size_t)st.category];
        model.SetFilter(f);
        model.SetCollapse(st.collapse);
        const std::vector<okay::ConsoleRow> rows = model.Rows();
        res.rowsShown = (int)rows.size();

        const float detailsH = UI::GetFrameHeight() * 3.0f + 24.0f;
        const float logH = std::max(60.0f, UI::GetContentRegionAvail().y - detailsH - 8.0f);
        const UI::Vec2 logPos = UI::GetCursorScreenPos();
        const float rowH = UI::GetFrameHeight();
        UI::BeginChild("##log", 0.0f, logH, true);
        res.logArea = UI::Rect{logPos.x, logPos.y, UI::GetContentRegionAvail().x, logH};
        const okay::ConsoleRow* selected = nullptr;
        for (const okay::ConsoleRow& row : rows) {
            const okay::ConsoleEntry& e = row.entry;
            // Rows far off screen are a spacer of the same height instead of a widget, so a log of thousands of lines costs
            // what the visible ones cost (the draw batch is bounded).
            const float ry = UI::GetCursorScreenPos().y;
            if (ry + rowH < logPos.y - rowH || ry > logPos.y + logH + rowH) {
                UI::Dummy(1.0f, rowH);
                if (e.seq == st.selectedSeq) selected = &row;
                continue;
            }
            ++res.rowsDrawn;
            if (res.firstDrawnSeq == ~0ull) res.firstDrawnSeq = e.seq;
            res.lastDrawnSeq = e.seq;
            const int lvl = LevelIndex(e.level);
            UI::PushID((int)(e.seq & 0x7fffffff));
            UI::PushStyleColor(UI::Col_Text, levelCol[lvl][0], levelCol[lvl][1], levelCol[lvl][2]);
            const std::string label = RowText(row);
            if (UI::Selectable(label.c_str(), e.seq == st.selectedSeq)) {
                st.selectedSeq = e.seq;
                if (e.source.Valid() && host.activateSource) host.activateSource(e.source);
            }
            UI::PopStyleColor();
            if (res.firstRow.w == 0.0f) res.firstRow = UI::GetItemRect();
            if (UI::BeginPopupContextItem("##rowmenu")) {
                st.selectedSeq = e.seq;
                if (UI::Selectable("Copy Entry", false)) {
                    if (host.copyText) host.copyText(ConsoleClockText(e.timeSec) + "  " + e.message);
                    UI::CloseCurrentPopup();
                }
                if (UI::Selectable("Copy All Visible", false)) {
                    if (host.copyText) host.copyText(model.CopyAll());
                    UI::CloseCurrentPopup();
                }
                UI::EndPopup();
            }
            UI::PopID();
            if (e.seq == st.selectedSeq) selected = &row;
        }
        if (st.autoScroll && UI::GetScrollY() >= UI::GetScrollMaxY() - 1.0f) UI::SetScrollY(1e9f);
        UI::EndChild();

        // ---- the details of the selected entry ----
        UI::Separator();
        if (selected) {
            const okay::ConsoleEntry& e = selected->entry;
            const int lvl = LevelIndex(e.level);
            UI::PushStyleColor(UI::Col_Text, levelCol[lvl][0], levelCol[lvl][1], levelCol[lvl][2]);
            UI::TextWrapped(e.message.c_str());
            UI::PopStyleColor();
            char info[200];
            const char* kind = lvl == 2 ? "Error" : lvl == 1 ? "Warning" : "Info";
            const std::string when = ConsoleClockText(e.timeSec);
            if (!e.category.empty()) std::snprintf(info, sizeof(info), "%s  [%s]  at %s", kind, e.category.c_str(), when.c_str());
            else std::snprintf(info, sizeof(info), "%s at %s", kind, when.c_str());
            UI::TextDisabled(info);
            UI::SameLine();
            UI::BeginDisabled(!host.copyText);
            if (UI::SmallButton("Copy") && host.copyText) host.copyText(e.message);
            res.detailsCopyButton = UI::GetItemRect();
            UI::EndDisabled();
            std::string spath; int sline = 0;
            if (okayconsole::ScriptLink(e, spath, sline) && host.openScript) {
                UI::SameLine();
                char ob[64];
                std::snprintf(ob, sizeof(ob), sline > 0 ? "Open Script (line %d)" : "Open Script", sline);
                if (UI::SmallButton(ob)) host.openScript(spath, sline > 0 ? sline : 1);
                res.openScriptButton = UI::GetItemRect();
            }
        } else {
            UI::TextDisabled("Select a log entry to see details.");
        }
    }
    UI::End();
    return res;
}

} // namespace okayuiscreens
