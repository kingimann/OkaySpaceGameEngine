#pragma once
// Small helpers shared by the test_publishing files: a fresh temporary folder, file text (okayfile::ReadAll), a substring test.
#include "FileLock.hpp"   // shared/: okayfile::ReadAll

#include <filesystem>
#include <string>
#include <system_error>

namespace pubtest {

inline std::filesystem::path TempDir(const std::string& name) {
    const std::filesystem::path d = std::filesystem::temp_directory_path() / ("okay_publishing_test_" + name);
    std::error_code ec;
    std::filesystem::remove_all(d, ec);
    std::filesystem::create_directories(d);
    return d;
}
inline std::string Get(const std::filesystem::path& p) { return okayfile::ReadAll(p); }
inline bool Contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace pubtest
