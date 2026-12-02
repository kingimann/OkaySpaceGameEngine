#pragma once
// Start menu and desktop shortcuts of an install.
//
// The plan (pure, tested on Linux): which shortcut files to make, where, and what they point at. Per-user installs use
// the person's own Start menu "Programs" folder (FOLDERID_Programs) and Desktop (FOLDERID_Desktop); installs for
// everyone use the shared ones (FOLDERID_CommonPrograms, FOLDERID_PublicDesktop) - Microsoft's KNOWNFOLDERID page. A
// shortcut is only made for a program the install really has (its component is selected). Side-by-side versions get
// the version in the shortcut's name so they do not overwrite each other. A name never contains a character Windows
// forbids in file names ("Naming Files, Paths, and Namespaces").
//
// Writing a shortcut goes through `Shell`: the real one (ShellWin32.cpp) uses the Shell Link COM object
// (CoCreateInstance(CLSID_ShellLink), IShellLinkW::SetPath / SetArguments / SetWorkingDirectory / SetIconLocation /
// SetDescription, then IPersistFile::Save; reading back with IPersistFile::Load and IShellLinkW::GetPath), written from
// Microsoft's pages for those interfaces and "Shell Links". FakeShell writes a small text file for the Linux tests.
//
// Removing a shortcut (uninstall, or a component taken away) only removes a file that points into this install: a
// shortcut the person made, or one of another install, is left alone. The real shell is compiled with MinGW but NOT run
// on Windows (unverified).
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"

namespace okayinstall::win {

struct ShellFolders {
    fs::path userPrograms, commonPrograms;   ///< Start menu "Programs" folders: the person's, everyone's
    fs::path userDesktop, publicDesktop;
};
/// This machine's folders (Windows: SHGetKnownFolderPath); empty paths elsewhere.
ShellFolders HostShellFolders();

/// What a product wants: one entry per program to link.
struct ShortcutWish {
    std::string name;           ///< "OkaySpace" (".lnk" is added)
    std::string target;         ///< relative to the install folder ("OkaySpace.exe", "Tools/OkaySpaceScriptEditor.exe")
    std::string args;           ///< optional command-line arguments
    std::string description;    ///< the tooltip
    bool startMenu = true;
    bool desktop = false;
};

struct LinkSpec {
    fs::path target;
    std::string args;
    fs::path workDir;
    fs::path icon;
    int iconIndex = 0;
    std::string description;
};

struct PlannedLink {
    fs::path link;              ///< the .lnk file
    LinkSpec spec;
};

struct ShortcutOptions {
    bool startMenu = true;      ///< the person can turn each kind off
    bool desktop = true;
    bool sideBySide = false;    ///< add the version to the names
};

/// The shortcuts for an install of `m` (its `selection`) in `root`. False with a reason (a folder unknown for the scope,
/// a bad target path). Programs not installed are skipped.
bool PlanShortcuts(const std::vector<ShortcutWish>& wishes, const Manifest& m, const std::set<std::string>& selection,
                   const fs::path& root, Scope scope, const ShellFolders& folders, const ShortcutOptions& opt,
                   std::vector<PlannedLink>& out, std::string& err);

/// A shortcut file name from a shown name: forbidden characters (< > : " / \ | ? * and control characters) become
/// spaces, runs of spaces become one, trailing dots and spaces go, reserved device names get a "_" in front, at most
/// 120 characters; "" when nothing is left.
std::string SafeLinkName(const std::string& name);
/// True when `target` is `root` or inside it (compared without case, either kind of slash).
bool PointsInside(const fs::path& target, const fs::path& root);

/// Long paths (stage 8). What is written inside the .lnk: the target, working folder and icon in the ordinary form
/// (PlainPath, never "\\?\"). The shell reads these back and opens them the ordinary way, and Microsoft's IShellLinkW
/// pages size their buffers by MAX_PATH; only the .lnk file itself is saved and loaded through SysPath.
LinkSpec StoredLinkSpec(const LinkSpec& spec);
/// The fields of `spec` ("target", "working folder", "icon") that are MAX_PATH (260) characters or longer: such a shortcut
/// is written as it is, but Windows opens it only when the PC's LongPathsEnabled setting is on. Counted as Windows counts
/// (PastMaxPath), on every OS.
std::vector<std::string> LinkFieldsPastMaxPath(const LinkSpec& spec);
/// "" or the plain-words note the change's step carries for such a shortcut (in the install log and the op list).
std::string LongLinkNote(const LinkSpec& spec);

class Shell {
public:
    virtual ~Shell() = default;
    virtual bool WriteLink(const fs::path& link, const LinkSpec& spec, std::string& err) = 0;
    virtual bool ReadLink(const fs::path& link, LinkSpec& out, std::string& err) = 0;
};

/// A stand-in for the Linux tests: a text file per link. `failWrites` makes WriteLink fail.
class FakeShell final : public Shell {
public:
    bool WriteLink(const fs::path& link, const LinkSpec& spec, std::string& err) override;
    bool ReadLink(const fs::path& link, LinkSpec& out, std::string& err) override;
    bool failWrites = false;
};

/// The Shell Link COM object of this machine (Windows), or null elsewhere.
std::unique_ptr<Shell> MakeHostShell();

}  // namespace okayinstall::win
