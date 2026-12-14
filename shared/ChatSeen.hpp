#pragma once
// Which chat messages this account has seen: per direct conversation and per group, the newest message id read, plus the
// old global floor (nothing at or below it counts as unread). Kept in chat_seen_<account>.cfg beside the program, the
// launcher's file; OkayConsole reads and writes the same file, so a message read in one program is read in the other.
// Moved out of launcher/main.cpp (SyncChatSeen's file part, SafeUserFileName; 2026-11-30); the merge is new: each program
// folds in what the other wrote (the newer id wins) before it writes, so neither undoes the other. The unread counts
// themselves stay okay::chat::CountUnread (engine/include/okay/Platform/ChatDelivery.hpp). Tests: tests/test_chat_seen.cpp.
//
// The file: one mark per line, "d <friend uid> <id>", "g <group id> <id>", "f - <floor>" (decimal text; ids are 64 bits on
// every platform, not `long`, which is 32 bits on Windows).
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace okaychat {

struct SeenMarks {
    std::map<std::string, std::int64_t> dm;   ///< friend uid -> newest direct message id seen
    std::map<std::int64_t, std::int64_t> group;///< group id -> newest group message id seen
    std::int64_t floor = 0;           ///< nothing at or below this counts as unread
    bool haveFloor = false;           ///< the file had an "f" line
};

/// An account name as part of a file name (letters, digits, _ - . kept; anything else becomes _).
std::string SafeUserFileName(const std::string& user);
/// chat_seen_<account>.cfg in `dir`.
std::filesystem::path SeenFile(const std::filesystem::path& dir, const std::string& user);
/// The marks in a file (empty when there is none).
SeenMarks ReadSeen(const std::filesystem::path& file);
SeenMarks SeenFromText(const std::string& text);
/// Write the marks under the file's lock (shared/FileLock.hpp), the file's own marks folded in first (MergeSeen: the newer id
/// wins), through a temporary file renamed over the old one. False when it could not be written.
bool WriteSeen(const std::filesystem::path& file, const SeenMarks& marks);
/// A cheap checksum (changed marks give another number).
std::int64_t SeenChecksum(const SeenMarks& marks);
/// Fold `other` into `mine`: per conversation the newer id, and the higher floor. True when `mine` changed.
bool MergeSeen(SeenMarks& mine, const SeenMarks& other);

}  // namespace okaychat
