// Link-and-run test of the runtime changes of Round 46, linked with okay-ms's own runtime (okayrt.lib):
// std::filesystem's directory_iterator and recursive_directory_iterator now share one search between copies and close it
// when the last copy goes ([fs.class.directory.iterator] 2, [fs.class.rec.dir.itr] 1: input iterators), so a loop left
// early (a return or break, or an iterator destroyed before its end) no longer keeps the directory open, and Windows lets
// the folder be removed afterwards (FindFirstFileW / FindClose; the engine's tests/test_project_list.cpp could not remove
// a project folder its scan had looked into); std::string's insert(p, n, c) ([string.insert] 12); and an empty or
// moved-from std::string allocates nothing (counted with a replaced operator new, [new.delete.single] 2). Built by okay-cl
// (/O0 /O1 /O2) and by MinGW g++, run under Wine; the printed text must agree. Written for okay-ms from the documents
// named; no code from any other project.
#include "mini.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <string>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

static long g_news = 0;
void* operator new(std::size_t n) {
    ++g_news;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

static void mk(const fs::path& dir, const char* name) {
    fs::create_directories(dir);
    std::ofstream(dir / name) << "x\n";
}

static bool has_file(const fs::path& dir) {
    for (fs::directory_iterator it(dir), end; it != end; ++it)
        if (it->is_regular_file()) return true;  // leaves the loop with the search still open
    return false;
}
static bool any_file(const fs::path& dir) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::none, ec), end; !ec && it != end; it.increment(ec))
        if (!it->is_directory()) return true;
    return false;
}
static int first_name_len(const fs::path& dir) {
    for (const fs::directory_entry& e : fs::directory_iterator(dir)) return (int)e.path().filename().string().size();
    return 0;
}

int main() {
    RUN_SUITE("round46");
    const fs::path base = fs::temp_directory_path() / "okayms_r46_dirs";
    std::error_code ec;
    fs::remove_all(base, ec);

    // A search left before its end, then the folder removed.
    mk(base / "a" / "inner", "f.txt");
    mk(base / "a", "g.txt");
    CHECK(has_file(base / "a"));
    CHECK(any_file(base / "a"));
    CHECK(first_name_len(base / "a") > 0);
    fs::remove_all(base / "a", ec);
    std::printf("removed after early exits: ec %d, exists %d\n", ec.value(), (int)fs::exists(base / "a"));
    CHECK(!ec && !fs::exists(base / "a"));

    // Copies share one position; the copy outlives the original.
    mk(base / "b", "one.txt");
    mk(base / "b", "two.txt");
    int seen = 0;
    {
        fs::directory_iterator kept;
        {
            fs::directory_iterator it(base / "b");
            kept = it;
            ++it;
            ++seen;
        }
        for (; kept != fs::directory_iterator(); ++kept) ++seen;
    }
    std::printf("entries seen through two copies: %d\n", seen);
    CHECK(seen == 2);
    {
        fs::recursive_directory_iterator r(base);
        fs::recursive_directory_iterator copy(r);
        CHECK(copy != fs::recursive_directory_iterator());
    }
    fs::remove_all(base, ec);
    std::printf("base removed: ec %d, exists %d\n", ec.value(), (int)fs::exists(base));
    CHECK(!ec && !fs::exists(base));

    // string::insert(p, n, c) and insert(pos, n, c).
    std::string s = "abc";
    s.insert(s.begin() + 1, 3, '-');
    std::string t = "xy";
    t.insert(0, 2, '0');
    std::string w = "end";
    const int pad = 6;
    if ((int)w.size() < pad) w.insert(w.begin(), (std::size_t)(pad - (int)w.size()), ' ');
    std::printf("insert [%s] [%s] [%s]\n", s.c_str(), t.c_str(), w.c_str());
    CHECK(s == "a---bc" && t == "00xy" && w == "   end");

    // An empty or moved-from string takes no memory.
    const long before = g_news;
    {
        std::string e;
        std::string f(std::move(e));
        std::string g;
        g = std::move(f);
        CHECK(e.empty() && f.empty() && g.empty());
    }
    std::printf("allocations for empty strings: %ld\n", g_news - before);
    CHECK(g_news == before);
    TEST_MAIN_RESULT();
}
