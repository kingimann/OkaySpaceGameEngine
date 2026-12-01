// OkayInstaller core: the installation log (InstallLog.hpp). Our own code on C stdio.
#include "okayinstall/InstallLog.hpp"
#include "okayinstall/LongPath.hpp"

#include <system_error>

namespace okayinstall {

bool InstallLog::Open(const fs::path& file) {
    Close();
    std::error_code ec;
    if (file.has_parent_path()) MakeDirs(file.parent_path(), ec);
#if defined(_WIN32)
    f_ = _wfopen(SysPath(file).c_str(), L"ab");
#else
    f_ = std::fopen(file.c_str(), "ab");
#endif
    file_ = f_ ? file : fs::path();
    return f_ != nullptr;
}

void InstallLog::Close() {
    if (f_) std::fclose(f_);
    f_ = nullptr;
}

void InstallLog::Write(LogLevel level, const std::string& message) {
    const char* word = level == LogLevel::Error ? "ERROR" : level == LogLevel::Warn ? "WARN " : "INFO ";
    if (level == LogLevel::Error) ++errors_;
    std::string clean;
    clean.reserve(message.size());
    for (char c : message) clean += (static_cast<unsigned char>(c) < 0x20 && c != '\t') ? ' ' : c;   // one event, one line
    std::string line = UtcNow() + " " + word + " " + clean;
    if (f_) {
        std::fwrite(line.data(), 1, line.size(), f_);
        std::fputc('\n', f_);
        std::fflush(f_);
    }
    lines_.push_back(std::move(line));
}

std::string RedactUrl(const std::string& url) {
    const std::size_t cut = url.find_first_of("?#");
    return cut == std::string::npos ? url : url.substr(0, cut);
}

std::string LogFileName(const std::string& kind) {
    std::string t = UtcNow();
    for (char& c : t)
        if (c == ':') c = '-';
    return kind + "-" + t + ".log";
}

}  // namespace okayinstall
