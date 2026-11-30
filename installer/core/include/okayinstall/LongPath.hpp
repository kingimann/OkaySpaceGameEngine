#pragma once
// Long paths on Windows (docs/engine/okayinstaller_plan.md, stage 7, follow-up 12; stage 8, follow-up 15). The one
// implementation is the header-only shared/LongPathForm.hpp (namespace okaylongpath), which the Windows backend, the
// installer program and the launcher's own file code also use; these are the core's names for it.
//
// Windows limits a path to 260 characters (MAX_PATH) unless the path is written in the "extended-length" form: "\\?\"
// before a drive path ("\\?\C:\Games\...") or "\\?\UNC\" in place of the two backslashes of a network path
// ("\\?\UNC\server\share\..."). In that form the Unicode file functions take paths of about 32 767 characters. The form
// is passed to the file system as it is: Windows does not turn "/" into "\", does not resolve "." or "..", and does not
// trim a trailing dot or space. So only an absolute, normalised path may be put in that form; anything else is refused
// and used as it is (a short relative path still works the ordinary way).
//
// The core never stores or shows the extended form. Its paths stay ordinary; SysPath() turns one into the form for the
// one call that hands it to the operating system (std::filesystem, CreateFileW, MoveFileExW, _wfopen), and PathText()
// shows a path without the prefix. Only paths of kExtendedFrom characters or more are converted: shorter ones work
// without it and keep the exact behaviour they had before stage 7. This needs no system setting (LongPathsEnabled) and
// changes none: the programs also declare longPathAware in their manifest (cmake/okayspace.exe.manifest), which only
// takes effect when the owner of the PC has turned that setting on.
//
// Written from Microsoft's "Naming Files, Paths, and Namespaces" and "Maximum Path Length Limitation" pages. Our own
// code. The conversion is a pure function, tested on every OS; its use is Windows only and was not run on Windows here.
#include <string>
#include <string_view>
#include <system_error>

#include "okayinstall/Common.hpp"

namespace okayinstall {

/// Paths at least this long (in UTF-16 units) are put in the extended form on Windows. CreateDirectoryW's ordinary limit
/// is MAX_PATH minus 12 (248); 240 leaves room for the temporary names the core adds to a path.
inline constexpr std::size_t kExtendedFrom = 240;

/// The extended-length form of a Windows path (written with wide characters, either slash). Rules:
///   "C:\a\b" or "C:/a/b"      -> "\\?\C:\a\b"
///   "\\server\share\a"        -> "\\?\UNC\server\share\a"
///   "\\?\..." already          -> unchanged
/// Slashes become backslashes, repeated separators become one, and a trailing separator is dropped (except after the
/// drive: "\\?\C:\"). Refused (empty result, `why` says why): relative paths ("a\b"), drive-relative ones ("C:a"),
/// rooted ones without a drive ("\a"), device paths ("\\.\"), a UNC path without a share, "." or ".." parts, parts that
/// end in a dot or a space (the extended form would keep them, and Explorer could not open the result), and NUL.
std::wstring ToExtendedLength(std::wstring_view path, std::string* why = nullptr);

/// The ordinary form of an extended-length path ("\\?\C:\a" -> "C:\a", "\\?\UNC\s\x" -> "\\s\x"); others unchanged.
std::wstring FromExtendedLength(std::wstring_view path);

/// The path to give the operating system: on Windows, the extended form of an absolute path of kExtendedFrom characters
/// or more (made absolute and normalised first; when it cannot be converted, `p` as it is). Elsewhere `p` itself.
fs::path SysPath(const fs::path& p);

/// The ordinary form of `p` (no "\\?\" prefix): what to keep in the registry or inside a shortcut, hand to the shell or
/// another program, or show. On other systems `p` itself.
fs::path PlainPath(const fs::path& p);

/// True when PlainPath(p) is MAX_PATH (260) UTF-16 units or longer, counted as Windows counts it (on every OS, so the
/// decision is tested on Linux): on Windows a program that is handed it (Explorer, a shortcut, ShellExecuteExW) opens it
/// only when the PC's LongPathsEnabled setting is on.
bool PastMaxPath(const fs::path& p);

/// std::filesystem::create_directories through SysPath: each missing folder from the deepest existing one down is made
/// with its own extended path, so a long chain of folders can be made on Windows. False with `ec` set when a folder
/// could not be made (or something that is not a folder is in the way); true otherwise, also when all were there.
bool MakeDirs(const fs::path& dir, std::error_code& ec);

}  // namespace okayinstall
