#pragma once
// Shared pieces of OkayInstaller's tests (installer/core/tests and installer/windows/tests): the check counters and
// macros, small file helpers, and a fake platform rooted in a temporary folder. Written for this repository.
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Platform.hpp"

namespace okayinstall::test {

inline int g_fail = 0, g_checks = 0;

inline void Put(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream(p, std::ios::binary) << text;
}
inline std::string Get(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
inline std::string ShaOf(const std::string& text) {
    const fs::path tmp = fs::temp_directory_path() / ("okayinstall-sha-" + RandomTag());
    Put(tmp, text);
    std::string h;
    HashFile(tmp, h);
    fs::remove(tmp);
    return h;
}

/// Everything under `root` as relative path -> "dir" for folders, else the file's SHA-256 (`hash`) or its bytes.
/// Paths for which `skip` answers true are left out.
inline std::map<std::string, std::string> TreeSnapshot(const fs::path& root, const std::function<bool(const std::string&)>& skip,
                                                       bool hash) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    if (!fs::exists(root, ec)) return out;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string rel = it->path().lexically_relative(root).generic_u8string();
        if (skip && skip(rel)) continue;
        if (it->is_directory()) { out[rel] = "dir"; continue; }
        std::string h;
        if (hash) HashFile(it->path(), h);
        else h = Get(it->path());
        out[rel] = h;
    }
    return out;
}

/// A platform whose folders are all inside `base`: home, home/programs (per user), opt (everyone), home/data and
/// varlib (the lists of installs), sys (forbidden). `elevated` and `locked` (folders it cannot write) are set by tests.
class FakePlatform : public Platform {
public:
    explicit FakePlatform(const fs::path& base) : base_(base) {}
    Locations Paths() const override {
        Locations l;
        l.home = base_ / "home";
        l.userPrograms = base_ / "home" / "programs";
        l.systemPrograms = base_ / "opt";
        l.userData = base_ / "home" / "data";
        l.systemData = base_ / "varlib";
        l.forbiddenTrees = {base_ / "sys"};
        l.forbiddenExact = {l.home, l.systemPrograms, l.userPrograms};
        return l;
    }
    bool IsElevated() const override { return elevated; }
    bool CanWrite(const fs::path& dir) const override {
        for (const fs::path& p : locked) {
            auto a = dir.begin();
            bool inside = true;
            for (auto b = p.begin(); b != p.end(); ++b, ++a)
                if (a == dir.end() || *a != *b) { inside = false; break; }
            if (inside) return false;
        }
        return true;
    }
    bool elevated = false;
    std::vector<fs::path> locked;

private:
    fs::path base_;
};

}  // namespace okayinstall::test

#define CHECK(c) do { ++::okayinstall::test::g_checks; if (!(c)) { ++::okayinstall::test::g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_MSG(c, m) do { ++::okayinstall::test::g_checks; if (!(c)) { ++::okayinstall::test::g_fail; std::printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, std::string(m).c_str()); } } while (0)
