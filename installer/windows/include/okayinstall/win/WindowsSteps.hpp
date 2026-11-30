#pragma once
// The Windows steps of an install, plugged into the core (Operations.hpp Context::platformSteps and TxnHooks::custom).
//
// For an install, a repair, a modify or an update, the transaction gets, after the files and before the install record:
//   * one "win.apps-entry" step that writes the Apps & features entry (AppsEntry.hpp);
//   * one "win.shortcut" step per shortcut to make (Shortcuts.hpp), and one per shortcut of the old version that the
//     new one no longer has (removed only when it points into this install).
// For an uninstall: the entry is deleted and the install's shortcuts are removed.
//
// Undo (Transaction.hpp: "safe to run when apply ran fully, partly or not at all, and twice") works from facts saved
// in the step itself, which the journal writes to the disk before anything is touched:
//   * the entry's key as it was when the change was planned (a snapshot: there or not, and every value). Undo puts that
//     back exactly. A key that cannot be put back exactly (subkeys, other value types) is never changed: the plan is
//     refused instead.
//   * for a shortcut: whether a file was there before, and a backup path inside <root>/.okayinstall/txn/backup. Apply
//     copies an existing file there (durably) before replacing or removing it; undo copies it back, or removes the new
//     file when there was none. The backups are deleted with the journal when the change commits.
// The caller holds the install's lock for the whole change, so the registry and the shortcut folders do not change for
// this install between the plan and the steps (another program could still touch them; that is not guarded against).
// Our own design.
#include <string>
#include <vector>

#include "okayinstall/Operations.hpp"
#include "okayinstall/win/AppsEntry.hpp"
#include "okayinstall/win/Registry.hpp"
#include "okayinstall/win/Shortcuts.hpp"

namespace okayinstall::win {

inline constexpr const char* kAppsEntryHandler = "win.apps-entry";
inline constexpr const char* kShortcutHandler = "win.shortcut";

struct WindowsSetup {
    Registry* registry = nullptr;        ///< required
    Shell* shell = nullptr;              ///< required when there are shortcuts
    ShellFolders folders;
    fs::path installerExe;               ///< for UninstallString / ModifyPath
    std::string publisher;
    std::string iconRel;                 ///< DisplayIcon, relative to the install folder
    std::string helpLink, aboutUrl;
    std::vector<ShortcutWish> shortcuts;
    ShortcutOptions shortcutOptions;
    bool appsEntry = true;               ///< false: no Apps & features entry (a portable install)
    /// Several versions side by side: the version goes into the entry's name and the shortcuts' names.
    bool sideBySide = false;
    /// For tests: a fixed install date (YYYYMMDD) instead of today.
    std::string installDate;
};

/// Fill ctx.platformSteps and the two handlers in ctx.hooks.custom. `setup` must outlive every operation run with ctx.
void AttachWindowsSteps(Context& ctx, WindowsSetup& setup);

/// The two handlers alone (used by AttachWindowsSteps, and by a recovery run that only has to finish or undo a journal).
CustomHandler AppsEntryHandler(Registry& registry);
CustomHandler ShortcutHandler(Shell& shell);

/// The steps for one change (what AttachWindowsSteps installs as ctx.platformSteps). Exposed for tests.
/// Long paths (stage 8): a shortcut whose target or working folder is 260 characters or longer is not made (a Windows
/// shortcut cannot hold it: under Wine the target came back as one stray character), and `notes` gets a plain-words line
/// for each, which AttachWindowsSteps writes to the change's log. Every other step is planned as before.
bool PlanWindowsSteps(const WindowsSetup& setup, const StepRequest& req, std::vector<Op>& out, std::string& err,
                      std::vector<std::string>* notes = nullptr);

}  // namespace okayinstall::win
