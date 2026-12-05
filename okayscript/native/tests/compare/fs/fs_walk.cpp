// The C++ side of the okay.fs and okay.os comparison (fs_walk.okay says what both print). <filesystem> lists, sizes and
// removes; <fstream> reads and copies; the hash is 64-bit FNV-1a (the public Fowler-Noll-Vo algorithm), with the same
// rule as fs_walk.okay: 0 for no bytes, never 0 otherwise. Written here, not taken from the engine: the OkayScript
// language and its tests do not include engine headers (okayscript/tests/check_no_engine.cmake). Our own code.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fsys = std::filesystem;

// The hash both sides print: 64-bit FNV-1a, 0 for no bytes and 1 in place of a 0 result.
static std::uint64_t WalkHash(const std::string& s) {
    if (s.empty()) return 0;
    std::uint64_t h = 14695981039346656037ULL;  // dup-allow: the C++ twin of fs_walk.okay's hash; okayscript/ may not include the engine's
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h == 0 ? 1 : h;
}

struct Totals {
    std::uint64_t files = 0, folders = 0, bytes = 0, lines = 0, words = 0, largest = 0;
};

static std::string ReadAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

static void Walk(const std::string& dir, const std::string& shown, Totals& t, std::string& largest) {
    std::vector<std::string> names;
    for (const auto& e : fsys::directory_iterator(dir)) names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    ++t.folders;
    for (const std::string& name : names) {
        std::string path = dir + (dir.empty() || dir.back() == '/' ? "" : "/") + name;
        std::string rel = shown.empty() ? name : shown + "/" + name;
        if (fsys::is_directory(path)) {
            if (name != "build" && name != "build-san") Walk(path, rel, t, largest);
            continue;
        }
        std::uintmax_t size = fsys::file_size(path);
        std::string d = ReadAll(path);
        std::uint64_t lines = 0, words = 0;
        bool inWord = false;
        for (unsigned char c : d) {
            if (c == '\n') ++lines;
            bool space = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
            if (space) inWord = false;
            else if (!inWord) {
                inWord = true;
                ++words;
            }
        }
        const std::uint64_t hash = WalkHash(d);
        std::printf("%s %ju %ju %ju %016jx\n", rel.c_str(), static_cast<std::uintmax_t>(size), static_cast<std::uintmax_t>(lines),
                    static_cast<std::uintmax_t>(words), static_cast<std::uintmax_t>(hash));
        ++t.files;
        t.bytes += d.size();
        t.lines += lines;
        t.words += words;
        if (d.size() > t.largest) {
            t.largest = d.size();
            largest = path;
        }
    }
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: fs_walk ROOT SCRATCH\n");
        return 64;
    }
    Totals t;
    std::string largest;
    Walk(argv[1], "", t, largest);
    std::printf("files %ju folders %ju bytes %ju lines %ju words %ju\n", static_cast<std::uintmax_t>(t.files),
                static_cast<std::uintmax_t>(t.folders), static_cast<std::uintmax_t>(t.bytes),
                static_cast<std::uintmax_t>(t.lines), static_cast<std::uintmax_t>(t.words));
    std::string copy = std::string(argv[2]) + "/fs_walk_copy.tmp";
    std::uint64_t copied = 0;
    {
        std::ifstream from(largest, std::ios::binary);
        std::ofstream to(copy, std::ios::binary | std::ios::trunc);
        std::vector<char> piece(65536);
        while (from.read(piece.data(), static_cast<std::streamsize>(piece.size())) || from.gcount() > 0) {
            to.write(piece.data(), from.gcount());
            copied += static_cast<std::uint64_t>(from.gcount());
        }
    }
    std::printf("copy %ju bytes, %s\n", static_cast<std::uintmax_t>(copied), ReadAll(largest) == ReadAll(copy) ? "same" : "DIFFERENT");
    if (fsys::remove(copy) && !fsys::exists(copy)) std::printf("removed\n");
    return 0;
}
