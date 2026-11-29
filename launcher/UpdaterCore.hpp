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
#include "UpdateReport.hpp"   // PlanItems: the update's files for the "what changes" and progress views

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
    fs::remove(tmp, ec);
    std::string err;
    if (!fetch(url, tmp, err)) {
        fs::remove(tmp, ec);
        o.reason = "Could not download " + name + (err.empty() ? std::string() : " (" + err + ")") +
                   ". Nothing was installed and your current version is unchanged.";
        return o;
    }
    const std::string why = okayversions::VerifyFile(tmp, check->size, check->sha256);
    if (!why.empty()) {
        fs::remove(tmp, ec);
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
        fs::remove(tmp, ec);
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

// ---- one listed file, by name (the editor's player fetch, its own update, and the export runtimes) ------------------------------------
// Any file a version's entry in versions.json names, not only the launcher's release assets: the Linux game server (okay-server-linux-x64)
// is listed there by scripts/publish-supabase.sh so the editor's server export can check it (editor/BuildGame.cpp, 2026-11-29: it used to
// check the size only).

/// A file the version list names, with its published size, SHA-256 and download addresses. `reason` is "" when it can be downloaded and checked.
struct ListedFile {
    std::string version;                 ///< the version whose copy it is
    okayversions::FileInfo check;
    std::vector<std::string> urls;
    std::string reason;
};

/// Find `asset` for `version`: that version when the list has it, else the newest release. `orNewest`: when that version's entry does not
/// list the file with a SHA-256, use the newest release's copy instead (the export runtimes; the editor's own files never do this).
inline ListedFile FindListedFile(const okayversions::Index& index, const std::string& version, const std::string& bucketBase,
                                 const std::string& asset, bool orNewest) {
    ListedFile out;
    std::string v = okayver::NormalizeVersion(version);
    if (v.empty() || !index.Find(v)) v = index.ok ? index.latest : std::string();
    const okayversions::Entry* entry = index.ok && !v.empty() ? index.Find(v) : nullptr;
    if (const std::string why = IndexProblem(index, entry, v.empty() ? version : v); !why.empty()) { out.reason = why; return out; }
    auto listed = [&](const okayversions::Entry* e) -> const okayversions::FileInfo* {
        const auto it = e->files.find(asset);
        return it == e->files.end() ? nullptr : &it->second;
    };
    const okayversions::FileInfo* info = listed(entry);
    if (!RequireChecksum(asset, info).empty() && orNewest && v != index.latest) {
        if (const okayversions::Entry* newest = index.Find(index.latest)) {
            const okayversions::FileInfo* ni = listed(newest);
            if (RequireChecksum(asset, ni).empty()) { entry = newest; info = ni; v = index.latest; }
        }
    }
    if (const std::string why = RequireChecksum(asset, info); !why.empty()) { out.reason = why; return out; }
    if (!okayversions::IsSafeFileName(asset)) { out.reason = asset + " is not a file name that may be downloaded."; return out; }
    out.version = v;
    out.check = *info;
    std::string base = bucketBase;
    if (!base.empty() && base.back() != '/') base += '/';
    const std::string url = base.empty() ? std::string() : base + okayversions::ExpandTemplate(index.bucketPath, v, asset);
    if (entry->inBucket && okayversions::IsAcceptableUrl(url)) out.urls.push_back(url);
    if (out.urls.empty())
        out.reason = "v" + v + " is not on the OkaySpace download server, so " + asset + " can't be downloaded.";
    return out;
}

/// Put the listed file at `dest`, checked against its size and SHA-256. A file already at `dest` is checked again and kept only when it
/// matches (`*reused` = true, nothing downloaded). Otherwise it is downloaded to `dest`.new, checked, and moved over `dest`. On any failure
/// nothing unchecked is left: the bad download AND the old file at `dest` are deleted, and the reason says why in plain words.
inline Outcome FetchListedTo(const ListedFile& lf, const std::string& name, const fs::path& dest, const FetchFn& fetch, bool* reused = nullptr) {
    if (reused) *reused = false;
    Outcome o;
    if (!lf.reason.empty()) { o.reason = lf.reason; return o; }
    std::error_code ec;
    if (fs::is_regular_file(dest, ec) && okayversions::VerifyFile(dest, lf.check.size, lf.check.sha256).empty()) {
        if (reused) *reused = true;
        o.ok = true;
        return o;
    }
    o = StageFromUrls(name, lf.urls, dest, &lf.check, fetch);
    fs::remove(dest, ec);                // what was there (if anything) is not the published file
    if (!o.ok) return o;
    fs::path tmp = dest; tmp += ".new";
    fs::rename(tmp, dest, ec);
    if (ec) {
        std::error_code rc; fs::remove(tmp, rc);
        o.ok = false;
        o.reason = "Could not put " + name + " in place (" + ec.message() + ").";
    }
    return o;
}

// ---- the tool programs (owner, 2026-11-28: "Browser is not installed") ----------------------------------------------------------
// OkaySpaceBrowser.exe, OkaySpaceScriptEditor.exe and OkaySpaceVisualScript.exe (okayversions::kToolAssets) ship in Tools/ beside the editor.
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
            if (fs::is_regular_file(d / name, ec)) { found = d / name; break; }
        if (repair && !found.empty()) continue;
        out.push_back({name, found.empty() ? launcherDir / okayver::ToolsDirName() / name : found, &it->second});
    }
    return out;
}

/// The files an update to `entry` replaces, in the order they are downloaded (editor, player, tool programs, launcher), each with its published
/// size and whether the file on disk now differs from the published one (VerifyFile: a missing or other file counts as changed). Nothing is
/// downloaded or written. `launcher` empty = the launcher is not part of this update. A file the version list has no usable checksum for is left
/// out (the update refuses it later with its own reason).
inline std::vector<okay::updateview::Item> PlanItems(const okayversions::Entry* entry, const fs::path& editor, const fs::path& player,
                                                     const std::vector<ToolDownload>& tools, const fs::path& launcher) {
    std::vector<okay::updateview::Item> out;
    if (!entry) return out;
    auto add = [&](const std::string& name, const fs::path& onDisk) {
        const auto it = entry->files.find(name);
        if (it == entry->files.end() || !RequireChecksum(name, &it->second).empty()) return;
        okay::updateview::Item item;
        item.file = name; item.size = (long long)it->second.size;
        item.changed = onDisk.empty() || !okayversions::VerifyFile(onDisk, it->second.size, it->second.sha256).empty();
        out.push_back(item);
    };
    add("OkayEngine.exe", editor);
    add("OkaySpacePlayer.exe", player);
    for (const ToolDownload& t : tools) add(t.name, t.dest);
    if (!launcher.empty()) add("OkaySpace.exe", launcher);
    return out;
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
            if (fs::exists(old, e2)) {
                fs::rename(old, (*r)->dest, e2);   // (replaces the new file: a rename over an existing file is atomic on every OS we ship)
                if (e2) restoreNote += " " + (*r)->name + " could not be put back (" + e2.message() + "); the previous one is " + old.filename().string() + ".";
            } else {
                fs::remove((*r)->dest, e2);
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
        fs::remove(old, ec);
    }
    o.ok = true;
    return o;
}

/// Remove a staged file that will not be committed.
inline void Discard(const fs::path& dest) {
    fs::path tmp = dest; tmp += ".new";
    std::error_code ec;
    fs::remove(tmp, ec);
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
    std::ifstream in(exe, std::ios::binary);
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

}  // namespace okayupdater
