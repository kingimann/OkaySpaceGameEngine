#pragma once
// The installation log (owner request 2026-11-30: "maintain detailed installation logs"). One line per event:
//   2026-11-30T12:34:56Z INFO  install okayspace 2.905.0 into C:\Users\...\Programs\OkaySpace
// written to a file as it happens (flushed after every line, so a crash keeps everything before it) and kept in memory
// for the installer's screen. Addresses are written without their query part (RedactUrl), so a signed or tokenised
// download link never ends up in a log (CLAUDE.md rule 15). Single-threaded, like the core.
#include <cstdio>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"

namespace okayinstall {

enum class LogLevel { Info, Warn, Error };

class InstallLog {
public:
    InstallLog() = default;
    InstallLog(const InstallLog&) = delete;
    InstallLog& operator=(const InstallLog&) = delete;
    ~InstallLog() { Close(); }

    /// Append to `file` (made with its folder). False when it cannot be opened; the log then keeps lines in memory only.
    bool Open(const fs::path& file);
    void Close();
    const fs::path& File() const { return file_; }

    void Write(LogLevel level, const std::string& message);
    void Info(const std::string& m) { Write(LogLevel::Info, m); }
    void Warn(const std::string& m) { Write(LogLevel::Warn, m); }
    void Error(const std::string& m) { Write(LogLevel::Error, m); }

    const std::vector<std::string>& Lines() const { return lines_; }
    std::size_t Errors() const { return errors_; }

private:
    std::FILE* f_ = nullptr;
    fs::path file_;
    std::vector<std::string> lines_;
    std::size_t errors_ = 0;
};

/// "https://host/path/file.zip" from "https://host/path/file.zip?token=...#x" (the part after '?' or '#' is dropped).
std::string RedactUrl(const std::string& url);
/// The log file name for one run: "<kind>-<UTC time with no ':'>.log".
std::string LogFileName(const std::string& kind);

}  // namespace okayinstall
