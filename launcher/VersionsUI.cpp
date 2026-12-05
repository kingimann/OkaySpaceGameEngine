// The launcher's Versions page. The rules are in VersionsManager.cpp and the download in VersionsNet.cpp; this file draws the
// page and runs its two background jobs on SDL threads (the launcher does not use std::thread / std::mutex: see main.cpp).
#include "VersionsUI.hpp"
#include "UpdateView.hpp"   // okay::updateview::SkippedLine (the same words as What's New)

#include "okay/Platform/Platform.hpp"   // okay::platform: timers
#include "OkayThreads.hpp"   // our own threads, recursive mutexes, atomics (replaces SDL's)

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <set>

#include "VersionsNet.hpp"
#include "VerifyFilesJob.hpp"   // "Verify files": the check and the repair on a worker thread
#include "TestBuild.hpp"   // V(): a test build says so
#include "LongPathForm.hpp"   // SysPath / MakeDirs: install folders over 260 characters on Windows (stage 8)
#include "NavIcons.hpp"   // okl::SlateCombo: the launcher's one dropdown look
#include "OkayTheme.hpp"   // the theme palette's colours

namespace okl { bool ToggleSwitch(const char* id, bool* v); }   // the launcher's on/off switch (main.cpp; declared in LauncherShared.hpp)

namespace okayversionsui {
namespace {

using namespace okayversions;
namespace fs = std::filesystem;

// ---- background jobs --------------------------------------------------------------------------------------------------------

struct IndexJob {
    okay::thr::Thread* th = nullptr;
    std::atomic<bool> done{false};
    Sources sources;
    FetchTextFn fetch;
    bool wantTestBuilds = false;                       // "Get test builds" was on when the job started: also read dev/versions.json
    Index result, testBuilds;
};
int IndexWorker(void* p) {
    IndexJob* j = static_cast<IndexJob*>(p);
    j->result = LoadIndex(j->sources, j->fetch);
    if (j->wantTestBuilds) j->testBuilds = LoadDevIndex(j->sources, j->fetch);   // never read while the switch is off
    j->done = true;
    return 0;
}

struct InstallJob {
    okay::thr::Thread* th = nullptr;
    std::atomic<bool> done{false}, cancel{false};
    std::atomic<std::uint64_t> fileBytes{0}, fileTotal{0}, doneBytes{0}, totalBytes{0};
    std::atomic<int> fileIndex{0}, fileCount{0};
    okay::thr::Mutex* mu = nullptr;
    std::string file;                                   // guarded by mu
    std::string version;
    fs::path launcherDir;
    InstallPlan plan;
    InstallOptions options;
    Result result;
    ~InstallJob() { if (mu) okay::thr::DestroyMutex(mu); }
};
int InstallWorker(void* p) {
    InstallJob* j = static_cast<InstallJob*>(p);
    InstallPlan plan = j->plan;
    j->totalBytes = plan.totalBytes();
    IO io;
    io.download = &net::DownloadFile;
    io.cancelled = [j] { return j->cancel.load(); };
    io.progress = [j](const Progress& pr) {
        j->fileBytes = pr.fileBytes;
        j->fileTotal = pr.fileTotal;
        j->doneBytes = pr.doneBytes;
        j->totalBytes = pr.totalBytes;
        j->fileIndex = pr.fileIndex;
        j->fileCount = pr.fileCount;
        okay::thr::LockMutex(j->mu);
        j->file = pr.file;
        okay::thr::UnlockMutex(j->mu);
    };
    j->result = Install(j->launcherDir, plan, j->options, io);
    j->done = true;
    return 0;
}

// ---- the page's state (main thread only, except what the jobs own) ---------------------------------------------------------------

struct State {
    std::unique_ptr<IndexJob> indexJob;
    Index index;
    Index testBuilds;                                   // the test builds' list (empty while "Get test builds" is off)
    bool haveIndex = false;
    bool listsWithTests = false;                        // the lists were read with "Get test builds" on (read again when the switch moves, here or in Settings)
    std::string running;                                // the editor a plain Open starts (Host::currentVersion, taken by Tick)
    std::uint32_t indexAt = 0;
    std::string requested;                              // --versions <version> (normalized)
    std::string highlight;                              // the row to point at
    bool pageRequested = false, scrollToHighlight = false;
    std::vector<Installed> installed;
    std::vector<std::string> installedVersions;
    std::uint32_t installedAt = 0;
    bool installedDirty = true;
    std::unique_ptr<InstallJob> job;
    std::map<std::string, std::pair<std::string, int>> notes;   // per version: the last message and its kind (2 = error)
    std::string removeAsk;                              // a Remove confirmation is open for this version
    bool staleCleaned = false;
    // "Verify files": the running check / repair, or the last one finished (kept so its result stays on the page until Close).
    std::unique_ptr<okayverifyjob::Job> verify;
    bool verifyReported = false;                        // the finished job's result was logged and toasted
    bool verifyRequested = false;                       // --verify-files: start a check on the next frame
    std::string verifyRequestVersion;
    bool verifyShowExtra = false;
    // Read with the installed list (every few seconds, not every frame): the projects and the versions they were saved with, the release notes
    // the launcher has seen, and the free space on the drive.
    std::vector<ProjectStamp> projects;
    bool haveProjects = false;
    std::vector<std::pair<std::string, std::vector<std::string>>> releaseNotes;
    std::uint64_t usage = 0;                            // bytes under Versions/ (DiskUsage)
    std::uint64_t freeBytes = 0;
    bool freeKnown = false;
    std::set<std::string> notesOpen;                    // available versions whose What's New is unfolded
    int removeDefault = 0;                              // the Remove confirmation of the default editor: the new default chosen
    TopStatus top;                                      // the status card's state this frame (the Available rows' "Update to" follows it)
    bool autoRepair = false;                            // "Repair" on an installed version: check, then repair what is bad without a second click
    std::vector<NeedsCheck> needsCheck;                 // version folders only a full check can make usable (a damaged journal)
    // Recovery of cut-off version installs at launcher start (stage 7, follow-up 14): null when there was nothing to recover.
    StartupRecovery* startupRecovery = nullptr;
};
State& S() {
    static State s;
    return s;
}

// ---- small drawing helpers ------------------------------------------------------------------------------------------------------

const ImU32 kGreen = okaytheme::SuccessFillU32(), kRed = okaytheme::DangerFillU32(), kAmber = okaytheme::WarningFillU32();

}  // namespace

void CardBegin(const ImVec4& bg, const char* id, const char* title) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bg);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 14));
    ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    if (title) {
        ImGui::SetWindowFontScale(0.80f);
        ImGui::TextDisabled("%s", title);
        ImGui::SetWindowFontScale(1.0f);
        ImGui::Dummy(ImVec2(0, 4));
    }
}
void CardEnd() {
    ImGui::Dummy(ImVec2(0, 2));
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 10));
}

namespace {

ImU32 Tint(const ImVec4& c, float a) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, a)); }

/// A small rounded label at `p`; returns its width.
float DrawPill(ImDrawList* dl, ImVec2 p, const char* text, ImU32 bg, ImU32 fg) {
    const float fs = ImGui::GetFontSize() * 0.86f;
    const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, text);
    const float w = ts.x + 14.0f, hgt = ts.y + 5.0f;
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + hgt), bg, hgt * 0.5f);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x + 7.0f, p.y + 2.5f), fg, text);
    return w;
}
float TextWidth(const char* text, float scale = 1.0f) { return ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize() * scale, FLT_MAX, 0.0f, text).x; }
void DrawTextAt(ImDrawList* dl, ImVec2 p, const char* text, ImU32 col, float scale = 1.0f) {
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * scale, p, col, text);
}
/// The text cut to `maxW` with an ellipsis.
std::string Fit(const std::string& s, float maxW, float scale = 1.0f) {
    if (TextWidth(s.c_str(), scale) <= maxW) return s;
    std::string out = s;
    while (!out.empty()) {
        out.pop_back();
        while (!out.empty() && ((unsigned char)out.back() & 0xC0) == 0x80) out.pop_back();
        if (TextWidth((out + "\xE2\x80\xA6").c_str(), scale) <= maxW) break;
    }
    return out + "\xE2\x80\xA6";
}

bool AccentButton(const Host& h, const char* label, const ImVec2& size) {
    auto lift = [](float x) { return x + (1.0f - x) * 0.20f; };
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(h.accent.x, h.accent.y, h.accent.z, 0.92f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(lift(h.accent.x), lift(h.accent.y), lift(h.accent.z), 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, h.accentDim);
    ImGui::PushStyleColor(ImGuiCol_Text, okaytheme::Current().onColor);
    const bool hit = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return hit;
}
bool DangerButton(const char* label, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, okaytheme::WithAlpha(okaytheme::DangerFill(), 0.55f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, okaytheme::DangerFill());
    const bool hit = ImGui::Button(label, size);
    ImGui::PopStyleColor(2);
    return hit;
}

std::string V(const std::string& version) { return "v" + version + okay::testbuild::Suffix(version); }   // a test build says so: "v2.876.0.17 (test build)"

void Toast(const Host& h, const std::string& m, int kind) { if (h.toast) h.toast(m, kind); }

// ---- state changes -----------------------------------------------------------------------------------------------------------------

void RefreshInstalled(const Host& h) {
    State& st = S();
    st.installed = ListInstalled(h.launcherDir);
    st.installedVersions.clear();
    for (const Installed& i : st.installed) st.installedVersions.push_back(i.version);
    st.usage = DiskUsage(h.launcherDir);   // (the one disk-use helper: the Versions folder, scratch folders included)
    st.haveProjects = (bool)h.projects;
    if (h.projects) st.projects = h.projects();
    if (h.releaseNotes) st.releaseNotes = h.releaseNotes();
    st.freeKnown = false;
    if (h.freeSpace) st.freeKnown = h.freeSpace(st.freeBytes);
    else {
        std::error_code ec;
        const fs::space_info si = fs::space(okaylongpath::SysPath(h.launcherDir), ec);
        if (!ec) { st.freeBytes = (std::uint64_t)si.available; st.freeKnown = true; }
    }
    st.needsCheck = VersionsNeedingCheck(h.launcherDir);
    st.installedDirty = false;
    st.installedAt = okay::platform::TicksMs32();
}

void ResolveHighlight() {
    State& st = S();
    st.highlight.clear();
    if (st.requested.empty()) return;
    if (okayver::SameLine(okayver::NormalizeVersion(st.running), st.requested)) return;   // the running editor is of that line: no row to point at
    if (st.haveIndex && okay::testbuild::IsTestVersion(st.requested))
        for (const Entry* e : InstallableWindow(st.testBuilds, true)) if (e->version == st.requested) st.highlight = st.requested;
    if (st.highlight.empty() && st.haveIndex && st.index.ok) {
        st.highlight = PickHighlight(st.index, st.requested);
        bool offered = false;   // only a version that is offered (the newest 3 releases) can be pointed at in the list
        for (const Entry* e : InstallableWindow(st.index, false)) if (e->version == st.highlight) offered = true;
        if (!offered) st.highlight.clear();
    }
    for (const Installed& i : st.installed)                                      // an installed one of that line counts too
        if (st.highlight.empty() && okayver::SameLine(i.version, st.requested)) st.highlight = i.version;
    st.scrollToHighlight = !st.highlight.empty();
}

void StartIndex(const Host& h) {
    State& st = S();
    if (st.indexJob) return;
    st.indexJob = std::make_unique<IndexJob>();
    st.indexJob->sources = h.sources;
    st.indexJob->fetch = h.fetchText;
    st.indexJob->wantTestBuilds = GlobalSettings().testBuilds;
    st.indexJob->th = okay::thr::CreateThread(IndexWorker, "okay-versions-index", st.indexJob.get());
    if (!st.indexJob->th) st.indexJob.reset();
}

void StartJob(const Host& h, const InstallPlan& plan) {
    State& st = S();
    if (st.job) return;
    auto j = std::make_unique<InstallJob>();
    j->mu = okay::thr::CreateMutex();
    j->version = plan.version;
    j->launcherDir = h.launcherDir;
    j->plan = plan;
    j->totalBytes = plan.totalBytes();
    j->th = okay::thr::CreateThread(InstallWorker, "okay-versions-install", j.get());
    if (!j->th) { Toast(h, "Couldn't start the download.", 2); return; }
    st.notes.erase(plan.version);
    st.job = std::move(j);
}

void BeginInstall(const Host& h, const std::string& version) {
    State& st = S();
    if (st.job || !st.haveIndex) return;
    const InstallPlan plan = PlanInstall(st.index, st.testBuilds, version, h.sources.bucketBase, FindCurrentInstall(h.launcherDir).sdl);   // a test build from dev/
    if (!plan.ok) {
        st.notes[version] = {plan.error, 2};
        Toast(h, plan.error, 2);
        return;
    }
    StartJob(h, plan);   // (a version without checksums never gets a plan: PlanInstall refuses it with the reason)
}

RemoveGuards MakeGuards(const Host& h) {
    RemoveGuards g;
    g.running = h.currentVersion;
    g.launcher = h.launcherVersion;
    const std::string def = GlobalSettings().defaultEditor;
    if (!def.empty()) g.keep.push_back({def, "it is your default editor. Choose another default editor first."});
    if (h.editorRunning && !h.runningEditorVersion.empty()) {
        const std::string rv = okayver::NormalizeVersion(h.runningEditorVersion);
        g.inUse = [rv](const std::string& v) { return v == rv; };
    }
    return g;
}

// ---- "Verify files" ------------------------------------------------------------------------------------------------------------------

/// Is an editor from this folder open? (Its files are not replaced while it runs.)
bool EditorBusyFor(const Host& h, const std::string& version, bool sideBySide) {
    if (!h.editorRunning) return false;
    const std::string rv = okayver::NormalizeVersion(h.runningEditorVersion);
    if (sideBySide) return rv == version;
    return rv.empty() || rv == okayver::NormalizeVersion(h.currentVersion);
}

void StartVerify(const Host& h, const std::string& version, bool sideBySide, bool setAsideJournal = false) {
    State& st = S();
    if (st.verify && !st.verify->done) return;
    if (st.verify) okayverifyjob::Join(*st.verify);
    const std::string v = okayver::NormalizeVersion(version);
    if (v.empty()) { Toast(h, "This is a development build: there is no published version to check its files against.", 2); return; }
    okayverifyjob::Request req;
    req.version = v;
    req.sideBySide = sideBySide;
    req.root = sideBySide ? okayver::VersionsDir(h.launcherDir) / v : h.launcherDir;
    req.selfExe = h.selfExe;
    req.sources = h.sources;
    req.fetchText = h.fetchText;
    req.editorBusy = EditorBusyFor(h, v, sideBySide);
    req.setAsideJournal = setAsideJournal;
    st.verify = okayverifyjob::StartVerify(req);
    st.verifyReported = false;
    st.verifyShowExtra = false;
    st.autoRepair = false;
    if (!st.verify) Toast(h, "Couldn't start checking the files.", 2);
    else if (h.log) h.log("verify files: checking " + V(v) + (sideBySide ? " (Versions/" + v + ")" : " (this install)"));
}

/// Repair what the check found bad; `everything`: download every checked file again (the programs of a version without a per-file list).
void StartVerifyRepair(const Host& h, bool everything = false) {
    State& st = S();
    if (!st.verify || !st.verify->done || st.verify->repairing) return;
    okayverifyjob::Join(*st.verify);
    const okayverifyjob::Request req = st.verify->req;
    st.verify = okayverifyjob::StartRepair(std::move(st.verify), EditorBusyFor(h, req.version, req.sideBySide), everything);
    st.verifyReported = false;
    if (!st.verify) Toast(h, "Couldn't start the repair. Check the files again.", 2);
    else if (h.log) h.log("verify files: repairing " + std::to_string(st.verify->report.bad.size()) + " file(s) of " + V(req.version));
}

/// Collect a finished check or repair: the log lines and a toast. The result stays on the page.
void TickVerify(const Host& h) {
    State& st = S();
    if (!st.verify || !st.verify->done || st.verifyReported) return;
    okayverifyjob::Join(*st.verify);
    st.verifyReported = true;
    okayverifyjob::Job& j = *st.verify;
    auto log = [&](const std::string& line) { if (h.log) h.log("verify files: " + line); };
    if (!j.error.empty()) { log(j.error); Toast(h, j.error, 2); return; }
    if (!j.setAsideTo.empty()) log("the damaged journal was set aside as " + j.setAsideTo + " (kept); every file was checked");
    st.installedDirty = true;   // (a version whose full check was owed may be listed again)
    if (!j.repairing && j.req.setAsideJournal && !j.report.bad.empty() && !j.report.cancelled && j.inBucket && !h.updateBusy &&
        !EditorBusyFor(h, j.req.version, j.req.sideBySide)) {
        // "Set the damaged journal aside and check all files" repairs what the full check found without a second click.
        log(V(j.req.version) + ": " + okayverify::ScanSummary(j.report) + " Repairing them.");
        StartVerifyRepair(h);
        return;
    }
    if (!j.repairing) {
        const std::string sum = okayverify::ScanSummary(j.report);
        log(V(j.req.version) + ": " + sum);
        for (const std::string& l : okayverify::DetailLines(j.expected, j.report, 200)) log("  " + l);
        for (const std::string& l : j.report.leftovers) log("  removed a leftover of an earlier repair: " + l);
        const bool autoRepair = st.autoRepair;
        st.autoRepair = false;
        if (autoRepair && okayverify::DescribeScan(j.expected, j.report).canRepair && !h.updateBusy && j.inBucket) { StartVerifyRepair(h); return; }
        Toast(h, sum, j.report.bad.empty() && !j.report.cancelled ? 1 : 2);
        return;
    }
    const std::string sum = okayverify::RepairSummary(j.report, j.repair, j.rechecked ? &j.recheck : nullptr);
    log(V(j.req.version) + ": " + sum);
    for (const std::string& p : j.repair.repaired) log("  repaired " + p);
    for (const auto& f : j.repair.failed) log("  not repaired " + f.first + ": " + f.second);
    if (j.rechecked) for (const std::string& l : okayverify::DetailLines(j.expected, j.recheck, 200)) log("  still bad after the repair: " + l);
    Toast(h, sum, j.repair.ok() && j.rechecked && j.recheck.bad.empty() ? 1 : 2);
    if (j.launcherReplaced && h.launcherRepaired) h.launcherRepaired();   // the launcher's own file: restart the way an update does
    st.installedDirty = true;
}

/// The "Verify files" panel: a progress bar with file counts and Cancel while it runs (the work is on a worker thread: the window never
/// waits), then the result in plain words: OK, or what is missing / changed with what Repair does for each, ONE Repair button, and what could
/// not be checked. Drawn where the check was started: under THIS VERSION for this install, under its row for a version next to it.
void DrawVerifyBody(const Host& h) {
    State& st = S();
    okayverifyjob::Job& j = *st.verify;
    const std::string what = V(j.req.version) + (j.req.sideBySide ? ", installed next to this version" : ", this install");
    ImGui::PushTextWrapPos(0.0f);
    if (!j.done) {
        const char* doing = !j.repairing ? "Checking the files of " : j.everything ? "Downloading the programs of " : "Repairing the files of ";
        ImGui::TextUnformatted((doing + what + "\xE2\x80\xA6").c_str());
        const std::string step = okayverifyjob::Step(j);
        const int n = j.count.load(), i = j.index.load();
        const std::uint64_t done = j.doneBytes.load(), total = j.totalBytes.load();
        float frac = 0.0f;
        if (total > 0) frac = std::min(1.0f, (float)((double)done / (double)total));
        else if (n > 0) frac = std::min(1.0f, (float)std::max(i - 1, 0) / (float)n);
        std::string overlay;
        if (n > 0) overlay = "File " + std::to_string(std::max(i, 1)) + " of " + std::to_string(n);
        if (total > 0) overlay += (overlay.empty() ? "" : "  \xC2\xB7  ") + HumanSize(std::min(done, total)) + " of " + HumanSize(total);
        const float cancelW = okl::FitButtonW("Cancelling\xE2\x80\xA6", okl::UiPx(96.0f)), bh = okl::UiPx(26.0f);
        const float barW = std::max(okl::UiPx(160.0f), std::min(okl::UiPx(460.0f), ImGui::GetContentRegionAvail().x - cancelW - okl::UiPx(12.0f)));
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, h.accent);
        ImGui::ProgressBar(std::max(0.0f, frac), ImVec2(barW, bh), overlay.c_str());
        ImGui::PopStyleColor();
        ImGui::SameLine(0, okl::UiPx(10.0f));
        ImGui::BeginDisabled(j.cancel.load());
        if (ImGui::Button(j.cancel ? "Cancelling\xE2\x80\xA6" : "Cancel", ImVec2(cancelW, bh))) j.cancel = true;
        ImGui::EndDisabled();
        ImGui::TextDisabled("%s", Fit(step, ImGui::GetContentRegionAvail().x).c_str());
        ImGui::PopTextWrapPos();
        return;
    }
    bool close = false, again = false;
    ImGui::TextDisabled("%s", what.c_str());
    bool setAside = false;
    if (!j.error.empty()) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kRed), "%s", j.error.c_str());
        if (!j.damagedJournal.empty()) {   // stage 7, follow-up 13: the one way out, never taken without the person
            ImGui::Dummy(ImVec2(0, 4));
            const char* label = "Set the damaged journal aside and check all files";
            ImGui::BeginDisabled(h.updateBusy);
            if (AccentButton(h, label, ImVec2(okl::FitButtonW(label, okl::UiPx(140.0f)), okl::UiPx(30.0f)))) setAside = true;
            ImGui::EndDisabled();
        }
    } else if (!j.repairing) {
        if (!j.setAsideTo.empty()) ImGui::TextDisabled("The damaged journal was set aside (kept as %s).", j.setAsideTo.c_str());
        const okayverify::Report& r = j.report;
        const okayverify::ResultView v = okayverify::DescribeScan(j.expected, r, 8);
        // Green only for a complete check with every file fine; a check of the programs only is never shown as "all OK" (owner's screenshot,
        // v2.904.0.540: "All 6 files OK" in green next to "Full check not available").
        const ImVec4 col = v.tone == okayverify::Tone::Good ? ImGui::ColorConvertU32ToFloat4(kGreen)
                         : v.tone == okayverify::Tone::Bad ? ImGui::ColorConvertU32ToFloat4(kAmber)
                         : ImGui::ColorConvertU32ToFloat4(ImGui::GetColorU32(ImGuiCol_Text));
        ImGui::TextColored(col, "%s", v.headline.c_str());
        for (const std::string& l : v.lines) ImGui::BulletText("%s", l.c_str());
        if (!v.unchecked.empty()) ImGui::TextUnformatted(v.unchecked.c_str());
        if (!r.extra.empty()) {
            ImGui::TextDisabled("%d %s in the install folder that the release does not have. They are never deleted: they may be yours.",
                                (int)r.extra.size(), r.extra.size() == 1 ? "file is" : "files are");
            if (ImGui::SmallButton(st.verifyShowExtra ? "Hide them" : "Show them")) st.verifyShowExtra = !st.verifyShowExtra;
            if (st.verifyShowExtra) {
                for (std::size_t k = 0; k < r.extra.size() && k < 50; ++k) ImGui::TextDisabled("  %s", r.extra[k].c_str());
                if (r.extra.size() > 50) ImGui::TextDisabled("  ... and %d more", (int)(r.extra.size() - 50));
            }
        }
        // One action: Repair the bad files, or (only the programs checked, all fine) download the programs again. Never "reinstall".
        if ((v.canRepair || v.offerRedownload) && !r.cancelled) {
            int editorBad = 0;
            for (const okayverify::FileCheck& c : r.bad) if (c.index < j.expected.files.size() && j.expected.files[c.index].part == "editor") ++editorBad;
            const bool editorParts = v.offerRedownload ? true : editorBad > 0;
            const bool editorBusy = editorParts && EditorBusyFor(h, j.req.version, j.req.sideBySide);
            const bool blocked = editorBusy || h.updateBusy || !j.inBucket;
            ImGui::Dummy(ImVec2(0, okl::UiPx(4.0f)));
            const std::string label = v.canRepair ? v.repairLabel : v.redownloadLabel;
            ImGui::BeginDisabled(blocked);
            bool go = false;
            if (v.canRepair) go = AccentButton(h, label.c_str(), ImVec2(okl::FitButtonW(label.c_str(), okl::UiPx(140.0f)), okl::UiPx(30.0f)));
            else go = ImGui::Button(label.c_str(), ImVec2(okl::FitButtonW(label.c_str(), okl::UiPx(140.0f)), okl::UiPx(30.0f)));
            ImGui::EndDisabled();
            if (go) StartVerifyRepair(h, !v.canRepair);
            if (editorBusy) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "Close the editor first: it is using files of this version.");
            else if (h.updateBusy) ImGui::TextDisabled("An update is running. Repair when it has finished.");
            else if (!j.inBucket) ImGui::TextDisabled("This version is no longer on the download server, so its files can't be downloaded again.");
            else ImGui::TextDisabled("Each file comes from the OkaySpace download server and is checked against its published checksum before it is "
                                     "used. Your projects and settings are not touched.");
        }
        // The installer only when some file can't be repaired on its own and the version list names an installer (never a dead link).
        if (okayverify::NeedsReinstall(j.expected, r)) {
            ImGui::Dummy(ImVec2(0, 2));
            if (!j.installerUrl.empty() && h.openFolder) {
                if (ImGui::Button("Download the installer")) h.openFolder(j.installerUrl);
                ImGui::TextDisabled("Some files can't be repaired one by one; this version's installer puts every file back. Your projects and settings stay.");
            } else {
                ImGui::TextDisabled("Some files can't be repaired one by one, and this version has no installer on the download server. "
                                    "Installing a newer version gives you a complete copy.");
            }
        }
    } else {
        const okayverify::Report* again2 = j.rechecked ? &j.recheck : nullptr;
        const bool whole = j.repair.ok() && again2 && again2->bad.empty();
        const ImVec4 col = whole && again2->full ? ImGui::ColorConvertU32ToFloat4(kGreen)
                         : whole ? ImGui::ColorConvertU32ToFloat4(ImGui::GetColorU32(ImGuiCol_Text)) : ImGui::ColorConvertU32ToFloat4(kAmber);
        ImGui::TextColored(col, "%s", okayverify::RepairSummary(j.report, j.repair, again2).c_str());
        for (std::size_t k = 0; k < j.repair.failed.size() && k < 8; ++k)
            ImGui::BulletText("%s: %s", j.repair.failed[k].first.c_str(), j.repair.failed[k].second.c_str());
        if (again2 && !again2->full && again2->bad.empty()) ImGui::TextUnformatted(okayverify::DescribeScan(j.expected, *again2).unchecked.c_str());
        if (j.launcherReplaced) ImGui::TextDisabled("The launcher's own file was repaired: it restarts to finish.");
    }
    ImGui::Dummy(ImVec2(0, okl::UiPx(4.0f)));
    if (ImGui::Button("Check files again")) again = true;
    ImGui::SameLine(0, 8);
    if (ImGui::Button("Close")) close = true;
    ImGui::PopTextWrapPos();
    if (setAside) StartVerify(h, j.req.version, j.req.sideBySide, true);
    else if (again) StartVerify(h, j.req.version, j.req.sideBySide);
    else if (close) st.verify.reset();
}

/// The panel for this install (a card under THIS VERSION), or for an installed version (`version`, drawn inside its row's place).
void DrawVerify(const Host& h, bool sideBySide, const std::string& version = std::string()) {
    State& st = S();
    if (!st.verify || st.verify->req.sideBySide != sideBySide || (sideBySide && st.verify->req.version != version)) return;
    if (!sideBySide) {
        CardBegin(h.cardBg, "##ververify", "VERIFY FILES");
        DrawVerifyBody(h);
        CardEnd();
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, okaytheme::InkV(0.11f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
    ImGui::BeginChild("##ververifyrow", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    DrawVerifyBody(h);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, okl::UiPx(6.0f)));
}

// ---- the cards -----------------------------------------------------------------------------------------------------------------------

void DrawRequestBanner(const Host& h) {
    State& st = S();
    if (st.requested.empty()) return;
    const RequestBanner b = DescribeRequest(st.requested, h.currentVersion, st.installedVersions, st.haveIndex && !st.indexJob,
                                            st.index.ok, st.highlight);
    const std::string& text = b.text;
    const ImU32 col = b.Satisfied() ? kGreen : kAmber;
    const ImVec4 base = col == kGreen ? okaytheme::SuccessFill() : okaytheme::WarningFill();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(base.x, base.y, base.z, 0.14f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 12));
    ImGui::BeginChild("##verreq", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - 90.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SameLine(ImGui::GetCursorStartPos().x + w - 76.0f);
    if (ImGui::SmallButton("Dismiss")) { st.requested.clear(); st.highlight.clear(); }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 10));
}

/// Long explanations live in a "(?)" next to their control: the text is broken into lines here (the tooltip does not wrap by itself).
std::string WrapTip(const std::string& s, std::size_t width = 72) {
    std::string out, line;
    std::size_t start = 0;
    while (start <= s.size()) {
        std::size_t sp = s.find(' ', start);
        if (sp == std::string::npos) sp = s.size();
        const std::string word = s.substr(start, sp - start);
        if (!line.empty() && line.size() + 1 + word.size() > width) { out += line + "\n"; line.clear(); }
        line += (line.empty() ? "" : " ") + word;
        start = sp + 1;
    }
    return out + line;
}
void HelpMark(const std::string& text) {
    ImGui::SameLine(0, okl::UiPx(8.0f));
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", WrapTip(text).c_str());
}

/// The status at the top: this version, one state (Up to date / Update available / Needs a repair / ...), one short sentence and ONE main
/// button for that state; Verify files, Refresh versions and Open install folder as small buttons under it.
void DrawThisVersion(const Host& h) {
    State& st = S();
    const std::string cur = okayver::NormalizeVersion(h.currentVersion);
    const std::string testHead = GlobalSettings().testBuilds && st.testBuilds.ok ? TestBuildHead(st.testBuilds, cur) : std::string();
    const TopStatus top = DescribeTop(cur, !h.programsNote.empty(), st.haveIndex, st.index, GlobalSettings().channel, testHead, h.skippedUpdate);
    st.top = top;
    CardBegin(h.cardBg, "##verthis", "THIS VERSION");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float W = ImGui::GetContentRegionAvail().x;
    const std::string title = cur.empty() ? "Development build" : V(cur);
    // The main button for this state, on the right of the title.
    std::string mainLbl;
    switch (top.kind) {
        case TopStatus::UpdateAvailable: mainLbl = "Update now"; break;
        case TopStatus::NeedsRepair: mainLbl = h.repair ? "Repair" : ""; break;
        case TopStatus::Unknown: mainLbl = "Try again"; break;
        case TopStatus::UpToDate: mainLbl = "Verify files"; break;
        default: break;
    }
    const float bh = okl::UiPx(36.0f);
    const float mainW = mainLbl.empty() ? 0.0f : okl::FitButtonW(mainLbl.c_str(), okl::UiPx(150.0f));
    const float textW = W - mainW - okl::UiPx(20.0f);
    DrawTextAt(dl, ImVec2(p0.x, p0.y), Fit(title, textW / 1.35f, 1.35f).c_str(), ImGui::GetColorU32(ImGuiCol_Text), 1.35f);
    float x = p0.x + std::min(TextWidth(title.c_str(), 1.35f), textW) + okl::UiPx(12.0f);
    if (st.haveIndex && st.index.ok && !cur.empty()) {
        if (cur == st.index.latest) x += DrawPill(dl, ImVec2(x, p0.y + 6), "Latest", Tint(h.accent, 0.32f), ImGui::GetColorU32(ImGuiCol_Text)) + 6.0f;
        if (okayver::SameLine(cur, st.index.lts)) x += DrawPill(dl, ImVec2(x, p0.y + 6), "LTS", okaytheme::SuccessFillU32(0.353f), ImGui::GetColorU32(ImGuiCol_Text)) + 6.0f;
    }
    // The state: a coloured dot and its words, then one short sentence.
    const ImU32 dot = top.kind == TopStatus::UpToDate ? kGreen : top.kind == TopStatus::UpdateAvailable ? ImGui::GetColorU32(h.accent)
                    : top.kind == TopStatus::NeedsRepair || top.kind == TopStatus::Unknown ? kAmber : ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const float titleH = ImGui::GetTextLineHeight() * 1.35f, lineH = ImGui::GetTextLineHeight();
    const float sy = p0.y + titleH + okl::UiPx(8.0f);
    dl->AddCircleFilled(ImVec2(p0.x + okl::UiPx(5.0f), sy + lineH * 0.5f), okl::UiPx(4.5f), dot);
    DrawTextAt(dl, ImVec2(p0.x + okl::UiPx(16.0f), sy), Fit(top.label, textW - okl::UiPx(16.0f)).c_str(), ImGui::GetColorU32(ImGuiCol_Text));
    std::string sentence = top.sentence;
    const std::string launcher = okayver::NormalizeVersion(h.launcherVersion);
    if (top.kind != TopStatus::NeedsRepair && !launcher.empty() && !cur.empty() && launcher != cur)
        sentence = "The editor and player are " + V(cur) + "; this launcher window is still " + V(launcher) + " until you restart it.";
    const float sy2 = sy + lineH + okl::UiPx(4.0f);
    if (!sentence.empty()) DrawTextAt(dl, ImVec2(p0.x, sy2), Fit(sentence, textW).c_str(), ImGui::GetColorU32(ImGuiCol_TextDisabled));
    const float blockH = (sy2 + lineH) - p0.y;
    if (!mainLbl.empty()) {
        ImGui::SetCursorScreenPos(ImVec2(p0.x + W - mainW, p0.y + (blockH - bh) * 0.5f));
        ImGui::BeginDisabled(top.kind == TopStatus::UpToDate && VerifyRunning());
        if (AccentButton(h, mainLbl.c_str(), ImVec2(mainW, bh))) {
            if (top.kind == TopStatus::UpdateAvailable) { if (h.startUpdate) h.startUpdate(); }
            else if (top.kind == TopStatus::NeedsRepair) h.repair();
            else if (top.kind == TopStatus::Unknown) { StartIndex(h); st.installedDirty = true; }
            else StartVerify(h, cur, false);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (top.kind == TopStatus::NeedsRepair && !h.programsNote.empty()) ImGui::SetTooltip("%s", WrapTip(h.programsNote).c_str());
            else if (top.kind == TopStatus::UpToDate) ImGui::SetTooltip("Check every file of this install against its published checksums, and repair the bad ones.");
            else if (top.kind == TopStatus::UpdateAvailable) ImGui::SetTooltip("%s", WrapTip("Downloads " + V(top.version) + " with its checksums and replaces this version. The version you have now is kept in Versions (Keep previous versions).").c_str());
        }
        ImGui::EndDisabled();
    }
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + blockH + okl::UiPx(12.0f)));
    // The other actions, small.
    const float sh = okl::UiPx(26.0f);
    if (top.kind != TopStatus::UpToDate) {
        ImGui::BeginDisabled(VerifyRunning() || cur.empty());
        if (ImGui::Button("Verify files", ImVec2(okl::FitButtonW("Verify files", okl::UiPx(100.0f)), sh))) StartVerify(h, cur, false);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(cur.empty() ? "A development build has no published files to check against."
                                          : "Check every file of this install against its published checksums, and repair the bad ones.");
        ImGui::EndDisabled();
        ImGui::SameLine(0, okl::UiPx(8.0f));
    }
    const bool busy = st.indexJob != nullptr;
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(busy ? "Looking\xE2\x80\xA6" : "Refresh versions", ImVec2(okl::FitButtonW("Refresh versions", okl::UiPx(100.0f)), sh))) { StartIndex(h); st.installedDirty = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Read the version list from the download server again, and look at what is installed.");
    ImGui::EndDisabled();
    ImGui::SameLine(0, okl::UiPx(8.0f));
    if (ImGui::Button("Open install folder", ImVec2(okl::FitButtonW("Open install folder", okl::UiPx(100.0f)), sh)) && h.openFolder) h.openFolder(h.launcherDir.string());
    // The update the person skipped ("Skip this version"): still there, with the way back.
    if (!h.skippedUpdate.empty()) {
        ImGui::Dummy(ImVec2(0, 4));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(okay::updateview::SkippedLine(h.skippedUpdate).c_str());
        ImGui::SameLine(0, 12);
        if (h.installSkipped && ImGui::Button("Install", ImVec2(okl::FitButtonW("Install", okl::UiPx(100.0f)), 0))) h.installSkipped(h.skippedUpdate);
    }
    // How complete the version list is (one line; the reason in full under "(?)").
    if (st.haveIndex && st.index.ok && !st.index.note.empty()) {
        ImGui::Dummy(ImVec2(0, 2));
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "The version list is incomplete.");
        HelpMark(st.index.note);
    }
    CardEnd();
}

void DrawDefaultEditor(const Host& h, float width) {
    State& st = S();
    Settings& set = GlobalSettings();
    const std::string cur = okayver::NormalizeVersion(h.currentVersion);
    const std::string thisLabel = "This version" + (cur.empty() ? std::string() : " (" + V(cur) + ")");
    const std::string preview = set.defaultEditor.empty() ? thisLabel : V(set.defaultEditor);
    ImGui::SetNextItemWidth(width);
    if (okl::BeginSlateCombo("##defed", preview.c_str())) {
        if (ImGui::Selectable(thisLabel.c_str(), set.defaultEditor.empty())) { set.defaultEditor.clear(); if (h.savePrefs) h.savePrefs(); }
        for (const Installed& i : st.installed) {
            std::string label = V(i.version);
            if (st.haveIndex && okayver::SameLine(i.version, st.index.lts)) label += "   long-term support";
            if (ImGui::Selectable(label.c_str(), set.defaultEditor == i.version)) { set.defaultEditor = i.version; if (h.savePrefs) h.savePrefs(); }
        }
        ImGui::EndCombo();
    }
}

/// Updates: the channel, test builds and the default editor, one line each; the explanations are in "(?)".
void DrawChannel(const Host& h) {
    State& st = S();
    Settings& set = GlobalSettings();
    CardBegin(h.cardBg, "##verchan", "UPDATES");
    const float labelW = std::max({TextWidth("Follow"), TextWidth("Get test builds"), TextWidth("Default editor")}) + okl::UiPx(16.0f);
    const float x0 = ImGui::GetCursorPosX();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Follow");
    ImGui::SameLine(x0 + labelW);
    DrawChannelCombo(h, okl::UiPx(260.0f));
    HelpMark(set.channel == Channel::Latest
                 ? "Latest gets every new release as soon as it is out: new features and fixes. Long-term support (LTS) is a version that only gets "
                   "fixes, for projects that should keep working exactly as they do now."
                 : "The long-term-support version only gets fixes. The launcher itself is never downgraded: when it is newer than the long-term-support "
                   "line, the long-term-support editor is installed next to it (in Versions) and you can make it your default editor.");

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Get test builds");
    ImGui::SameLine(x0 + labelW);
    if (okl::ToggleSwitch("##vertestbuilds", &set.testBuilds)) {
        if (h.testBuildsChanged) h.testBuildsChanged(); else if (h.savePrefs) h.savePrefs();   // (DrawPage reads the lists again)
    }
    HelpMark("Test builds are made for testing before a release and can be broken. Only the newest " + std::to_string(okay::testbuild::kKept) +
             " are kept and can be installed.");

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Default editor");
    ImGui::SameLine(x0 + labelW);
    DrawDefaultEditor(h, okl::UiPx(260.0f));
    HelpMark("The editor that opens projects that have no version yet. Projects with a version open with an editor of their own version when "
             "one is installed.");

    if (set.channel == Channel::Lts && st.haveIndex) {
        ImGui::Dummy(ImVec2(0, 6));
        const ChannelDecision d = DecideChannel(Channel::Lts, h.currentVersion, st.index.latest, st.index.lts, st.installedVersions);
        const bool busy = st.job != nullptr;
        ImGui::AlignTextToFramePadding();
        switch (d.kind) {
            case ChannelDecision::InstallSideBySide:
            case ChannelDecision::UpdateSideBySide: {
                const bool first = d.kind == ChannelDecision::InstallSideBySide;
                const std::string sentence = first ? "Install " + V(d.version) + " next to this version." : V(d.version) + " is out. Update the copy next to this version.";
                const std::string label = (first ? "Install " : "Update to ") + V(d.version);
                ImGui::TextUnformatted(sentence.c_str());
                ImGui::SameLine(0, 12);
                ImGui::BeginDisabled(busy);
                if (AccentButton(h, label.c_str(), ImVec2(0, 0))) BeginInstall(h, d.version);
                ImGui::EndDisabled();
                break;
            }
            case ChannelDecision::UpdateInPlace: ImGui::TextUnformatted((V(d.version) + " is out for the long-term-support line. " + d.note).c_str()); break;
            case ChannelDecision::NoInfo: ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "%s", d.note.c_str()); break;
            case ChannelDecision::None: ImGui::TextDisabled("%s", d.note.c_str()); break;
        }
        const std::string have = okayver::ResolveKeepTarget(st.index.lts, st.installedVersions);
        if (!have.empty() && d.kind != ChannelDecision::UpdateInPlace && set.defaultEditor != have) {
            if (AccentButton(h, ("Use " + okayver::LineLabel(have) + " as my default editor").c_str(), ImVec2(0, 0))) {
                set.defaultEditor = have;
                if (h.savePrefs) h.savePrefs();
                Toast(h, V(have) + " is now your default editor.", 1);
            }
        }
    }
    CardEnd();
}

/// One row of a version list: the version, pills, a line of detail, and room on the right for `rightW` pixels of controls.
struct Row {
    ImVec2 p0;
    float width = 0, height = 58.0f;
    ImDrawList* dl = nullptr;
};
/// `height` and every offset inside a row are pixels at UI scale 1: they grow with Settings > Appearance > UI scale (okl::UiPx), as the text does,
/// so the title, the detail line and the buttons never overlap at a bigger scale.
Row RowBegin(float height = 58.0f) {
    Row r;
    r.p0 = ImGui::GetCursorScreenPos();
    r.width = ImGui::GetContentRegionAvail().x;
    r.height = okl::UiPx(height);
    r.dl = ImGui::GetWindowDrawList();
    return r;
}
void RowEnd(const Row& r, bool divider = true) {
    ImGui::SetCursorScreenPos(ImVec2(r.p0.x, r.p0.y + r.height));
    ImGui::Dummy(ImVec2(r.width, 0));
    if (divider) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        r.dl->AddLine(ImVec2(p.x, p.y - 1), ImVec2(p.x + r.width, p.y - 1), okaytheme::Ink(14), 1.0f);
    }
}
void RowHighlight(const Host& h, const Row& r) {
    r.dl->AddRectFilled(ImVec2(r.p0.x - 8, r.p0.y + 1), ImVec2(r.p0.x + r.width + 8, r.p0.y + r.height - 2), Tint(h.accent, 0.10f), 8.0f);
    r.dl->AddRect(ImVec2(r.p0.x - 8, r.p0.y + 1), ImVec2(r.p0.x + r.width + 8, r.p0.y + r.height - 2), Tint(h.accent, 0.70f), 8.0f, 0, 1.4f);
    if (S().scrollToHighlight) { ImGui::SetScrollHereY(0.35f); S().scrollToHighlight = false; }
}

/// "v2.850.1" and its pills; returns the x after them.
float RowTitle(const Host& h, const Row& r, const std::string& version, bool latest, bool lts, bool isDefault) {
    State& st = S();
    (void)st;
    const std::string title = V(version);
    DrawTextAt(r.dl, ImVec2(r.p0.x, r.p0.y + okl::UiPx(7)), title.c_str(), ImGui::GetColorU32(ImGuiCol_Text), 1.14f);
    float x = r.p0.x + TextWidth(title.c_str(), 1.14f) + okl::UiPx(10.0f);
    const ImU32 fg = ImGui::GetColorU32(ImGuiCol_Text);
    const float py = r.p0.y + okl::UiPx(9);
    if (latest) x += DrawPill(r.dl, ImVec2(x, py), "Latest", Tint(h.accent, 0.32f), fg) + okl::UiPx(6.0f);
    if (lts) x += DrawPill(r.dl, ImVec2(x, py), "LTS", okaytheme::SuccessFillU32(0.353f), fg) + okl::UiPx(6.0f);
    if (isDefault) x += DrawPill(r.dl, ImVec2(x, py), "Default editor", okaytheme::Ink(30), fg) + okl::UiPx(6.0f);
    return x;
}

/// One installed version as a card of its own: the version and its badges, size, where it came from, last used, the projects saved with it,
/// then its actions (Verify files, Repair, Make default, Open folder, Remove). Its Verify files panel opens inside the card.
void DrawInstalledRow(const Host& h, const Installed& in, bool last) {
    State& st = S();
    Settings& set = GlobalSettings();
    (void)last;
    ImGui::PushID(in.version.c_str());
    const bool lts = st.haveIndex && st.index.ok && okayver::SameLine(in.version, st.index.lts);
    const bool latest = st.haveIndex && st.index.ok && in.version == st.index.latest;
    const bool isDefault = set.defaultEditor == in.version;
    const bool mine = st.verify && st.verify->req.sideBySide && st.verify->req.version == in.version;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, in.version == st.highlight ? ImVec4(h.accent.x, h.accent.y, h.accent.z, 0.12f) : ImVec4(okaytheme::InkV(0.075f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 12));
    ImGui::BeginChild("##instcard", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    if (in.version == st.highlight && st.scrollToHighlight) { ImGui::SetScrollHereY(0.35f); st.scrollToHighlight = false; }
    const float lineH = ImGui::GetTextLineHeight();
    const float bh = okl::UiPx(28.0f);
    Row r = RowBegin(10.0f);
    r.height = okl::UiPx(34.0f) + lineH * 2.0f + okl::UiPx(10.0f) + bh;
    RowTitle(h, r, in.version, latest, lts, isDefault);
    const std::string size = HumanSize(in.bytes);
    DrawTextAt(r.dl, ImVec2(r.p0.x + r.width - TextWidth(size.c_str()), r.p0.y + okl::UiPx(9)), size.c_str(), ImGui::GetColorU32(ImGuiCol_TextDisabled));
    std::string sub = in.source == "kept" ? "Kept when the launcher updated" : in.source == "installed" ? "Installed by you" : "Put here by hand";
    if (!in.date.empty()) sub += " on " + in.date;
    sub += "  \xC2\xB7  " + LastUsedText(in.lastUsed, (long long)std::time(nullptr));
    if (lts) sub += "  \xC2\xB7  only gets fixes";
    const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    float y = r.p0.y + okl::UiPx(34.0f);
    DrawTextAt(r.dl, ImVec2(r.p0.x, y), Fit(sub, r.width).c_str(), dim);
    y += lineH + okl::UiPx(2.0f);
    const std::string projects = st.haveProjects ? ProjectsLine(in.version, ProjectsMadeWith(in.version, st.projects)) : std::string();
    if (!projects.empty()) DrawTextAt(r.dl, ImVec2(r.p0.x, y), Fit(projects, r.width).c_str(), dim);
    // The actions.
    const RemoveCheck rc = CheckRemove(in.version, MakeGuards(h), set.defaultEditor, st.installedVersions);
    ImGui::SetCursorScreenPos(ImVec2(r.p0.x, r.p0.y + r.height - bh));
    const float gap = okl::UiPx(8.0f);
    ImGui::BeginDisabled(VerifyRunning());
    if (ImGui::Button("Verify files", ImVec2(okl::FitButtonW("Verify files", okl::UiPx(100.0f)), bh))) StartVerify(h, in.version, true);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Check every file of this version against its published checksums. Nothing is changed until you choose Repair.");
    ImGui::SameLine(0, gap);
    if (ImGui::Button("Repair", ImVec2(okl::FitButtonW("Repair", okl::UiPx(84.0f)), bh))) { StartVerify(h, in.version, true); st.autoRepair = true; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Check every file of this version, download the bad ones again from the download server (each checked against its "
                          "\npublished checksum), then check again. Files that are fine are not downloaded.");
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(isDefault);
    if (ImGui::Button(isDefault ? "Default editor" : "Make default", ImVec2(okl::FitButtonW("Default editor", okl::UiPx(110.0f)), bh))) {
        set.defaultEditor = in.version;
        if (h.savePrefs) h.savePrefs();
        Toast(h, V(in.version) + " is now your default editor. It opens projects that have no version yet.", 1);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("The default editor opens projects that have no version yet.");
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    if (ImGui::Button("Open folder", ImVec2(okl::FitButtonW("Open folder", okl::UiPx(100.0f)), bh)) && h.openFolder) h.openFolder(in.dir.string());
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(rc.kind == RemoveCheck::Blocked);
    if (DangerButton("Remove", ImVec2(okl::FitButtonW("Remove", okl::UiPx(90.0f)), bh))) { st.removeAsk = in.version; st.removeDefault = 0; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", rc.kind == RemoveCheck::Blocked ? WrapTip(rc.reason).c_str() : ("Frees " + HumanSize(in.bytes) + ". You are asked first.").c_str());
    ImGui::EndDisabled();
    RowEnd(r, false);
    if (mine) { ImGui::Dummy(ImVec2(0, okl::UiPx(6.0f))); DrawVerify(h, true, in.version); }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, okl::UiPx(6.0f)));
    ImGui::PopID();
}

/// Version folders that only a full check can make usable again (a damaged journal; stage 7, follow-up 13). No list shows them until then.
void DrawNeedsCheck(const Host& h) {
    State& st = S();
    if (st.needsCheck.empty()) return;
    CardBegin(h.cardBg, "##verneedscheck", "NEEDS A FULL CHECK");
    ImGui::PushTextWrapPos(0.0f);
    for (const NeedsCheck& n : st.needsCheck) {
        ImGui::PushID(n.version.c_str());
        if (n.damagedJournal)
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "%s: an install or repair was cut off, and its journal is damaged and cannot be read "
                               "(%s). Nothing can be undone from it.", V(n.version).c_str(), n.journalFile.u8string().c_str());
        else
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "%s: a damaged journal was set aside; its files have not all been checked yet.",
                               V(n.version).c_str());
        const char* label = n.damagedJournal ? "Set the damaged journal aside and check all files" : "Check all files";
        ImGui::BeginDisabled(VerifyRunning() || h.updateBusy);
        if (ImGui::Button(label)) StartVerify(h, n.version, true, n.damagedJournal);
        ImGui::EndDisabled();
        ImGui::SameLine(0, 10);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("The journal is kept (renamed); every file is checked and the wrong ones are downloaded again.");
        DrawVerify(h, true, n.version);   // (this folder is in no other list, so its check shows here)
        ImGui::PopID();
    }
    ImGui::PopTextWrapPos();
    CardEnd();
}

void DrawInstalled(const Host& h) {
    State& st = S();
    Settings& set = GlobalSettings();
    CardBegin(h.cardBg, "##verinst", "INSTALLED NEXT TO THIS VERSION");
    // Disk use: what the versions next to this one take, and what is free on the drive.
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", DiskSummaryText(st.usage, st.installed.size(), st.freeBytes, st.freeKnown).c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, okl::UiPx(4.0f)));
    if (st.installed.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("None yet. When the launcher updates, the version it replaces is kept here.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 4));
    }
    for (const Installed& in : st.installed) DrawInstalledRow(h, in, &in == &st.installed.back());

    // Keep previous versions: N.
    ImGui::Dummy(ImVec2(0, 6));
    ImGui::PushStyleColor(ImGuiCol_Separator, okaytheme::InkV(0.06f));
    ImGui::Separator();
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, 6));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Keep previous versions:");
    ImGui::SameLine(0, 10);
    ImGui::SetNextItemWidth(72);
    int keep = std::clamp(set.keepPrevious, 0, kMaxKeepPrevious);
    if (okl::SlateCombo("##keepprev", &keep, "0\0" "1\0" "2\0" "3\0" "4\0" "5\0" "6\0" "7\0" "8\0" "9\0")) {
        set.keepPrevious = keep;
        if (h.savePrefs) h.savePrefs();
    }
    HelpMark("When the launcher updates it keeps the version it replaces, up to this many. Versions you install yourself are never removed "
             "automatically.");
    std::vector<std::string> keepList;
    if (!set.defaultEditor.empty()) keepList.push_back(set.defaultEditor);
    const std::string ltsHead = st.haveIndex && st.index.ok ? st.index.lts : set.ltsLine;
    const std::vector<std::string> prune = PlanPrune(st.installed, keep, ltsHead, keepList);
    if (!prune.empty()) {
        std::uint64_t frees = 0;
        for (const Installed& i : st.installed) if (std::find(prune.begin(), prune.end(), i.version) != prune.end()) frees += i.bytes;
        ImGui::Dummy(ImVec2(0, 2));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "%d kept %s over the limit will be removed the next time the launcher updates (%s).",
                           (int)prune.size(), prune.size() == 1 ? "copy is" : "copies are", HumanSize(frees).c_str());
        ImGui::SameLine(0, 12);
        if (ImGui::Button("Remove them now")) {
            const PruneResult pr = Prune(h.launcherDir, keep, ltsHead, MakeGuards(h));
            st.installedDirty = true;
            Toast(h, pr.failed.empty() ? "Removed " + std::to_string(pr.removed.size()) + " older " + (pr.removed.size() == 1 ? "version" : "versions") + "."
                                       : "Some versions could not be removed.", pr.failed.empty() ? 1 : 2);
        }
    }
    CardEnd();
}

void DrawAvailable(const Host& h) {
    State& st = S();
    Settings& set = GlobalSettings();
    CardBegin(h.cardBg, "##veravail", "AVAILABLE TO INSTALL");
    if (!st.haveIndex) {
        ImGui::TextDisabled("Looking up the version list\xE2\x80\xA6");
    } else if (!st.index.ok) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kRed), "%s", st.index.error.c_str());
        ImGui::PopTextWrapPos();
        ImGui::BeginDisabled(st.indexJob != nullptr);
        if (ImGui::Button("Try again", ImVec2(okl::FitButtonW("Try again", okl::UiPx(120.0f)), okl::UiPx(30.0f)))) StartIndex(h);
        ImGui::EndDisabled();
    } else {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Install beside keeps your current version. Update replaces it.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, okl::UiPx(4.0f)));
        // Releases and, with "Get test builds" on, the test builds (marked "(test build)" by V()), newest first: VersionsManager's AvailableRows.
        const std::vector<AvailableRow> rows = AvailableRows(st.index, st.testBuilds, h.currentVersion, st.installedVersions, h.runningMainCount,
                                                             set.skippedVersion);
        if (rows.empty()) ImGui::TextDisabled("Every version in the list is installed or is the one you're running.");
        if (set.testBuilds && st.haveIndex && !st.indexJob && !st.testBuilds.ok && !st.testBuilds.error.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "Test builds: %s", st.testBuilds.error.c_str());
            ImGui::PopTextWrapPos();
        }
        const std::size_t limit = rows.size();   // at most 3 releases and 3 test builds (InstallableWindow): no "show older"
        for (std::size_t i = 0; i < limit; ++i) {
            const Entry& e = *rows[i].entry;
            ImGui::PushID(e.version.c_str());
            const bool mine = st.job && st.job->version == e.version;
            const auto note = st.notes.find(e.version);
            const bool hasNote = note != st.notes.end() && !mine;
            const SpaceCheck space = CheckSpace(rows[i].bytes, st.freeBytes, st.freeKnown);
            const bool warn = !mine && !space.fits;
            // What's New: a release's own notes (the launcher's notes history), a test build's one-line note.
            std::vector<std::string> notes = rows[i].testBuild ? std::vector<std::string>() : ReleaseNotesFor(e.version, st.releaseNotes);
            if (rows[i].testBuild && !e.note.empty()) notes.push_back(e.note);
            const float lineH = ImGui::GetTextLineHeight();
            Row r = RowBegin(58.0f);
            if (!notes.empty()) r.height += lineH + okl::UiPx(6.0f);
            if (warn) r.height += lineH * 2.0f + okl::UiPx(6.0f);
            if (hasNote) r.height += lineH * 2.0f + okl::UiPx(4.0f);
            if (e.version == st.highlight) RowHighlight(h, r);
            const bool test = rows[i].testBuild;
            const bool lts = !test && e.version == st.index.lts, latest = !test && e.version == st.index.latest;
            const float tx = RowTitle(h, r, e.version, latest, lts, false);
            if (rows[i].older) DrawPill(r.dl, ImVec2(tx, r.p0.y + okl::UiPx(9)), "Older", okaytheme::Ink(30), ImGui::GetColorU32(ImGuiCol_Text));
            const std::string action = AvailableAction(e.version, st.top);   // "Update to vX" (the update the top card offers) or "Install beside"
            const bool isUpdate = action != "Install beside";
            const float cancelW = okl::FitButtonW("Cancel", okl::UiPx(84.0f)), installW = okl::FitButtonW(action.c_str(), okl::UiPx(130.0f));
            const float rightW = mine ? okl::UiPx(230.0f) + cancelW + okl::UiPx(16.0f) : installW + okl::UiPx(10.0f);
            std::string sub = rows[i].detail;
            if (mine) {
                std::string file;
                okay::thr::LockMutex(st.job->mu);
                file = st.job->file;
                okay::thr::UnlockMutex(st.job->mu);
                sub = st.job->cancel ? std::string("Cancelling\xE2\x80\xA6") : "Downloading " + file + " (file " + std::to_string(st.job->fileIndex.load()) + " of " + std::to_string(st.job->fileCount.load()) + ")";
            }
            DrawTextAt(r.dl, ImVec2(r.p0.x, r.p0.y + okl::UiPx(33)), Fit(sub, r.width - rightW - okl::UiPx(16.0f)).c_str(), ImGui::GetColorU32(ImGuiCol_TextDisabled));
            float y = r.p0.y + okl::UiPx(33) + lineH + okl::UiPx(6.0f);
            if (mine) {
                const std::uint64_t done = st.job->doneBytes.load(), total = st.job->totalBytes.load();
                const ImVec2 barPos(r.p0.x + r.width - rightW, r.p0.y + okl::UiPx(17));
                ImGui::SetCursorScreenPos(barPos);
                char overlay[64];
                if (total > 0) std::snprintf(overlay, sizeof(overlay), "%s of %s", HumanSize(std::min(done, total)).c_str(), HumanSize(total).c_str());
                else std::snprintf(overlay, sizeof(overlay), "%s", HumanSize(done).c_str());
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, h.accent);
                ImGui::ProgressBar(total > 0 ? std::min(1.0f, (float)((double)done / (double)total)) : 0.0f, ImVec2(okl::UiPx(230.0f), okl::UiPx(24.0f)), overlay);
                ImGui::PopStyleColor();
                ImGui::SetCursorScreenPos(ImVec2(r.p0.x + r.width - cancelW, barPos.y));
                ImGui::BeginDisabled(st.job->cancel.load());
                if (ImGui::Button("Cancel", ImVec2(cancelW, okl::UiPx(24.0f)))) st.job->cancel = true;
                ImGui::EndDisabled();
            } else {
                ImGui::SetCursorScreenPos(ImVec2(r.p0.x + r.width - installW, r.p0.y + okl::UiPx(14)));
                ImGui::BeginDisabled(isUpdate ? (h.updateBusy || !h.startUpdate) : (st.job != nullptr || !rows[i].downloadable || warn));   // (not in the bucket: nowhere to come from; GitHub is never used)
                bool hit = false;
                if (isUpdate || !rows[i].older) hit = AccentButton(h, action.c_str(), ImVec2(installW, okl::UiPx(30.0f)));
                else hit = ImGui::Button(action.c_str(), ImVec2(installW, okl::UiPx(30.0f)));   // an older version: not the obvious choice
                if (hit) { if (isUpdate) h.startUpdate(); else BeginInstall(h, e.version); }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", WrapTip(isUpdate ? "Updates to " + V(e.version) + ": it replaces this version, and the version you have now is kept in "
                                                               "Versions (Keep previous versions). Your projects and settings stay."
                                                     : warn ? space.text
                                                     : st.job != nullptr ? std::string("Another version is downloading. One at a time.")
                                                     : "Puts " + V(e.version) + " next to this version" + (rows[i].bytes ? " (about " + HumanSize(rows[i].bytes) + " to download)" : std::string()) +
                                                       ". Your current version stays; use it with Make default or a project's Open with menu.").c_str());
                ImGui::EndDisabled();
            }
            if (!notes.empty()) {
                ImGui::SetCursorScreenPos(ImVec2(r.p0.x, y - okl::UiPx(2.0f)));
                const bool open = st.notesOpen.count(e.version) > 0;
                const std::string lbl = std::string(open ? "Hide what's new" : "What's new") + (notes.size() > 1 ? " (" + std::to_string(notes.size()) + ")" : std::string());
                if (ImGui::SmallButton(lbl.c_str())) { if (open) st.notesOpen.erase(e.version); else st.notesOpen.insert(e.version); }
                y += lineH + okl::UiPx(6.0f);
            }
            if (warn) {
                ImGui::SetCursorScreenPos(ImVec2(r.p0.x, y));
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + r.width - rightW);
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "%s", space.text.c_str());
                ImGui::PopTextWrapPos();
                y += lineH * 2.0f + okl::UiPx(6.0f);
            }
            if (hasNote) {
                const bool bad = note->second.second == 2;
                ImGui::SetCursorScreenPos(ImVec2(r.p0.x, y));
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + r.width);
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(bad ? kRed : kGreen), "%s", note->second.first.c_str());
                ImGui::PopTextWrapPos();
            }
            const bool open = !notes.empty() && st.notesOpen.count(e.version) > 0;
            RowEnd(r, i + 1 < limit && !open);
            if (open) {
                ImGui::PushTextWrapPos(0.0f);
                ImGui::Indent(okl::UiPx(12.0f));
                for (std::size_t k = 0; k < notes.size() && k < 40; ++k) ImGui::BulletText("%s", notes[k].c_str());
                ImGui::Unindent(okl::UiPx(12.0f));
                ImGui::PopTextWrapPos();
                ImGui::Dummy(ImVec2(0, okl::UiPx(6.0f)));
            }
            ImGui::PopID();
        }
        ImGui::Dummy(ImVec2(0, 4));
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled(set.testBuilds ? "The newest %d releases and the newest %d test builds." : "The newest %d releases.",
                            (int)kInstallableReleases, okay::testbuild::kKept);
        HelpMark("Only these can be installed: the download server keeps only the newest ones. Versions you installed stay installed.");
        ImGui::PopTextWrapPos();
    }
    CardEnd();
}

void DrawModals(const Host& h) {
    State& st = S();
    Settings& set = GlobalSettings();
    if (!st.removeAsk.empty() && !ImGui::IsPopupOpen("Remove this version?")) ImGui::OpenPopup("Remove this version?");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Remove this version?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        const std::string v = st.removeAsk;
        const fs::path dir = okayver::VersionsDir(h.launcherDir) / v;
        std::uint64_t bytes = 0;
        for (const Installed& i : st.installed) if (i.version == v) bytes = i.bytes;
        const RemoveCheck rc = CheckRemove(v, MakeGuards(h), set.defaultEditor, st.installedVersions);
        const std::vector<std::string> made = st.haveProjects ? ProjectsMadeWith(v, st.projects) : std::vector<std::string>();
        ImGui::PushTextWrapPos(okl::UiPx(480.0f));
        ImGui::Text("Remove %s?", V(v).c_str());
        ImGui::TextDisabled("%s", dir.string().c_str());
        ImGui::Dummy(ImVec2(0, 4));
        ImGui::Text("This frees %s on this drive. Your projects are not touched.", HumanSize(bytes).c_str());
        if (!made.empty())
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "%s. After removing, open them with another editor version, or install "
                               "%s again while the download server has it.", ProjectsLine(v, made).c_str(), okayver::LineLabel(v).c_str());
        bool can = rc.kind != RemoveCheck::Blocked;
        if (rc.kind == RemoveCheck::Blocked) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kAmber), "%s", rc.reason.c_str());
        // The default editor: choose the new one here, then remove (never a refusal after the confirmation).
        if (rc.kind == RemoveCheck::NeedsNewDefault) {
            ImGui::Dummy(ImVec2(0, 4));
            ImGui::TextUnformatted(rc.reason.c_str());
            const std::string cur = okayver::NormalizeVersion(h.currentVersion);
            for (std::size_t k = 0; k < rc.newDefaults.size(); ++k) {
                const std::string& d = rc.newDefaults[k];
                const std::string label = d.empty() ? "This version's editor" + (cur.empty() ? std::string() : " (" + V(cur) + ")") : V(d);
                ImGui::RadioButton((label + "##nd" + std::to_string(k)).c_str(), &st.removeDefault, (int)k);
            }
        }
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, 6));
        const char* go = rc.kind == RemoveCheck::NeedsNewDefault ? "Change default and remove" : "Remove";
        ImGui::BeginDisabled(!can);
        if (DangerButton(go, ImVec2(okl::FitButtonW(go, okl::UiPx(120.0f)), 0))) {
            if (rc.kind == RemoveCheck::NeedsNewDefault) {
                const int k = std::clamp(st.removeDefault, 0, (int)rc.newDefaults.size() - 1);
                set.defaultEditor = rc.newDefaults[(std::size_t)k];
                if (h.savePrefs) h.savePrefs();
            }
            const Result r = Remove(h.launcherDir, v, MakeGuards(h));
            Toast(h, r.ok() ? "Removed " + V(v) + ". " + HumanSize(bytes) + " freed." : r.message, r.ok() ? 1 : 2);
            st.removeAsk.clear();
            st.installedDirty = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(okl::FitButtonW("Cancel", okl::UiPx(110.0f)), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { st.removeAsk.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    } else if (!ImGui::IsPopupOpen("Remove this version?")) st.removeAsk.clear();
}

}  // namespace

// ---- the interface ---------------------------------------------------------------------------------------------------------------------

void RequestPage(const std::string& version) {
    State& st = S();
    st.requested = okayver::NormalizeVersion(version);
    st.pageRequested = true;
    st.installedDirty = true;
    ResolveHighlight();
}
bool TakePageRequest() {
    State& st = S();
    const bool r = st.pageRequested;
    st.pageRequested = false;
    return r;
}
bool InstallRunning() { return S().job != nullptr; }
bool VerifyRunning() { return S().verify && !S().verify->done; }
void RequestVerify(const std::string& version) {
    State& st = S();
    st.pageRequested = true;
    st.verifyRequested = true;
    st.verifyRequestVersion = okayver::NormalizeVersion(version);
}
bool IndexBusy() { return S().indexJob != nullptr; }
bool IndexLoaded() { return S().haveIndex; }

const std::vector<std::string>& InstalledVersionsCached(const fs::path& launcherDir) {
    State& st = S();
    if (st.installedDirty || okay::platform::TicksMs32() - st.installedAt > 2500) {
        st.installedVersions = okayver::InstalledVersions(launcherDir);
        st.installedAt = okay::platform::TicksMs32();
        // (the full list with sizes is refreshed by the page itself)
    }
    return st.installedVersions;
}
void InvalidateInstalled() { S().installedDirty = true; }

void Tick(const Host& h) {
    State& st = S();
    if (st.startupRecovery && StartupRecoveryDone(st.startupRecovery)) {   // the start-up recovery finished: the lists may change
        const int removed = FinishStartupRecovery(st.startupRecovery);
        st.startupRecovery = nullptr;
        st.installedDirty = true;
        if (h.log) h.log("versions: recovered the version installs a crash had cut off" + (removed ? " (" + std::to_string(removed) + " removed)" : std::string()));
    }
    if (!st.staleCleaned && !st.startupRecovery) {   // (after the start-up recovery: one recovery at a time)
        st.staleCleaned = true;
        CleanStale(h.launcherDir, std::chrono::minutes(15));   // (not a copy the update thread is still making)
    }
    st.running = h.currentVersion;
    TickVerify(h);
    if (st.verifyRequested && !VerifyRunning()) {   // --verify-files [<version>]: an editor version under Versions/ when it is one, else this install
        st.verifyRequested = false;
        const std::string v = st.verifyRequestVersion;
        bool side = false;
        if (!v.empty() && v != okayver::NormalizeVersion(h.currentVersion))
            for (const Installed& i : ListInstalled(h.launcherDir)) if (i.version == v) side = true;
        StartVerify(h, side ? v : h.currentVersion, side);
    }
    if (st.indexJob && st.indexJob->done) {
        okay::thr::WaitThread(st.indexJob->th, nullptr);
        st.index = std::move(st.indexJob->result);
        st.listsWithTests = st.indexJob->wantTestBuilds;
        st.testBuilds = GlobalSettings().testBuilds ? std::move(st.indexJob->testBuilds) : Index{};   // (switched off while it ran: nothing offered)
        st.indexJob.reset();
        st.haveIndex = true;
        st.indexAt = okay::platform::TicksMs32();
        if (st.index.ok && !st.index.lts.empty()) {
            Settings& set = GlobalSettings();
            const std::string line = okayver::LineOf(st.index.lts);
            if (set.ltsLine != line) { set.ltsLine = line; if (h.savePrefs) h.savePrefs(); }
        }
        ResolveHighlight();
    }
    if (st.job && st.job->done) {
        okay::thr::WaitThread(st.job->th, nullptr);
        const Result r = st.job->result;
        const std::string v = st.job->version;
        st.job.reset();
        st.installedDirty = true;
        switch (r.outcome) {
            case Outcome::Installed:
                st.notes.erase(v);
                if (h.downloadDone) h.downloadDone(v, true, "Installed " + V(v) + ".");
                else Toast(h, "Installed " + V(v) + ".", 1);
                break;
            case Outcome::Cancelled:
                st.notes.erase(v);
                Toast(h, "Cancelled. Nothing was installed.", 0);
                break;
            case Outcome::AlreadyInstalled: st.notes.erase(v); break;
            default:
                st.notes[v] = {r.message, 2};
                if (h.downloadDone) h.downloadDone(v, false, r.message);
                else Toast(h, r.message, 2);
                break;
        }
    }
}

void DrawPage(const Host& h) {
    State& st = S();
    if (!st.haveIndex && !st.indexJob) StartIndex(h);
    if (st.haveIndex && !st.indexJob && st.listsWithTests != GlobalSettings().testBuilds) {   // "Get test builds" moved: read the lists again
        if (!GlobalSettings().testBuilds) st.testBuilds = Index{};
        st.listsWithTests = GlobalSettings().testBuilds;   // (one try per change: a failed start does not retry every frame)
        StartIndex(h);
    }
    if (st.installedDirty || okay::platform::TicksMs32() - st.installedAt > 10000) RefreshInstalled(h);
    DrawRequestBanner(h);
    DrawThisVersion(h);
    DrawVerify(h, false);
    DrawNeedsCheck(h);
    DrawChannel(h);
    DrawInstalled(h);
    DrawAvailable(h);
    DrawModals(h);
}

bool DrawChannelCombo(const Host& h, float width) {
    Settings& set = GlobalSettings();
    int idx = set.channel == Channel::Lts ? 1 : 0;
    ImGui::SetNextItemWidth(width);
    if (!okl::SlateCombo("##updchannel", &idx, "Latest\0Long-term support (LTS)\0")) return false;
    set.channel = idx == 1 ? Channel::Lts : Channel::Latest;
    if (h.savePrefs) h.savePrefs();
    if (h.channelChanged) h.channelChanged();
    return true;
}

void BeginStartupRecovery(const fs::path& launcherDir) {
    State& st = S();
    if (!st.startupRecovery) st.startupRecovery = StartStartupRecovery(launcherDir);
}

void Shutdown() {
    State& st = S();
    if (st.startupRecovery) {   // (it finishes its folder first: a recovery is never cut off half-way on purpose)
        FinishStartupRecovery(st.startupRecovery);
        st.startupRecovery = nullptr;
    }
    if (st.verify) {
        st.verify->cancel = true;
        okayverifyjob::Join(*st.verify);
        st.verify.reset();
    }
    if (st.job) {
        st.job->cancel = true;
        okay::thr::WaitThread(st.job->th, nullptr);
        st.job.reset();
    }
    if (st.indexJob) {
        okay::thr::WaitThread(st.indexJob->th, nullptr);
        st.indexJob.reset();
    }
}

}  // namespace okayversionsui
