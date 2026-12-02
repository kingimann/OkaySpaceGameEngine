#pragma once
// Shared pieces of OkayInstaller's tests (installer/core/tests and installer/windows/tests): the check counters and
// macros, small file helpers, and a fake platform rooted in a temporary folder. Written for this repository.
#include <cstdint>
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

/// A small, repeatable random source for the fuzz and soak tests (xorshift64*; not for anything secret).
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    std::uint64_t Next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1Dull;
    }
    std::size_t Below(std::size_t n) { return n ? std::size_t(Next() % n) : 0; }
    bool Chance(int percent) { return int(Next() % 100) < percent; }
};

/// One to four random edits of `s`: a flipped bit, a cut, dropped bytes, a repeated piece, one of `tokens` put in, a digit
/// replaced by one of `huge` (sizes and offsets at the edges), or any byte. The fuzz tests' one mutator.
inline std::string Mutate(std::string s, Rng& rng, const std::vector<std::string>& tokens, const std::vector<std::string>& huge) {
    const int edits = 1 + int(rng.Below(4));
    for (int e = 0; e < edits; ++e) {
        if (s.empty()) { s = tokens[rng.Below(tokens.size())]; continue; }
        const std::size_t at = rng.Below(s.size());
        switch (rng.Below(7)) {
        case 0: s[at] = char(s[at] ^ (1u << rng.Below(8))); break;
        case 1: s.resize(at); break;
        case 2: s.erase(at, 1 + rng.Below(16)); break;
        case 3: s.insert(at, s.substr(rng.Below(s.size()), rng.Below(64))); break;
        case 4: s.insert(at, tokens[rng.Below(tokens.size())]); break;
        case 5: {
            const std::size_t d = s.find_first_of("0123456789", at);
            if (d != std::string::npos) s.replace(d, 1, huge[rng.Below(huge.size())]);
            break;
        }
        default: s[at] = char(rng.Below(256)); break;
        }
    }
    return s;
}

}  // namespace okayinstall::test

#define CHECK(c) do { ++::okayinstall::test::g_checks; if (!(c)) { ++::okayinstall::test::g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_MSG(c, m) do { ++::okayinstall::test::g_checks; if (!(c)) { ++::okayinstall::test::g_fail; std::printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #c, std::string(m).c_str()); } } while (0)
