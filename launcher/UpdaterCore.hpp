// The launcher updater's per-file rules, kept free of SDL / ImGui so they can be tested with a fake server and temp folders
// (tests/test_launcher_versions.cpp). The rules:
//   * a file is only downloaded when versions.json lists a SHA-256 for it; no checksum means REFUSE (never "skip the check");
//   * every file is downloaded to <dest>.new and verified (size, then SHA-256) before anything is replaced;
//   * the live file is swapped only after every file was staged and verified, and a failed swap puts the old file back;
//   * the swap of several files is all or nothing: when one fails the ones already swapped are put back from their backups (CommitAll);
//   * every failure comes back as a plain-words reason the launcher shows; nothing here swallows an error.
#pragma once
#include "VersionsManager.hpp"
#include "AppRestart.hpp"
#include "TestBuild.hpp"   // DisplayVersion: "v2.903.8.115 (test build)"
#include "LongPathForm.hpp"   // SysPath: install folders over 260 characters on Windows (stage 8)
#include "ChangedFiles.hpp"   // shared/: okaychanged::Decide, the one "did the programs change?" rule (launcher, editor, OkayInstaller)

#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace okayupdater {
namespace fs = std::filesystem;

struct Outcome {
    bool ok = false;
    std::string reason;                  ///< "" when ok, else plain words naming the file and why
};

/// Fetch `url` into `dest`; on failure put the reason ("404 not found", "connection refused"...) in `error`.
using FetchFn = std::function<bool(const std::string& url, const fs::path& dest, std::string& error)>;

inline const char* kRepublishHint =
    "Nothing was installed and your current version is unchanged. This release has no usable checksums, so it can't be checked: "
    "tell the publisher to publish it again (scripts/publish-supabase.sh), or download the full installer.";

/// Why the index cannot be used for updating `version` ("" = it can). Called before any download.
inline std::string IndexProblem(const okayversions::Index& index, const okayversions::Entry* entry, const std::string& version) {
    if (index.signatureRefused) return index.error;   // already says "Update refused: ..." and what to do
    if (!index.ok)
        return "The checksum list (versions.json) could not be loaded" +
               (index.error.empty() ? std::string(".") : " (" + index.error + ").") +
               " Updates are never installed without checksums, so nothing was installed and your current version is unchanged. "
               "Check your connection and try again.";
    if (index.fallback)
        return "The release server has no checksum list (versions.json) for v" + version + ". " + kRepublishHint;
    if (!entry)
        return "The checksum list (versions.json) does not list v" + version + ", so its files cannot be checked. " + kRepublishHint;
    return {};
}

/// Why `check` is not good enough to install `name` ("" = fine): the index must list a 64-hex SHA-256 for it.
inline std::string RequireChecksum(const std::string& name, const okayversions::FileInfo* check) {
    if (!check) return name + ": versions.json does not list this file. " + kRepublishHint;
    if (check->sha256.size() != 64) return name + ": versions.json has no valid SHA-256 for this file. " + kRepublishHint;
    return {};
}

/// Download `name` to `dest`.new and check it against `check`. On any failure the staged file is removed and `dest` is untouched.
inline Outcome Stage(const std::string& name, const std::string& url, const fs::path& dest,
                     const okayversions::FileInfo* check, const FetchFn& fetch) {
    Outcome o;
    fs::path tmp = dest; tmp += ".new";
    std::error_code ec;
    if (const std::string why = RequireChecksum(name, check); !why.empty()) { o.reason = why; return o; }
    fs::remove(okaylongpath::SysPath(tmp), ec);
    std::string err;
    if (!fetch(url, okaylongpath::SysPath(tmp), err)) {   // the fetch writes it: the long form on Windows (LongPathForm.hpp)
        fs::remove(okaylongpath::SysPath(tmp), ec);
        o.reason = "Could not download " + name + (err.empty() ? std::string() : " (" + err + ")") +
                   ". Nothing was installed and your current version is unchanged.";
        return o;
    }
    const std::string why = okayversions::VerifyFile(tmp, check->size, check->sha256);
    if (!why.empty()) {
        fs::remove(okaylongpath::SysPath(tmp), ec);
        o.reason = "The downloaded " + name + " is not the published file (" + why +
                   "). Nothing was installed and your current version is unchanged.";
        return o;
    }
    o.ok = true;
    return o;
}

/// Swap the staged `dest`.new in. The old file moves to `dest`.old first and is put back if the swap fails.
inline Outcome Commit(const std::string& name, const fs::path& dest, std::uint64_t minBytes, bool keepBackup) {
    Outcome o;
    fs::path tmp = dest; tmp += ".new";
    fs::path old = dest; old += ".old";
    const okay::restart::SwapResult sw = okay::restart::SwapFile(dest, tmp, old, minBytes, keepBackup);
    std::error_code ec;
    if (!sw.ok) {
        fs::remove(okaylongpath::SysPath(tmp), ec);
        o.reason = "Could not replace " + name + ": " + sw.error + ". The previous file was kept.";
        return o;
    }
    o.ok = true;
    return o;
}

inline void Discard(const fs::path& dest);

/// Like Stage, for a file that may be downloadable from several addresses (the version list's plan): each address is tried in order, and each
/// download is checked. `check` must carry the size and SHA-256 from the index.
inline Outcome StageFromUrls(const std::string& name, const std::vector<std::string>& urls, const fs::path& dest,
                             const okayversions::FileInfo* check, const FetchFn& fetch) {
    Outcome last;
    last.reason = "There is nowhere to download " + name + " from. Nothing was installed and your current version is unchanged.";
    for (const std::string& u : urls) {
        last = Stage(name, u, dest, check, fetch);
        if (last.ok) return last;
        if (const std::string why = RequireChecksum(name, check); !why.empty()) return last;   // no address can fix a missing checksum
    }
    return last;
}

// ---- the tool programs (owner, 2026-11-28: "Browser is not installed") ----------------------------------------------------------
// OkaySpaceBrowser.exe, OkaySpaceScriptEditor.exe, OkaySpaceVisualScript.exe, OkayConsole.exe and okay.exe (okayversions::kToolAssets) ship in Tools/
// beside the editor.
// An update installs each one the version list has with a valid SHA-256, by the same Stage / CommitAll rules as the player. A list from
// before they were published (or a tool without a usable checksum) is no error: that tool is simply not installed. A repair (same version)
// downloads only the tools that are missing.

struct ToolDownload {
    std::string name;                    ///< the name in versions.json and on the server ("OkaySpaceBrowser.exe")
    fs::path dest;                       ///< where it goes: where it is now (Tools/ first, then beside the launcher), else <launcherDir>/Tools
    const okayversions::FileInfo* check = nullptr;   ///< the entry's size and SHA-256 (points into `entry`)
};

/// The tool programs to download for `entry` into the install at `launcherDir`. `repair`: only the ones that are not there.
inline std::vector<ToolDownload> PlanTools(const okayversions::Entry* entry, const fs::path& launcherDir, bool repair) {
    std::vector<ToolDownload> out;
    if (!entry) return out;
    std::error_code ec;
    for (okayversions::Asset a : okayversions::kToolAssets) {
        const std::string name = okayversions::IndexName(a);
        const auto it = entry->files.find(name);
        if (it == entry->files.end() || !RequireChecksum(name, &it->second).empty()) continue;   // not published with this version
        fs::path found;
        for (const fs::path& d : {launcherDir / okayver::ToolsDirName(), launcherDir})
            if (fs::is_regular_file(okaylongpath::SysPath(d / name), ec)) { found = d / name; break; }
        if (repair && !found.empty()) continue;
        out.push_back({name, found.empty() ? launcherDir / okayver::ToolsDirName() / name : found, &it->second});
    }
    return out;
}

/// The plain name of a tool program for messages ("OkayConsole.exe" -> "OkayConsole", "OkaySpaceBrowser.exe" -> "the Browser").
inline std::string ToolLabel(const std::string& name) {
    if (name == okayversions::IndexName(okayversions::Asset::Browser)) return "the Browser";
    if (name == okayversions::IndexName(okayversions::Asset::ScriptEditor)) return "the Script Editor";
    if (name == okayversions::IndexName(okayversions::Asset::VisualScript)) return "Visual Script";
    if (name == okayversions::IndexName(okayversions::Asset::Console)) return "OkayConsole";
    if (name == okayversions::IndexName(okayversions::Asset::CommandLine)) return "the okay command line";
    return name;
}

/// The tool programs (kToolAssets) that are not in the install at `launcherDir`: neither in Tools/ nor beside the launcher.
inline std::vector<std::string> MissingTools(const fs::path& launcherDir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (okayversions::Asset a : okayversions::kToolAssets) {
        const std::string name = okayversions::IndexName(a);
        if (!fs::is_regular_file(launcherDir / okayver::ToolsDirName() / name, ec) && !fs::is_regular_file(launcherDir / name, ec)) out.push_back(name);
    }
    return out;
}

/// The missing tool programs that `entry` (the installed version's entry in its list) does not publish with a usable checksum: a repair
/// cannot get them, only a newer version can (a version made before OkayConsole shipped, for example). No entry: every missing tool.
inline std::vector<std::string> ToolsNotInVersion(const okayversions::Entry* entry, const fs::path& launcherDir) {
    std::vector<std::string> out;
    for (const std::string& name : MissingTools(launcherDir)) {
        const okayversions::FileInfo* f = nullptr;
        if (entry) { const auto it = entry->files.find(name); if (it != entry->files.end()) f = &it->second; }
        if (!RequireChecksum(name, f).empty()) out.push_back(name);
    }
    return out;
}

/// "OkayConsole", "the Browser and OkayConsole", "the Browser, Visual Script and OkayConsole".
inline std::string ToolList(const std::vector<std::string>& names) {
    std::string s;
    for (std::size_t i = 0; i < names.size(); ++i) s += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + ToolLabel(names[i]);
    return s;
}

/// The Versions page's note for tool programs missing from this install ("" when none is), with what fixes it.
inline std::string MissingToolsSentence(const std::string& installed, const std::vector<std::string>& missing) {
    if (missing.empty()) return {};
    const char* it = missing.size() == 1 ? "it" : "them";
    return "Not in this install: " + ToolList(missing) + ". Repair downloads " + it + " if " + okay::testbuild::DisplayVersion(installed) +
           " includes " + it + "; a version made before " + it + " doesn't, so then update to a newer test build.";
}

/// What a repair says about the missing tools this version does not have ("" when none): only a newer version brings them.
inline std::string NotInVersionSentence(const std::string& installed, const std::vector<std::string>& notIn) {
    if (notIn.empty()) return {};
    return okay::testbuild::DisplayVersion(installed) + " doesn't include " + ToolList(notIn) + ": update to a newer test build to get " +
           (notIn.size() == 1 ? "it" : "them") + ".";
}

/// One file of a multi-file update.
struct CommitItem {
    std::string name;
    fs::path dest;
    bool keepBackup = false;   ///< keep dest.old after a successful commit (the running program, until the new one is confirmed)
};

/// Swap every staged file in, in the order given (put the riskiest first: the running program). If one fails, the ones already swapped are
/// put back from their backups and every staged file is removed, so the install is exactly as it was. The reason says what failed and
/// whether anything could not be put back. Backups of files that are not kept are deleted only after ALL of them were swapped.
inline Outcome CommitAll(const std::vector<CommitItem>& items, std::uint64_t minBytes) {
    Outcome o;
    std::error_code ec;
    std::vector<const CommitItem*> done;
    for (const CommitItem& it : items) {
        const okay::restart::SwapResult sw = okay::restart::SwapFile(
            it.dest, fs::path(it.dest) += ".new", fs::path(it.dest) += ".old", minBytes, /*keepBackup=*/true);
        if (sw.ok) { done.push_back(&it); continue; }
        std::string restoreNote;
        for (auto r = done.rbegin(); r != done.rend(); ++r) {
            fs::path old = (*r)->dest; old += ".old";
            std::error_code e2;
            if (fs::exists(okaylongpath::SysPath(old), e2)) {
                fs::rename(okaylongpath::SysPath(old), okaylongpath::SysPath((*r)->dest), e2);   // (replaces the new file: a rename over an existing file is atomic on every OS we ship)
                if (e2) restoreNote += " " + (*r)->name + " could not be put back (" + e2.message() + "); the previous one is " + old.filename().string() + ".";
            } else {
                fs::remove(okaylongpath::SysPath((*r)->dest), e2);
            }
        }
        for (const CommitItem& any : items) Discard(any.dest);
        o.reason = "Could not replace " + it.name + ": " + sw.error + "." +
                   (done.empty() ? std::string(" Nothing was changed.") : restoreNote.empty() ? std::string(" The files already replaced were put back; nothing was changed.") : restoreNote);
        return o;
    }
    for (const CommitItem* d : done) {
        if (d->keepBackup) continue;
        fs::path old = d->dest; old += ".old";
        fs::remove(okaylongpath::SysPath(old), ec);
    }
    o.ok = true;
    return o;
}

/// Remove a staged file that will not be committed.
inline void Discard(const fs::path& dest) {
    fs::path tmp = dest; tmp += ".new";
    std::error_code ec;
    fs::remove(okaylongpath::SysPath(tmp), ec);
}

// ---- which version a program really is -------------------------------------------------------------------------------------
// The launcher, the editor and the player must be one version after an update (owner, 2026-11-25: "the launcher is on 115 but the editor is
// on 114"). VERSION.txt only says what the last update wrote, so the programs themselves are asked: every Windows program we build carries a
// version resource (cmake/okay_version.rc.in) whose "ProductVersion" string is the full version, a test build's four numbers included.
// Written from the documented layout of a version resource's String block: WORD wLength, WORD wValueLength, WORD wType (1 = text), the key
// in UTF-16LE ending in a 0, padding to the next 4-byte boundary, then the value in UTF-16LE ending in a 0. No Windows API, so it is the same
// code (and the same tests) on every platform. A program without one (a Linux build) reads as "" = not known, never as wrong.

/// The ProductVersion in `bytes` (normalized, "" when there is none). `base` is the file offset of bytes[0] (a multiple of 4): the padding
/// after the key is counted from the file, as Windows lays it out. The LAST well-formed one wins.
inline std::string ProgramVersionInBytes(std::string_view bytes, std::uint64_t base = 0) {
    static const char kKey[] = "ProductVersion";
    std::string needle;
    for (const char* k = kKey; *k; ++k) { needle += *k; needle += '\0'; }
    needle += std::string(2, '\0');                                   // the key's terminating 0 (UTF-16)
    std::string found;
    for (std::size_t at = bytes.find(needle); at != std::string_view::npos; at = bytes.find(needle, at + 2)) {
        if (at < 6 || ((base + at) % 2) != 0) continue;
        const auto word = [&](std::size_t i) { return (unsigned)(unsigned char)bytes[i] | ((unsigned)(unsigned char)bytes[i + 1] << 8); };
        const std::size_t start = at - 6;                             // the String block: wLength, wValueLength, wType, then the key
        const unsigned wLength = word(start), wValueLength = word(start + 2), wType = word(start + 4);
        // (wValueLength is counted in characters by rc.exe and in bytes by some other resource compilers: only "some value" is required of it)
        if (wType != 1 || wValueLength == 0 || wLength < 6 + needle.size() + 4) continue;
        std::size_t v = at + needle.size();
        while ((v - start) % 4 != 0) ++v;                              // padding to a 32-bit boundary from the block's start
        std::string text;
        bool good = false;                                             // true once the value's terminating 0 is seen
        for (std::size_t i = 0; i < 64 && v + 1 < bytes.size(); ++i, v += 2) {
            const unsigned c = word(v);
            if (c == 0) { good = true; break; }
            if (c > 0x7E || !(std::isdigit((int)c) || c == '.')) break;
            text += (char)c;
        }
        const std::string n = okayver::NormalizeVersion(text);
        if (good && !n.empty() && n == text) found = n;
    }
    return found;
}

/// The ProductVersion of the program at `exe` ("" = no file, no version resource). Reads the file in 4 MiB pieces (overlapping, so a block
/// across two pieces is still seen).
inline std::string ProgramVersion(const fs::path& exe) {
    std::ifstream in(okaylongpath::SysPath(exe), std::ios::binary);
    if (!in) return {};
    constexpr std::size_t kPiece = 4u << 20, kOverlap = 512;          // kPiece - kOverlap is a multiple of 4: offsets stay aligned
    std::string buf(kPiece, '\0'), found;
    std::uint64_t base = 0;
    std::size_t have = 0;
    for (;;) {
        in.read(&buf[have], (std::streamsize)(kPiece - have));
        const std::size_t got = have + (std::size_t)in.gcount();
        if (got == 0) break;
        const std::string v = ProgramVersionInBytes(std::string_view(buf.data(), got), base);
        if (!v.empty()) found = v;
        if (!in || got < kPiece) break;
        std::memmove(&buf[0], &buf[kPiece - kOverlap], kOverlap);   // keep the tail: a block may straddle the two pieces
        base += kPiece - kOverlap;
        have = kOverlap;
    }
    return found;
}

/// The programs whose real version is not `installed` (what the launcher says is installed), in the order given: {name, its version}.
/// A program whose version is not known ("") is never in the list.
inline std::vector<std::pair<std::string, std::string>> MismatchedPrograms(const std::string& installed,
                                                                          const std::vector<std::pair<std::string, std::string>>& programs) {
    std::vector<std::pair<std::string, std::string>> out;
    const std::string want = okayver::NormalizeVersion(installed);
    if (want.empty()) return out;
    for (const auto& p : programs)
        if (!p.second.empty() && okayver::NormalizeVersion(p.second) != want) out.push_back(p);
    return out;
}

/// One plain sentence for a launcher whose editor or player is another version ("" when nothing differs), with what fixes it.
inline std::string MismatchSentence(const std::string& installed, const std::vector<std::pair<std::string, std::string>>& mismatched) {
    if (mismatched.empty()) return {};
    std::string what;
    for (std::size_t i = 0; i < mismatched.size(); ++i) {
        const std::string& n = mismatched[i].first;
        const std::string who = n == "OkayEngine.exe" ? "the editor" : n == "OkaySpacePlayer.exe" ? "the player" : n;
        what += (i == 0 ? "" : i + 1 == mismatched.size() ? " and " : ", ") + who + " is still " + okay::testbuild::DisplayVersion(mismatched[i].second);
    }
    return "This launcher is " + okay::testbuild::DisplayVersion(installed) + ", but " + what +
           ": the last update didn't replace it. Close the editor and use Repair (Versions page) to download " +
           okay::testbuild::DisplayVersion(installed) + " again; your projects are not touched.";
}

// ---- whether to install what the check found (owner, 2026-11-26) -------------------------------------------------------------------
// Two things can hold back a version that is newer by number: the person skipped it ("Skip this version", launcher.cfg skipped_version), or the
// running program is a test build that already has everything in that release (their places on main, okay::testbuild::ContentAhead). The
// checksum, signature, stage and swap rules above are not touched: this only decides whether the install starts at all.

struct OfferInputs {
    std::string local;                       ///< the running version
    std::string target;                      ///< what the update check found ("" = nothing)
    std::uint64_t localMainCount = 0;        ///< the running build's place on main (OKAY_MAIN_COUNT; 0 = not known)
    std::uint64_t targetMainCount = 0;       ///< the target's place on main (versions.json "mainCount"; 0 = not known)
    std::string skipped;                     ///< launcher.cfg skipped_version ("" = none)
    std::string confirmed;                   ///< the version the person pressed Install now on for this check ("" = none: automatic or "Check for updates")
    bool goBack = false;                     ///< the deliberate way back from a test build (Settings): never held back
};
struct Offer {
    enum Kind {
        Nothing,       ///< not newer: up to date
        Install,       ///< install it now
        Ask,           ///< show it with Install now, never install it by itself (a release over a test build whose order is not known)
        Skipped,       ///< the person skipped it: not shown or installed by itself; "Check for updates" shows it again, marked skipped
        AlreadyHave,   ///< a release a running test build already has everything of: no offer, `note` says so
    } kind = Nothing;
    std::string note;                        ///< one plain sentence for Ask, Skipped and AlreadyHave
};

inline Offer DecideOffer(const OfferInputs& in) {
    Offer o;
    const std::string local = okayver::NormalizeVersion(in.local), target = okayver::NormalizeVersion(in.target);
    if (target.empty()) return o;
    if (in.goBack) { o.kind = Offer::Install; return o; }
    if (!local.empty() && okayver::CompareVersions(local, target) >= 0) return o;
    const std::string v = okayver::DisplayVersion(target);
    bool unknownOrder = false;
    if (okay::testbuild::IsTestVersion(local) && okay::testbuild::IsReleaseShaped(target)) {   // a release offered to a test build: by content
        switch (okay::testbuild::ContentAhead(in.targetMainCount, in.localMainCount)) {
            case okay::testbuild::Ahead::No:
                o.kind = Offer::AlreadyHave;
                o.note = "You already have everything in " + v + " (your test build is newer).";
                return o;
            case okay::testbuild::Ahead::Unknown: unknownOrder = true; break;
            case okay::testbuild::Ahead::Yes: break;
        }
    }
    const bool confirmed = !in.confirmed.empty() && okayver::NormalizeVersion(in.confirmed) == target;
    if (!in.skipped.empty() && okayver::NormalizeVersion(in.skipped) == target && !confirmed) {
        o.kind = Offer::Skipped;
        o.note = v + " is available (skipped)";
        return o;
    }
    if (unknownOrder && !confirmed) {
        o.kind = Offer::Ask;
        o.note = "You're on a test build, and it isn't known whether it already has everything in " + v + ", so it is not installed by itself.";
        return o;
    }
    o.kind = Offer::Install;
    return o;
}

// ---- only update when the programs changed (owner, 2026-12-05) ----------------------------------------------------------------
// A newer version number alone is not a reason to download: the published SHA-256 of each program is compared with the installed file
// (okaychanged::Decide, shared/ChangedFiles.hpp, the same rule OkayInstaller's Update uses). Nothing differs: no prompt and no download, and
// the installed version label moves forward quietly. Some differ: only those are downloaded. A list that is missing or has no usable
// checksum for a program is Unknown: the update goes on exactly as before (it is then refused by IndexProblem / RequireChecksum as always).

/// The program files of `entry` the updater replaces, for okaychanged::Decide: the editor, the player and the launcher always (one without a
/// usable checksum makes the decision Unknown), and each tool program the entry lists with a usable checksum (PlanTools' rule).
inline std::vector<okaychanged::Published> PublishedPrograms(const okayversions::Entry* entry) {
    std::vector<okaychanged::Published> out;
    if (!entry) return out;
    for (const char* name : {"OkayEngine.exe", "OkaySpacePlayer.exe", "OkaySpace.exe"}) {
        okaychanged::Published p;
        p.name = name;
        if (const auto it = entry->files.find(name); it != entry->files.end()) { p.size = it->second.size; p.sha256 = it->second.sha256; }
        out.push_back(p);
    }
    for (okayversions::Asset a : okayversions::kToolAssets) {
        const std::string name = okayversions::IndexName(a);
        const auto it = entry->files.find(name);
        if (it == entry->files.end() || !RequireChecksum(name, &it->second).empty()) continue;
        out.push_back({name, it->second.size, it->second.sha256});
    }
    return out;
}

/// The installed file at `path` against a published one, by okayversions::VerifyFile (size, then SHA-256). "" path = not installed.
inline okaychanged::InstalledFile ProgramFileState(const fs::path& path, const okaychanged::Published& p) {
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(okaylongpath::SysPath(path), ec)) return okaychanged::InstalledFile::Missing;
    return okayversions::VerifyFile(path, p.size, p.sha256).empty() ? okaychanged::InstalledFile::Same : okaychanged::InstalledFile::Changed;
}

/// Whether `version` (its `entry` in `index`) changes any installed program. `locate` gives the installed path of a published name ("" = not
/// installed). Unknown when the index is not a usable checksum list for that version.
inline okaychanged::Decision ChangedPrograms(const okayversions::Index& index, const okayversions::Entry* entry,
                                             const std::function<fs::path(const std::string& name)>& locate) {
    const bool usable = index.ok && !index.fallback && !index.signatureRefused && entry;
    return okaychanged::Decide(PublishedPrograms(usable ? entry : nullptr), usable, [&](const okaychanged::Published& p) {
        return ProgramFileState(locate ? locate(p.name) : fs::path(), p);
    });
}

// A program a release left unchanged keeps its old label inside the file (ProgramVersion), so after an update that did not download it, or a
// quiet label move, it looks like "another version" (MismatchedPrograms) and the Versions page would ask for a Repair for ever. When the
// update check finds such a program byte for byte the published file of the installed version, the launcher writes it to kSameProgramsFile
// (beside the launcher; one line each: version, name, size, SHA-256, separated by tabs). DropRecordedSame reads it back without the release
// list, and still checks the installed file, so a program changed or damaged since is reported again. A damaged record hides nothing.
inline constexpr const char* kSameProgramsFile = "okay_same_programs.txt";
struct SameProgram {
    std::string version;       ///< the installed version this was checked for
    std::string name;          ///< "OkayEngine.exe"
    std::uint64_t size = 0;
    std::string sha256;        ///< the published SHA-256 the installed file matched
};
inline std::string FormatSamePrograms(const std::vector<SameProgram>& records) {
    std::string out;
    for (const SameProgram& r : records) out += r.version + "\t" + r.name + "\t" + std::to_string(r.size) + "\t" + r.sha256 + "\n";
    return out;
}
inline std::vector<SameProgram> ParseSamePrograms(const std::string& text) {
    std::vector<SameProgram> out;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> f;
        for (std::size_t s = 0;;) {
            const std::size_t tab = line.find('\t', s);
            f.push_back(line.substr(s, tab == std::string::npos ? std::string::npos : tab - s));
            if (tab == std::string::npos) break;
            s = tab + 1;
        }
        if (f.size() != 4 || okayver::NormalizeVersion(f[0]).empty() || f[1].empty() || !okaychanged::UsableChecksum(f[3]) || f[2].empty() ||
            f[2].size() > 19 || f[2].find_first_not_of("0123456789") != std::string::npos)
            continue;
        out.push_back({f[0], f[1], std::stoull(f[2]), f[3]});
    }
    return out;
}
/// Take out of `progs` ({name, its own label}) each program `records` lists for the `installed` version whose file `look` still finds the same.
inline void DropRecordedSame(std::vector<std::pair<std::string, std::string>>& progs, const std::vector<SameProgram>& records,
                             const std::string& installed, const std::function<okaychanged::InstalledFile(const okaychanged::Published&)>& look) {
    const std::string want = okayver::NormalizeVersion(installed);
    if (progs.empty() || want.empty() || !look) return;
    std::vector<std::pair<std::string, std::string>> keep;
    for (const auto& p : progs) {
        bool same = false;
        for (const SameProgram& r : records)
            if (!same && r.name == p.first && okayver::NormalizeVersion(r.version) == want)
                same = look({r.name, r.size, r.sha256}) == okaychanged::InstalledFile::Same;
        if (!same) keep.push_back(p);
    }
    progs.swap(keep);
}

}  // namespace okayupdater
