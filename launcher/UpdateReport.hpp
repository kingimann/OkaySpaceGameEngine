// UpdateReport.hpp - the updater's "what changes", "what is happening" and "what happened" views, as plain data (the sibling of
// UpdateView.hpp; both are used by the launcher's Software Update dialog and the editor's Engine Update window, so the words and
// the rules exist once). Pure: no UI, no files, no network. It only describes what the update logic already decided and did; the
// security checks (checksums, signatures) are not here and are not changed, their result is only shown.
// Our own code, written for this project. Tested headless (tests/test_update_view.cpp).
#pragma once
#include "okay/Core/StringUtil.hpp"
#include "ProjectVersion.hpp"   // okayver::CompareVersions
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace okay::updateview {

// ---- the What's New text of every version between the two ----------------------------------------------------------------------
struct ChangeBlock { std::string version, title; std::vector<std::string> lines; };

/// dist/CHANGELOG.txt (also published as v<ver>/CHANGELOG.txt): "v2.904.1", a title line, then "- bullet" lines (a bullet may continue
/// on the next, more indented line). Text before the first version line is ignored.
inline std::vector<ChangeBlock> ParseChangelog(const std::string& text) {
    std::vector<ChangeBlock> out;
    auto isVersion = [](const std::string& s) {
        if (s.size() < 3 || s[0] != 'v') return false;
        bool dot = false;
        for (std::size_t i = 1; i < s.size(); ++i) { if (s[i] == '.') dot = true; else if (s[i] < '0' || s[i] > '9') return false; }
        return dot && s.back() != '.';
    };
    for (std::size_t p = 0; p < text.size();) {
        std::size_t e = text.find('\n', p); if (e == std::string::npos) e = text.size();
        std::string ln = text.substr(p, e - p); p = e + 1;
        while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' ')) ln.pop_back();
        if (ln.empty()) continue;
        if (isVersion(ln)) { out.push_back({ln.substr(1), "", {}}); continue; }
        if (out.empty()) continue;
        const std::string t = ln.substr(ln.find_first_not_of(' '));
        ChangeBlock& b = out.back();
        if (t.rfind("- ", 0) == 0) b.lines.push_back(t.substr(2));
        else if (b.lines.empty() && b.title.empty()) b.title = t;
        else if (!b.lines.empty()) b.lines.back() += " " + t;   // a bullet that wraps
    }
    return out;
}

/// The blocks for the versions after `from` up to and including `to`, newest first (nothing for a `from` that is not older).
inline std::vector<ChangeBlock> BlocksBetween(const std::vector<ChangeBlock>& all, const std::string& from, const std::string& to) {
    std::vector<ChangeBlock> out;
    for (const ChangeBlock& b : all)
        if (okayver::CompareVersions(b.version, from) > 0 && okayver::CompareVersions(b.version, to) <= 0) out.push_back(b);
    std::stable_sort(out.begin(), out.end(), [](const ChangeBlock& x, const ChangeBlock& y) { return okayver::CompareVersions(x.version, y.version) > 0; });
    return out;
}

// ---- the files of an update ----------------------------------------------------------------------------------------------------
enum class ItemState { Waiting, Downloading, Checking, Checked, Installing, Done, Failed, NotInstalled };

struct Item {
    std::string file;                 // "OkayEngine.exe"
    long long size = 0;               // download size from versions.json
    bool changed = true;              // the installed file is not the published one
    ItemState state = ItemState::Waiting;
    long long bytesNow = 0;           // while Downloading
    double secondsIn = 0;             // how long this file has been downloading
};

/// What a person calls a file ("OkayEngine editor"): plain, with the program's real name kept in brackets where it helps (rule 19f).
inline std::string FileLabel(const std::string& file) {
    if (file == "OkaySpace.exe") return "OkaySpace launcher";
    if (file == "OkayEngine.exe") return "OkayEngine editor";
    if (file == "OkaySpacePlayer.exe") return "OkaySpacePlayer (game runtime)";
    if (file == "OkaySpaceBrowser.exe") return "OkaySpace Browser";
    if (file == "OkaySpaceScriptEditor.exe") return "Script Editor";
    if (file == "OkaySpaceVisualScript.exe") return "Visual Script editor";
    return file;
}
inline std::string MB(long long b) { char t[32]; std::snprintf(t, sizeof(t), "%.1f MB", (double)b / (1024.0 * 1024.0)); return t; }

struct ChangeRow { std::string label, size, state; bool changed = true; };
struct ChangesView {
    std::string title, summary;                 // "Update from v2.903.9 to v2.904.1" / "3 files change, 52.1 MB to download"
    std::vector<ChangeRow> rows;
    std::vector<ChangeBlock> notes;             // one per version, newest first
};

inline ChangesView BuildChanges(const std::string& from, const std::string& to, const std::vector<Item>& items, const std::vector<ChangeBlock>& all) {
    ChangesView c;
    c.title = "Update from v" + from + " to v" + to;
    int changed = 0; long long bytes = 0;
    for (const Item& it : items) {
        c.rows.push_back({FileLabel(it.file), MB(it.size), it.changed ? "Changed" : "Unchanged", it.changed});
        if (it.changed) { ++changed; bytes += it.size; }
    }
    c.summary = changed == 0 ? std::string("Nothing changes in your programs.")
              : std::to_string(changed) + (changed == 1 ? " file changes, " : " files change, ") + MB(bytes) + " to download";
    c.notes = BlocksBetween(all, from, to);
    return c;
}

// ---- during: one row per file ---------------------------------------------------------------------------------------------------
struct ItemRow {
    std::string label, status, detail;   // "OkayEngine editor", "Downloading", "12.4 of 35.0 MB  3.1 MB/s"
    ItemState state = ItemState::Waiting;
    float progress = -1.0f;              // 0..1 while downloading and the size is known, else -1
    bool current = false;                // the file being worked on (drawn in bold)
};
inline const char* StateWord(ItemState s) {
    switch (s) {
    case ItemState::Waiting: return "Waiting";
    case ItemState::Downloading: return "Downloading";
    case ItemState::Checking: return "Checking fingerprint (SHA-256)";
    case ItemState::Checked: return "Fingerprint OK";
    case ItemState::Installing: return "Installing";
    case ItemState::Done: return "Done";
    case ItemState::Failed: return "Failed";
    case ItemState::NotInstalled: return "Not installed (your old one is kept)";
    }
    return "";
}
inline std::vector<ItemRow> StepRows(const std::vector<Item>& items) {
    std::vector<ItemRow> rows;
    for (const Item& it : items) {
        ItemRow r; r.label = FileLabel(it.file); r.state = it.state; r.status = StateWord(it.state);
        r.current = it.state == ItemState::Downloading || it.state == ItemState::Checking || it.state == ItemState::Installing;
        if (it.state == ItemState::Downloading) {
            char b[96];
            if (it.size > 0) {
                r.progress = std::clamp((float)((double)it.bytesNow / (double)it.size), 0.0f, 1.0f);
                std::snprintf(b, sizeof(b), "%.1f of %.1f MB", (double)it.bytesNow / 1048576.0, (double)it.size / 1048576.0);
            } else std::snprintf(b, sizeof(b), "%.1f MB", (double)it.bytesNow / 1048576.0);
            r.detail = b;
            if (it.secondsIn > 0.5 && it.bytesNow > 0) { std::snprintf(b, sizeof(b), "  %.1f MB/s", (double)it.bytesNow / it.secondsIn / 1048576.0); r.detail += b; }
        }
        rows.push_back(r);
    }
    return rows;
}
/// 0..1 over every file: finished files count whole, the one downloading counts by its bytes. -1 when there are no files.
inline float OverallProgress(const std::vector<Item>& items) {
    if (items.empty()) return -1.0f;
    double done = 0;
    for (const Item& it : items) {
        switch (it.state) {
        case ItemState::Downloading: done += it.size > 0 ? std::clamp((double)it.bytesNow / (double)it.size, 0.0, 1.0) * 0.9 : 0.0; break;
        case ItemState::Checking: done += 0.9; break;
        case ItemState::Checked: case ItemState::Installing: case ItemState::Done: done += 1.0; break;
        default: break;
        }
    }
    return std::clamp((float)(done / (double)items.size()), 0.0f, 1.0f);
}

// ---- after: what was updated, or what failed and what was kept ---------------------------------------------------------------
struct Summary {
    bool ok = false;
    std::string title;
    std::vector<std::string> lines;
    std::string failedFile;
};

/// Why one file failed, as the end of "<file> failed: ...".
inline std::string FailureClause(const std::string& raw) {
    const std::string e = okay::str::LowerAscii(raw);
    auto has = [&](const char* k) { return e.find(k) != std::string::npos; };
    if (has("not the published file") || has("checksum") || has("sha-256") || has("sha256") || has("fingerprint"))
        return "its fingerprint (SHA-256) does not match the published one, so it was not used";
    if (has("reach") || has("offline") || has("network") || has("timed out") || has("timeout") || has("stalled"))
        return "the update server could not be reached";
    if (has("disk") || has("space") || has("no room")) return "there is not enough free disk space";
    if (has("in use") || has("running") || has("locked") || has("replace")) return "it is in use and could not be replaced";
    return "it could not be downloaded or installed";
}

inline Summary BuildSummary(const std::string& from, const std::string& to, const std::vector<Item>& items, bool restartNeeded, const std::string& error = "") {
    Summary s;
    int done = 0, notInstalled = 0;
    std::string failed;
    for (const Item& it : items) {
        if (it.state == ItemState::Failed && failed.empty()) failed = it.file;
        if (it.state == ItemState::Done) ++done;
        if (it.state == ItemState::NotInstalled || it.state == ItemState::Checked) ++notInstalled;
    }
    if (!failed.empty() || !error.empty()) {
        s.ok = false; s.failedFile = failed;
        s.title = "The update didn't finish";
        s.lines.push_back((failed.empty() ? std::string("The update") : FileLabel(failed)) + " failed: " + FailureClause(error) + ".");
        s.lines.push_back("Nothing was changed: v" + from + " is still installed and works.");
        if (notInstalled > 0) s.lines.push_back(std::to_string(notInstalled) + (notInstalled == 1 ? " other file was" : " other files were") + " downloaded and checked but not installed.");
        return s;
    }
    s.ok = true;
    s.title = "Updated to v" + to;
    std::string names; int n = 0;
    for (const Item& it : items) if (it.state == ItemState::Done && it.changed) names += (n++ ? ", " : "") + FileLabel(it.file);
    s.lines.push_back(n == 0 ? std::string("Everything was already up to date.") : "Updated: " + names + ".");
    s.lines.push_back("From v" + from + " to v" + to + ".");
    if (done > 0)
        s.lines.push_back(done == 1 ? std::string("The fingerprint (SHA-256) was checked: it matches.") : "All " + std::to_string(done) + " fingerprints (SHA-256) were checked: they match.");
    s.lines.push_back(restartNeeded ? "Restart OkaySpace to finish." : "No restart is needed.");
    return s;
}

}  // namespace okay::updateview
