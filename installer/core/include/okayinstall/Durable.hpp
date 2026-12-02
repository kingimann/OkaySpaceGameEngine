#pragma once
// Writes that survive a crash or a power cut (owner request 2026-11-30: "recover interrupted installations after
// crashes or power loss"). The installation journal, the install record and the list of installs are only ever
// written through WriteDurable: the bytes go to a temporary file in the same folder, the file is flushed to the disk,
// it is renamed over the old one in one step, and the folder is flushed so the rename itself is on the disk. A crash at
// any moment leaves either the whole old file or the whole new one, never a mix; the leftover temporary file is removed
// by RemoveTempLeftovers.
//
// This is not okay::account::detail::WriteFileAtomic (AccountDetail.hpp): that one renames without flushing (enough for
// a settings file, not for a journal that must be on the disk before the next step runs), and it lives in the account
// service header, which the core may not include.
//
// Written from the POSIX pages for open(2), fsync(2) and rename(2) (a rename within one file system is atomic; the
// folder must be fsynced for the new name to be durable) and Microsoft's pages for CreateFileW, FlushFileBuffers and
// MoveFileExW (MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH). The Windows half is compiled, not run (unverified).
#include <string>
#include <string_view>

#include "okayinstall/Common.hpp"

namespace okayinstall {

/// The suffix of our temporary files ("<name>.<tag>.okaytmp").
inline constexpr const char* kTempSuffix = ".okaytmp";

/// Replace `path` with `bytes`, durably (see above). Creates the parent folder. False with a reason.
bool WriteDurable(const fs::path& path, std::string_view bytes, std::string& err);
/// Read a whole file of at most `maxBytes`. False with a reason (missing, unreadable, too large).
bool ReadSmallFile(const fs::path& path, std::string& out, std::size_t maxBytes, std::string& err);
/// Flush a folder's entries to the disk (POSIX fsync on the folder; on Windows nothing is needed after a write-through
/// move). True when done or not needed.
bool SyncFolder(const fs::path& dir);
/// Rename `from` to `to` (same file system), replacing `to`, and flush the folders involved. False with a reason.
bool MoveDurable(const fs::path& from, const fs::path& to, std::string& err);
/// Rename the folder `from` to `to` (same file system; `to` must not exist) and flush the parent folder. One step: a crash
/// leaves the old name or the new one. False with a reason.
bool RenameFolderDurable(const fs::path& from, const fs::path& to, std::string& err);
/// Remove our own "*.okaytmp" files from `dir` (not recursive). Returns how many.
int RemoveTempLeftovers(const fs::path& dir);

}  // namespace okayinstall
