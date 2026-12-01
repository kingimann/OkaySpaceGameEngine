#pragma once
// The platform backend of the installation core: where programs go for one person or for everyone, which folders an
// installer must never write into, whether this process runs with administrator rights, whether a folder can be
// written without them, and an exclusive lock between two installers.
//
// Windows (PlatformWin32.cpp, written from Microsoft's documentation of SHGetKnownFolderPath and the KNOWNFOLDERID
// list, GetTokenInformation(TokenElevation), CreateFileW and LockFileEx-free exclusive sharing) and POSIX
// (PlatformPosix.cpp, from the XDG Base Directory specification, access(2) and flock(2)). Tests use a fake.
// The Windows backend is compiled with MinGW but has NOT been run on Windows (unverified).
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Manifest.hpp"

namespace okayfile { class FileLock; }

namespace okayinstall {

struct Locations {
    fs::path home;                       ///< the person's home folder (never an install target itself)
    fs::path userPrograms;               ///< per-user programs: %LOCALAPPDATA%\Programs, ~/.local/share/programs
    fs::path systemPrograms;             ///< for everyone: %ProgramFiles%, /opt
    fs::path userData;                   ///< per-user settings: %LOCALAPPDATA%, $XDG_DATA_HOME or ~/.local/share
    fs::path systemData;                 ///< shared settings: %ProgramData%, /var/lib
    /// Never install in or below these (the OS folder, system32, /usr, /etc, ...).
    std::vector<fs::path> forbiddenTrees;
    /// Never install exactly here (installs BELOW them are fine): drive roots, Program Files itself, the home folder,
    /// the Desktop and Documents folders.
    std::vector<fs::path> forbiddenExact;
};

class Platform {
public:
    virtual ~Platform() = default;
    virtual Locations Paths() const = 0;
    /// The process runs with administrator (Windows: an elevated token) or root rights.
    virtual bool IsElevated() const = 0;
    /// This process can create a file in `dir`, or (when it does not exist yet) in the nearest folder above it that
    /// exists, without asking for more rights.
    virtual bool CanWrite(const fs::path& dir) const = 0;
};

/// The backend for the machine this runs on.
std::unique_ptr<Platform> MakeHostPlatform();

/// The folder an install goes into by default: <programs>/<installFolder, else displayName>, or with `sideBySide` (one folder per engine
/// version, owner request 2026-11-30 "multiple engine versions installed simultaneously")
/// <programs>/<displayName>/<version>.
fs::path DefaultRoot(const Platform& p, Scope scope, const Manifest& m, bool sideBySide);
/// Where the list of installs of one scope is kept: <userData or systemData>/OkayInstaller.
fs::path IndexFolder(const Platform& p, Scope scope);

/// An exclusive lock on a file (flock(2) on POSIX; on Windows a handle opened with no sharing). The operating system
/// drops it when the process ends, even after a crash, so a stale lock never blocks the next run. The lock itself is the
/// shared one (shared/FileLock.hpp okayfile::FileLock, which the launcher and OkayConsole use too); this keeps the
/// installer's wording.
class FileLock {
public:
    FileLock();
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    ~FileLock();
    /// False with a reason when another process holds it (or it cannot be made). Creates the parent folder.
    bool Acquire(const fs::path& file, std::string& err);
    void Release();
    bool Held() const;

private:
    std::unique_ptr<okayfile::FileLock> lock_;
};

}  // namespace okayinstall
