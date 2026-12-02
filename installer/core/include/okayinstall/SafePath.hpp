#pragma once
// Safe paths for the installation core (owner request 2026-11-30, section 6: "prevent unauthorized file modifications
// and unsafe installation paths").
//
// Two kinds of check:
//  * a RELATIVE path from a manifest ("Tools/OkayEngine.exe"): it must stay inside the install folder on every OS
//    (IsSafeRelative), and when it is joined to the folder no existing part of it may be a link (ResolveInside), so a
//    link planted in the install folder cannot send a write somewhere else;
//  * the install FOLDER someone chose (CheckTarget): absolute, no "." or "..", not a system folder or below one, not a
//    drive root, the home folder or Program Files itself, not through a link that leads into one of those, and for a
//    per-user install a folder the person can write without administrator rights (a per-user install never asks for
//    them; an all-users install says it needs them).
//
// IsSafeRelative applies the same rules as okayofficial::SafeRelPath (shared/OfficialGame.hpp: no absolute paths,
// backslashes, ':' streams or drive letters, control characters, characters Windows cannot store, empty, "." or ".."
// parts, parts ending in a dot or space, reserved device names), plus our own .okayinstall folder. It is a second
// implementation only because OfficialGame.hpp pulls in the account service; folding the two together is listed in
// docs/engine/okayinstaller_plan.md ("Follow-ups"). Written from Microsoft's "Naming Files, Paths, and Namespaces"
// page and POSIX lstat(2).
#include <string>
#include <string_view>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Platform.hpp"

namespace okayinstall {

bool IsSafeRelative(std::string_view rel, std::string* why = nullptr);
/// True for a name Windows keeps for a device (CON, PRN, AUX, NUL, COM1-9, LPT1-9, CONIN$, CONOUT$), also with an
/// extension ("nul.txt"), without regard to case.
bool IsReservedDeviceName(std::string_view part);

/// A path folded so that two names Windows stores as one file compare equal: ASCII letters, and the upper- and lower-case
/// pairs of Latin-1, Latin Extended-A, Greek, the basic Cyrillic block and the full-width Latin letters (U+FF21..). Not full
/// Unicode case folding (NTFS uses its own table, $UpCase): letters outside those blocks are compared as they are.
/// Written from the Unicode code charts for those blocks. Bytes that are not valid UTF-8 are kept as they are.
std::string FoldNameCase(std::string_view utf8);

/// root / rel when rel is safe and no part of it that exists below root is a link (or anything but a folder, for the
/// parts before the last). Empty with a reason otherwise. `root` itself may be anything the caller already checked.
fs::path ResolveInside(const fs::path& root, std::string_view rel, std::string* why = nullptr);

struct TargetVerdict {
    bool ok = false;                 ///< the folder may be used
    bool needsElevation = false;     ///< ok, but writing there needs administrator rights (all-users installs only)
    fs::path folder;                 ///< the folder, made absolute and normalised
    std::string reason;              ///< why not (plain words), or a note
};

/// May an install for `scope` go into `target`?
TargetVerdict CheckTarget(const fs::path& target, Scope scope, const Platform& platform);

}  // namespace okayinstall
