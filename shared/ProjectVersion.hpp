#pragma once
// Which engine version a project was made with, and what to do when the version of the editor in front of the
// person differs from it. Header-only and free of engine, ImGui and SDL code, so the editor, the launcher and the
// tests share exactly the same rules (the launcher does not link the engine).
//
//   ParseVersion / FormatVersion / CompareVersions   "2.855.0", "v2.855", "dev", "" and garbage, never throwing
//   LineOf / SameLine / LineLabel                    the release line: the first two numbers ("2.850"); a patch release
//                                                    (2.850.1) stays on its line
//   Decide(projectVersion, runningVersion)           Same, SamePatchLine, Older, Newer, Unknown or DevBuild (words only:
//                                                    whether a project opens is DecideFormat's)
//   kProjectFormat / FormatChanges / DecideFormat    the project format: this build's number, the table of changes that
//                                                    raised it, and Same / Older / Newer for a project
//   FormatOfVersion / ReadsFormat / NewestReadingFormat   which format a version writes; which installed editor reads one
//   ResolveKeepTarget                                which installed editor "Keep" starts: the newest of the project's line
//   ReadProjectStamp / ReadProjectVersion            the `engine_version` line of <project>/project.okayproj
//   RefreshStamp                                     re-read a remembered stamp (a list that stays open while the editor upgrades)
//   WriteProjectVersion / WriteProjectFormat         change only that line (every other byte of the file stays)
//   SetStampInText / FindStampInText                 the same on the text, for callers that write the file whole
//   KeepUnknownLines                                 lines of an existing file a writer does not know, to carry over
//   Versions folder helpers                          where the launcher keeps editors of other versions
//
// The stamp is the engine version that LAST WROTE the project: `engine_version=2.855.0`, one line in
// project.okayproj. Editors that do not know the key ignore it (every reader of that file skips unknown lines), so
// a stamped project still opens in an older editor. Nothing here prints or throws: functions return text or flags.
//
// A second line sits beside it (docs/editor/project_upgrade.md):
//   project_format=1   the PROJECT FORMAT: a small whole number that only goes up when a saved file changes in a way an
//                      older editor cannot read. kProjectFormat is this build's; DecideFormat says whether a project opens
//                      as it is, needs an upgrade, or is too new. Opening a project is decided on this number, never on the
//                      version. A project with no line (saved before formats were numbered) is in the format the editor
//                      that last saved it wrote (FormatOfVersion: format 1 for every release so far).
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include "LongPathForm.hpp"   // SysPath: the Versions folder and its versions past 260 characters on Windows (stage 8)
#include "ProjectCreate.hpp"

namespace okayver {
namespace fs = std::filesystem;

/// The key in project.okayproj: the version that last saved the project (the name is frozen: older editors write it).
inline const char* StampKey() { return "engine_version"; }
/// The key of the project format number.
inline const char* FormatKey() { return "project_format"; }
/// The version lines a writer puts at the top of project.okayproj (KeepUnknownLines leaves them to ComposeProjectFile).
inline bool IsVersionKey(const std::string& key) { return key == StampKey() || key == FormatKey(); }

/// The project format this build reads and writes. Raise it by one only for a change an older editor cannot read, in the
/// same change as a step in the editor's format steps table (editor/ProjectUpgrade.cpp, BuiltinFormatSteps; a test checks
/// the two agree). Format 1: every project saved before formats were numbered (scenes okayscene 1 to 3).
constexpr int kProjectFormat = 1;
/// The command-line flag that says "the person already chose this version for this project: do not ask".
inline const char* KeepVersionFlag() { return "--keep-version"; }
/// The folder, beside the launcher, that holds editors of other versions: <launcher dir>/Versions/<ver>/Tools/<editor>.
inline const char* VersionsDirName() { return "Versions"; }
/// The folder the editor lives in inside an install (and inside every Versions/<ver>/ copy).
inline const char* ToolsDirName() { return "Tools"; }
/// The editor's file name on this platform.
inline const char* EditorExeName() {
#if defined(_WIN32)
    return "OkayEngine.exe";
#else
    return "OkayEngine";
#endif
}

// ---- versions ------------------------------------------------------------------------------------------------------

/// A parsed version. `parts` are the numeric components ("2.855.0" -> 2, 855, 0). A component too big for 64 bits
/// is clamped to the biggest value, so a hostile or corrupt file can't overflow anything.
struct Version {
    bool valid = false;               ///< at least one numeric component was read
    bool dev = false;                 ///< the text was "dev" (an unversioned development build)
    std::vector<std::uint64_t> parts;
};

constexpr std::size_t kMaxVersionChars = 64;   ///< longer text is not a version
constexpr std::size_t kMaxVersionParts = 16;

inline std::string_view TrimSpace(std::string_view s) {
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; };
    while (!s.empty() && ws(s.front())) s.remove_prefix(1);
    while (!s.empty() && ws(s.back())) s.remove_suffix(1);
    return s;
}

/// Read a version out of text: "2.855.0", "v2.855.0", "2.855" (missing parts are zero), " 2.855.0\r\n". A suffix after
/// the last number that starts with '-', '+', '_' or a space is allowed and ignored ("2.855.0-rc1"). "dev" gives
/// `dev = true` and no numbers. Empty text, "garbage", "2.x", "2.855.0banana" and anything longer than 64 characters
/// give `valid = false`.
inline Version ParseVersion(std::string_view text) {
    Version v;
    std::string_view s = TrimSpace(text);
    if (s.empty() || s.size() > kMaxVersionChars) return v;
    if (s.size() >= 3 && (s[0] == 'd' || s[0] == 'D') && (s[1] == 'e' || s[1] == 'E') && (s[2] == 'v' || s[2] == 'V') &&
        (s.size() == 3 || !std::isalnum(static_cast<unsigned char>(s[3])))) {
        v.dev = true;
        return v;
    }
    if (s[0] == 'v' || s[0] == 'V') s.remove_prefix(1);
    std::size_t i = 0;
    std::vector<std::uint64_t> parts;
    while (i < s.size() && parts.size() < kMaxVersionParts) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) break;
        std::uint64_t n = 0;
        bool clamped = false;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            const unsigned d = static_cast<unsigned>(s[i] - '0');
            if (!clamped) {
                if (n > (UINT64_MAX - d) / 10) { n = UINT64_MAX; clamped = true; }
                else n = n * 10 + d;
            }
            ++i;
        }
        parts.push_back(n);
        if (i + 1 < s.size() && s[i] == '.' && std::isdigit(static_cast<unsigned char>(s[i + 1]))) { ++i; continue; }
        break;
    }
    if (parts.empty()) return v;
    if (i < s.size()) {                                              // what follows the last number must be a suffix
        const char c = s[i];
        if (c != '-' && c != '+' && c != '_' && c != ' ') return v;
    }
    v.valid = true;
    v.parts = std::move(parts);
    return v;
}

/// The canonical text of a version: at least three numbers ("2.855" -> "2.855.0"), no "v". Empty when `v` is not valid.
inline std::string FormatVersion(const Version& v) {
    if (!v.valid || v.parts.empty()) return {};
    std::string out;
    const std::size_t n = std::max<std::size_t>(3, v.parts.size());
    for (std::size_t i = 0; i < n; ++i) {
        if (i) out += '.';
        out += std::to_string(i < v.parts.size() ? v.parts[i] : 0ull);
    }
    return out;
}
/// ParseVersion + FormatVersion: "v2.855" -> "2.855.0"; "" for text that is not a version (and for "dev").
inline std::string NormalizeVersion(std::string_view text) { return FormatVersion(ParseVersion(text)); }
/// True for the unversioned development build ("dev").
inline bool IsDevVersion(std::string_view text) { return ParseVersion(text).dev; }
/// The version with exactly one leading "v": "2.903.6" and "v2.903.6" both give "v2.903.6" (no "vv2.903.6" when the text
/// already had one). Not normalized, so a test build's four numbers stay as they are. "" stays "".
inline std::string WithV(std::string_view text) {
    std::string t(TrimSpace(text));
    while (!t.empty() && (t[0] == 'v' || t[0] == 'V')) t.erase(0, 1);
    return t.empty() ? t : "v" + t;
}
/// "v2.855.0" for a version, the text itself otherwise (what the dialogs print).
inline std::string DisplayVersion(std::string_view text) {
    const std::string n = NormalizeVersion(text);
    return n.empty() ? std::string(TrimSpace(text)) : "v" + n;
}

/// -1, 0 or 1 for a < b, a == b, a > b. Numbers compare one component at a time, a missing component is zero
/// ("2.855" == "2.855.0", "2.9" < "2.855"), and a leading "v" is ignored. Text that is not a version ("dev", "",
/// garbage) is older than every real version and equal to other such text, so an unversioned build always looks
/// out of date next to a release and two unknowns never look different.
inline int CompareVersions(std::string_view a, std::string_view b) {
    const Version x = ParseVersion(a), y = ParseVersion(b);
    if (!x.valid || !y.valid) return x.valid == y.valid ? 0 : (x.valid ? 1 : -1);
    const std::size_t n = std::max(x.parts.size(), y.parts.size());
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint64_t p = i < x.parts.size() ? x.parts[i] : 0, q = i < y.parts.size() ? y.parts[i] : 0;
        if (p != q) return p < q ? -1 : 1;
    }
    return 0;
}

// ---- release lines -------------------------------------------------------------------------------------------------
//
// Releases are numbered 2.<build>.<patch>. The first two numbers are the LINE; a long-term line only gets fixes, as
// patch releases of the same build number (2.850.1, 2.850.2). A patch never changes a file format, so two versions of
// one line can open each other's projects with nothing to ask.

/// The line of a version: its first two numbers ("2.850.1" -> "2.850", "v3" -> "3.0"); "" when `text` is not a version.
inline std::string LineOf(std::string_view text) {
    const Version v = ParseVersion(text);
    if (!v.valid) return {};
    return std::to_string(v.parts[0]) + "." + std::to_string(v.parts.size() > 1 ? v.parts[1] : 0ull);
}
/// True when both are versions of the same line ("2.850.0" and "2.850.1"; also true for two spellings of one version).
inline bool SameLine(std::string_view a, std::string_view b) {
    const std::string x = LineOf(a);
    return !x.empty() && x == LineOf(b);
}
/// How a dialog names a line: "v2.850.x"; "" when `text` is not a version.
inline std::string LineLabel(std::string_view text) {
    const std::string l = LineOf(text);
    return l.empty() ? std::string() : "v" + l + ".x";
}
/// The installed editor that "Keep" should start for a project last written by `projectVersion`: the NEWEST installed
/// version of the same line (a 2.850.0 project keeps 2.850.1 when that is what is installed), normalized; "" when
/// no version of that line is installed. Pass the versions that have an editor under Versions/ (InstalledVersions).
inline std::string ResolveKeepTarget(std::string_view projectVersion, const std::vector<std::string>& installedVersions) {
    std::string best;
    for (const std::string& v : installedVersions) {
        if (!SameLine(v, projectVersion)) continue;
        if (best.empty() || CompareVersions(v, best) > 0) best = NormalizeVersion(v);
    }
    return best;
}

// ---- the decision --------------------------------------------------------------------------------------------------

enum class Decision {
    Same,      ///< the project was last written by this version: nothing to ask
    SamePatchLine,   ///< a different patch of the running editor's line (2.850.0 project, 2.850.1 editor, or the reverse): nothing to ask; the next save stamps the running version
    Older,     ///< the project was last written by an older version than the running editor: offer to upgrade it (or keep its version)
    Newer,     ///< the project was last written by a newer version than the running editor: this editor may drop what it does not know
    Unknown,   ///< no usable stamp: a project made before versions were recorded
    DevBuild,  ///< the running editor is an unversioned development build: never ask
};

inline const char* DecisionName(Decision d) {
    switch (d) {
        case Decision::Same: return "Same";
        case Decision::SamePatchLine: return "SamePatchLine";
        case Decision::Older: return "Older";
        case Decision::Newer: return "Newer";
        case Decision::Unknown: return "Unknown";
        case Decision::DevBuild: return "DevBuild";
    }
    return "?";
}

/// What the running editor should do about a project stamped `projectVersion`. A development build (or a running
/// version that is not a version at all) never asks. Otherwise: no usable stamp is Unknown, equal is Same, another
/// patch of the same line is SamePatchLine, and the rest is Older or Newer from the PROJECT's point of view.
inline Decision Decide(std::string_view projectVersion, std::string_view runningVersion) {
    const Version run = ParseVersion(runningVersion);
    if (!run.valid) return Decision::DevBuild;
    const Version proj = ParseVersion(projectVersion);
    if (!proj.valid) return Decision::Unknown;
    const int c = CompareVersions(projectVersion, runningVersion);
    if (c == 0) return Decision::Same;
    if (SameLine(projectVersion, runningVersion)) return Decision::SamePatchLine;
    return c < 0 ? Decision::Older : Decision::Newer;
}

// ---- the project format -----------------------------------------------------------------------------------------------

/// The project format a `project_format` value says: a whole number from 1 to 1000000; 0 for anything else.
inline int ParseFormat(std::string_view text) {
    const std::string_view t = TrimSpace(text);
    if (t.empty() || t.size() > 7) return 0;
    int n = 0;
    for (char c : t) { if (c < '0' || c > '9') return 0; n = n * 10 + (c - '0'); }
    return n >= 1 && n <= 1000000 ? n : 0;
}

enum class FormatDecision {
    Same,     ///< the project is in this editor's format: open it as it is, no question, no backup
    Older,    ///< an older format: offer the upgrade (never without the person's yes), or keeping the editor that reads it
    Newer,    ///< a newer format than this editor reads (or an unreadable format line): refuse, nothing is changed
};
inline const char* FormatDecisionName(FormatDecision d) {
    switch (d) { case FormatDecision::Same: return "Same"; case FormatDecision::Older: return "Older"; case FormatDecision::Newer: return "Newer"; }
    return "?";
}
/// What an editor of format `runningFormat` does with a project of format `projectFormat` (0 = unreadable: Newer).
inline FormatDecision DecideFormat(int projectFormat, int runningFormat) {
    if (projectFormat <= 0 || projectFormat > runningFormat) return FormatDecision::Newer;
    return projectFormat == runningFormat ? FormatDecision::Same : FormatDecision::Older;
}

/// One row of the format table: which change raised the project format to `format`, from which release on.
struct FormatChange {
    int format = 0;               ///< the format this change made (2, 3, ...)
    std::string firstVersion;     ///< the first release that writes it ("2.910.0")
    std::string summary;          ///< what changes in a project's files, in one plain line (the upgrade question shows it)
};
/// The format table: every change that raised the project format, oldest first. A row is added in the change that raises
/// kProjectFormat, with the release that ships it (docs/editor/project_upgrade.md, "how to bump the format"; a test checks
/// the table and kProjectFormat agree). Empty: every release so far writes format 1.
inline const std::vector<FormatChange>& FormatChanges() {
    static const std::vector<FormatChange> table = {};
    return table;
}
/// The project format the editor of `version` writes, as far as this build knows (1 for every version before the first row
/// of FormatChanges, and for text that is not a version).
inline int FormatOfVersion(const std::string& version) {
    int f = 1;
    if (!ParseVersion(version).valid) return f;
    for (const FormatChange& row : FormatChanges()) if (CompareVersions(version, row.firstVersion) >= 0) f = row.format;
    return f;
}
/// What upgrading a project from format `from` to `to` changes, one plain line per format step ("format 1 to 2: ...").
/// A step this build has no row for still gets a line, so the question never hides a step.
inline std::vector<std::string> FormatChangeLines(int from, int to) {
    std::vector<std::string> out;
    for (int f = from + 1; f <= to; ++f) {
        std::string what = "no description is recorded for this step.";
        for (const FormatChange& row : FormatChanges()) if (row.format == f) what = row.summary;
        out.push_back("format " + std::to_string(f - 1) + " to " + std::to_string(f) + ": " + what);
    }
    return out;
}
/// Can the editor of `version` open a project of `format` without an upgrade? Only formats this build knows can be
/// answered: a newer format than kProjectFormat gives false (this launcher can't tell; the editor that wrote it can).
inline bool ReadsFormat(const std::string& version, int format) {
    return format >= 1 && format <= kProjectFormat && FormatOfVersion(version) == format;
}
/// The newest of `installedVersions` (other than `exclude`, the running editor) that opens a project of `format` without an
/// upgrade, normalized; "" when none does. The editor's "Keep using vX" starts it.
inline std::string NewestReadingFormat(const std::vector<std::string>& installedVersions, int format, std::string_view exclude = {}) {
    std::string best;
    for (const std::string& v : installedVersions) {
        if (!ReadsFormat(v, format) || (!exclude.empty() && CompareVersions(v, exclude) == 0)) continue;
        if (best.empty() || CompareVersions(v, best) > 0) best = NormalizeVersion(v);
    }
    return best;
}

// ---- the stamp in text -----------------------------------------------------------------------------------------------

namespace detail {
/// One line of a text: [begin, end) without its line ending, and `next`, the start of the following line.
struct LineSpan { std::size_t begin, end, next; };
inline LineSpan NextLine(const std::string& t, std::size_t pos) {
    std::size_t nl = t.find('\n', pos);
    LineSpan s{pos, nl == std::string::npos ? t.size() : nl, nl == std::string::npos ? t.size() : nl + 1};
    if (s.end > s.begin && t[s.end - 1] == '\r') --s.end;
    return s;
}
/// The key of a `key=value` line (spaces around the key trimmed, a UTF-8 BOM at the very start skipped), the value
/// (trimmed) through `value`. False for a line without '='.
inline bool SplitKeyValue(const std::string& t, LineSpan s, bool first, std::string* key, std::string* value) {
    std::size_t b = s.begin;
    if (first && s.end - b >= 3 && static_cast<unsigned char>(t[b]) == 0xEF && static_cast<unsigned char>(t[b + 1]) == 0xBB &&
        static_cast<unsigned char>(t[b + 2]) == 0xBF) b += 3;
    const std::size_t eq = t.find('=', b);
    if (eq == std::string::npos || eq >= s.end) return false;
    if (key) *key = std::string(TrimSpace(std::string_view(t).substr(b, eq - b)));
    if (value) *value = std::string(TrimSpace(std::string_view(t).substr(eq + 1, s.end - eq - 1)));
    return true;
}
}  // namespace detail

/// The raw value of the `key` line in `text` (the last one if there are several). False when there is none.
inline bool FindKeyInText(const std::string& text, const std::string& key, std::string* raw = nullptr) {
    bool found = false;
    std::string k, v;
    for (std::size_t pos = 0, n = 0; pos < text.size(); ++n) {
        const detail::LineSpan s = detail::NextLine(text, pos);
        if (detail::SplitKeyValue(text, s, n == 0, &k, &v) && k == key) { found = true; if (raw) *raw = v; }
        pos = s.next;
    }
    return found;
}
/// The raw value of the `engine_version` line in `text` (the last one if there are several). False when there is none.
inline bool FindStampInText(const std::string& text, std::string* raw = nullptr) { return FindKeyInText(text, StampKey(), raw); }

/// `text` with its `key` line set to `value` and every other byte as it was: other lines, their order, their line endings
/// (LF or CRLF), a BOM, a missing final newline. The line sits where the old one was; a text without one gets it appended
/// (a missing final newline is added first, in the file's own line-ending style); a second `key` line is dropped. With
/// `remove`, every `key` line goes and nothing is added.
inline std::string SetKeyInText(const std::string& text, const std::string& key, const std::string& value, bool remove = false) {
    const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string out;
    out.reserve(text.size() + 32);
    bool placed = false;
    std::string k;
    for (std::size_t pos = 0, n = 0; pos < text.size(); ++n) {
        const detail::LineSpan s = detail::NextLine(text, pos);
        const bool ours = detail::SplitKeyValue(text, s, n == 0, &k, nullptr) && k == key;
        const bool bom = n == 0 && s.end - s.begin >= 3 && static_cast<unsigned char>(text[s.begin]) == 0xEF &&
                         static_cast<unsigned char>(text[s.begin + 1]) == 0xBB && static_cast<unsigned char>(text[s.begin + 2]) == 0xBF;
        if (!ours) { out.append(text, s.begin, s.next - s.begin); }
        else if (remove) { if (bom) out.append("\xEF\xBB\xBF"); }
        else if (!placed) {
            placed = true;
            if (bom) out.append("\xEF\xBB\xBF");
            out += key + "=" + value;
            out.append(text, s.end, s.next - s.end);   // this line's own ending (or none at the end of the file)
        }
        pos = s.next;
    }
    if (!placed && !remove) {
        if (!out.empty() && out.back() != '\n') out += eol;
        out += key + "=" + value + eol;
    }
    return out;
}
/// SetKeyInText for the `engine_version` line. `version` is written as given: pass NormalizeVersion's result.
inline std::string SetStampInText(const std::string& text, const std::string& version) { return SetKeyInText(text, StampKey(), version); }
/// A new project's project.okayproj text: `generated` (the settings writer's text) stamped with `engineVersion` (normalized;
/// nothing when it does not parse) and marked as in this build's project format. The okay program's `okay new` and the app's
/// New project (Engine C interface) write it.
inline std::string ProjectFileTextForCreate(std::string generated, const std::string& engineVersion) {
    const std::string stamp = NormalizeVersion(engineVersion);
    if (!stamp.empty()) generated = SetStampInText(generated, stamp);
    return SetKeyInText(generated, FormatKey(), std::to_string(kProjectFormat));
}

/// The lines of `existing` that a writer does not know, to be appended to the text it is about to write so a newer
/// editor's keys (and a person's comments) survive a save by this one. `known(key)` says whether the writer owns a
/// key; lines without '=' (comments) are kept; blank lines and the version lines (IsVersionKey) are not (they are
/// handled apart). Returned with LF endings.
inline std::string KeepUnknownLines(const std::string& existing, const std::function<bool(const std::string& key)>& known) {
    std::string out, k;
    for (std::size_t pos = 0, n = 0; pos < existing.size(); ++n) {
        const detail::LineSpan s = detail::NextLine(existing, pos);
        pos = s.next;
        std::string line = existing.substr(s.begin, s.end - s.begin);
        if (n == 0 && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF && static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) line.erase(0, 3);
        if (TrimSpace(line).empty()) continue;
        const std::size_t eq = line.find('=');
        if (eq != std::string::npos) {
            k = std::string(TrimSpace(std::string_view(line).substr(0, eq)));
            if (IsVersionKey(k) || (known && known(k))) continue;
        }
        out += line + "\n";
    }
    return out;
}

/// The whole text of a project.okayproj a writer is about to save: the version lines, `generated` (what the writer knows
/// how to write), then every line of `existing` (the file as it is on disk now) the writer does not own. The stamp goes
/// first: `engine_version=<stamp>`; with an empty `stamp` (a development build, which has no version of its own) the
/// existing line is kept as it is and a file without one gets none. Then `project_format=`: the existing line when it
/// holds a format, else `format` (the writer's own: an editor only saves a project the gate let it open, which is a
/// project of its format; 0 adds none). Pass "" for `existing` when there is no file.
inline std::string ComposeProjectFile(const std::string& generated, const std::string& existing, const std::string& stamp,
                                      const std::function<bool(const std::string& key)>& known, int format = 0) {
    std::string out;
    std::string raw;
    if (!stamp.empty()) out = std::string(StampKey()) + "=" + stamp + "\n";
    else if (FindStampInText(existing, &raw) && !raw.empty()) out = std::string(StampKey()) + "=" + raw + "\n";
    const int kept = FindKeyInText(existing, FormatKey(), &raw) ? ParseFormat(raw) : 0;
    if (kept > 0 || format > 0) out += std::string(FormatKey()) + "=" + std::to_string(kept > 0 ? kept : format) + "\n";
    out += generated;
    const std::string carried = KeepUnknownLines(existing, known);
    if (!carried.empty()) {
        if (!out.empty() && out.back() != '\n') out += '\n';
        out += carried;
    }
    return out;
}

// ---- the stamp in a project -------------------------------------------------------------------------------------------

/// What <project>/project.okayproj says about the version.
struct Stamp {
    bool fileFound = false;    ///< project.okayproj exists
    bool hasKey = false;       ///< it has an engine_version line
    std::string raw;           ///< the line's value as written ("" when there is none)
    std::string version;       ///< the normalized version ("2.855.0"); "" when there is no line or it is not a version
    std::string error;         ///< the file exists but could not be read
    bool hasFormat = false;    ///< it has a project_format line
    bool formatUnreadable = false;   ///< it has a project_format line that is not a format number (format is then 0)
    /// The project format: the line's number; with no line, the format of the editor that last saved it (FormatOfVersion,
    /// 1 when no version is recorded, and 1 when there is no project.okayproj at all); 0 when the line is unreadable or the
    /// file exists but can't be read (DecideFormat refuses 0: nothing is opened that can't be judged).
    int format = 1;
};

inline std::string ProjectFile(const std::string& projectDir) { return okayproj::SettingsPath(projectDir); }

inline Stamp ReadProjectStamp(const std::string& projectDir) {
    Stamp st;
    const std::string path = ProjectFile(projectDir);
    std::error_code ec;
    if (!fs::exists(path, ec) || fs::is_directory(path, ec)) return st;
    std::string text;
    if (!okayproj::ReadText(path, text)) { st.error = "Couldn't read \"" + path + "\"."; st.format = 0; return st; }
    st.fileFound = true;
    st.hasKey = FindStampInText(text, &st.raw);
    st.version = NormalizeVersion(st.raw);
    std::string raw;
    st.hasFormat = FindKeyInText(text, FormatKey(), &raw);
    st.format = st.hasFormat ? ParseFormat(raw) : FormatOfVersion(st.version);
    st.formatUnreadable = st.hasFormat && st.format == 0;
    return st;
}
/// The project's format, as ReadProjectStamp works it out.
inline int ReadProjectFormat(const std::string& projectDir) { return ReadProjectStamp(projectDir).format; }

/// The project's stamped version, normalized; "" when there is none (a project made before versions were recorded),
/// when the file is missing or unreadable, or when the line is not a version.
inline std::string ReadProjectVersion(const std::string& projectDir) { return ReadProjectStamp(projectDir).version; }

/// Bring a remembered version up to date with the disk: re-read the stamp of the project in `projectDir` into `cached`
/// and say whether it changed. For a list that stays on screen while another program (the editor, which upgrades a
/// project) writes the stamp: the launcher's project cards. It always re-reads (the file is a few hundred bytes), so a
/// stamp rewritten to a same-length version within one clock tick is still noticed. A missing file gives "".
inline bool RefreshStamp(const std::string& projectDir, std::string& cached) {
    const std::string now = ReadProjectVersion(projectDir);
    if (now == cached) return false;
    cached = now;
    return true;
}

/// Set (or, with `remove`, take away) one `key` line of the project's project.okayproj and change nothing else
/// (SetKeyInText). A missing file is created holding just that line (nothing is made to remove a line). Written whole
/// or not at all; a file that would not change is not written.
inline bool WriteProjectKey(const std::string& projectDir, const std::string& key, const std::string& value, std::string* error = nullptr,
                            bool remove = false) {
    const std::string path = ProjectFile(projectDir);
    std::string old;
    std::error_code ec;
    const bool exists = fs::exists(path, ec);
    if (exists && !okayproj::ReadText(path, old)) { if (error) *error = "Couldn't read \"" + path + "\"."; return false; }
    if (!exists && remove) return true;
    const std::string text = SetKeyInText(old, key, value, remove);
    if (exists && text == old) return true;
    return okayproj::WriteTextAtomic(path, text, error);
}
/// Set the project's `engine_version` and change nothing else in project.okayproj (see SetStampInText). A missing file
/// is created holding just that line. Written whole or not at all (the existing atomic writer); a file that already
/// says `version` is not written at all (so a read-only project that is already stamped is fine); a read-only file
/// that has to change is refused with the reason. `version` must be a version ("v2.855" is stored as "2.855.0").
inline bool WriteProjectVersion(const std::string& projectDir, const std::string& version, std::string* error = nullptr) {
    const std::string norm = NormalizeVersion(version);
    if (norm.empty()) { if (error) *error = "\"" + version + "\" is not a version number."; return false; }
    return WriteProjectKey(projectDir, StampKey(), norm, error);
}
/// Set the project's `project_format` line to `format` (1 or more) and change nothing else.
inline bool WriteProjectFormat(const std::string& projectDir, int format, std::string* error = nullptr) {
    if (format < 1) { if (error) *error = "\"" + std::to_string(format) + "\" is not a project format."; return false; }
    return WriteProjectKey(projectDir, FormatKey(), std::to_string(format), error);
}

// ---- where the launcher keeps other versions ---------------------------------------------------------------------------
//
// A release is laid out as   <launcher dir>/OkaySpace.exe (the launcher)  and  <launcher dir>/Tools/OkayEngine.exe (the
// editor, with its own SDL2.dll). The launcher keeps the editors of earlier versions as full copies of Tools:
//   <launcher dir>/Versions/<version>/Tools/OkayEngine.exe        <version> = NormalizeVersion, e.g. "2.850.0"
// An editor started from one of those copies finds the launcher folder three levels up.

/// The launcher's folder, from the folder the running editor's exe is in: <L>/Tools -> <L>; a kept copy,
/// <L>/Versions/<v>/Tools, -> <L>; an editor with no Tools folder around it is taken to sit beside the launcher.
inline fs::path LauncherDirOf(const fs::path& editorExeDir) {
    fs::path p = editorExeDir;
    while (!p.empty() && (p.filename().empty() || p.filename() == ".")) p = p.parent_path();   // a trailing separator
    if (p.filename() == ToolsDirName()) p = p.parent_path();
    if (p.parent_path().filename() == VersionsDirName()) p = p.parent_path().parent_path();
    return p;
}
/// <launcher dir>/Versions
inline fs::path VersionsDir(const fs::path& launcherDir) { return launcherDir / VersionsDirName(); }
/// <launcher dir>/Versions/<version>/Tools/<editor>; empty when `version` is not a version.
inline fs::path InstalledEditorPath(const fs::path& launcherDir, const std::string& version) {
    const std::string v = NormalizeVersion(version);
    if (v.empty()) return {};
    return VersionsDir(launcherDir) / v / ToolsDirName() / EditorExeName();
}
/// True when that editor is there as a file.
inline bool IsInstalled(const fs::path& launcherDir, const std::string& version) {
    const fs::path p = InstalledEditorPath(launcherDir, version);
    std::error_code ec;
    return !p.empty() && fs::is_regular_file(okaylongpath::SysPath(p), ec);
}
/// True when a change to the version folder `dir` is still open: OkayInstaller's journal is there (an install that a crash or
/// a power cut cut off, not yet recovered), or a damaged journal was set aside and the full check of the folder has not
/// finished (installer/core Transaction.hpp: .okayinstall/txn/plan.json, txn/state.json, full-check-owed; the launcher's
/// launcher_versions test checks these names against the core's). Such a folder may hold a half-installed version, so no list
/// shows it (stage 7, follow-up 14). Three file checks, no read: cheap enough for every list.
inline bool HasOpenChange(const fs::path& dir) {
    std::error_code ec;
    const fs::path meta = dir / ".okayinstall";
    return fs::exists(okaylongpath::SysPath(meta / "txn" / "plan.json"), ec) || fs::exists(okaylongpath::SysPath(meta / "txn" / "state.json"), ec) ||
           fs::exists(okaylongpath::SysPath(meta / "full-check-owed"), ec);
}
/// The versions that have an editor under <launcher dir>/Versions, newest first (a folder whose name is not a version,
/// that has no editor in it, or whose install is not finished (HasOpenChange), is not listed).
inline std::vector<std::string> InstalledVersions(const fs::path& launcherDir) {
    std::vector<std::string> out;
    std::error_code ec;
    std::vector<okaylongpath::DirEntry> entries;   // listed safely past MAX_PATH (LongPathForm.hpp)
    okaylongpath::ListDir(VersionsDir(launcherDir), entries, ec);
    for (const okaylongpath::DirEntry& d : entries) {
        if (!d.directory) continue;
        const std::string name = d.path.filename().string();
        const std::string v = NormalizeVersion(name);
        if (v.empty() || v != name || !IsInstalled(launcherDir, v) || HasOpenChange(d.path)) continue;
        out.push_back(v);
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return CompareVersions(a, b) > 0; });
    return out;
}
/// The command line (after the program) that opens `scene` and says the version was chosen on purpose:
/// `--open "<scene>" --keep-version`. The launcher adds `--launcher <pid>` itself.
inline std::vector<std::string> KeepVersionArgs(const std::string& scene) { return {"--open", scene, KeepVersionFlag()}; }

}  // namespace okayver
