// Link-and-run test of okay-ms's own runtime for files and time (Round 42): the std::filesystem operations
// (runtime/fs.cpp), the C file streams (runtime/stdio.c), the C time functions (runtime/time.c), and printf's '*'. Before Round 42 the
// runtime defined none of them: a program that called one did not link ("undefined symbol
// ?temp_directory_path@filesystem@std@@...", "_wfopen", "_localtime64_s"), which kept most engine unit tests from linking.
// Built by okay-cl (/O0 /O1 /O2) and by MinGW g++, run under Wine; the printed text must agree. Only facts that are the
// same on both are printed (no temp folder names, no current times). Files are written in text mode on purpose: both
// Microsoft's runtime (which MinGW uses) and okay-ms's write "\n" as "\r\n" there.
#include "mini.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <exception>
#include <stdexcept>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static long long SizeOf(const fs::path& p) {
    std::error_code ec;
    const auto n = fs::file_size(p, ec);
    return ec ? -1 : (long long)n;
}

int main() {
    RUN_SUITE("runtime_files");
    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec) / "okayms_rt_files_r42";
    CHECK(!ec && !base.empty());
    fs::remove_all(base, ec);
    CHECK(!fs::exists(base));
    CHECK(fs::create_directories(base / "a" / "b", ec) && !ec);
    CHECK(fs::is_directory(base / "a" / "b") && !fs::is_regular_file(base / "a"));
    CHECK(!fs::create_directories(base / "a", ec) && !ec);  // already there: no error, nothing made
    CHECK(fs::is_empty(base / "a" / "b"));

    // Text mode: "\n" is written as "\r\n" and read back as "\n".
    const fs::path x = base / "a" / "x.txt";
    std::FILE* f = std::fopen(x.string().c_str(), "w");
    CHECK(f != nullptr);
    if (f) {
        std::fputs("one\ntwo\n", f);
        std::fprintf(f, "%d-%s\n", 42, "end");
        std::fclose(f);
    }
    std::printf("text size %lld\n", SizeOf(x));
    CHECK(SizeOf(x) == 18);
    f = std::fopen(x.string().c_str(), "r");
    CHECK(f != nullptr);
    if (f) {
        char line[64];
        std::vector<std::string> lines;
        while (std::fgets(line, sizeof(line), f)) lines.push_back(line);
        CHECK(std::feof(f) && !std::ferror(f));
        CHECK(lines.size() == 3 && lines[0] == "one\n" && lines[1] == "two\n" && lines[2] == "42-end\n");
        std::fclose(f);
    }
    // Binary mode: the bytes as they are, positions with fseek and ftell, ungetc.
    f = std::fopen(x.string().c_str(), "rb");
    CHECK(f != nullptr);
    if (f) {
        char raw[64];
        const size_t got = std::fread(raw, 1, sizeof(raw), f);
        CHECK(got == 18 && raw[3] == '\r' && raw[4] == '\n');
        CHECK(std::fseek(f, 0, SEEK_END) == 0 && std::ftell(f) == 18);
        CHECK(std::fseek(f, 5, SEEK_SET) == 0 && std::fgetc(f) == 't' && std::ftell(f) == 6);
        CHECK(std::ungetc('T', f) == 'T' && std::fgetc(f) == 'T' && std::fgetc(f) == 'w');
        CHECK(std::fseek(f, -2, SEEK_CUR) == 0 && std::fgetc(f) == 't');
        std::rewind(f);
        CHECK(std::fgetc(f) == 'o');
        std::fclose(f);
    }
    f = std::fopen(x.string().c_str(), "ab");
    if (f) {
        const char tail[3] = {'Z', 0, 'z'};
        CHECK(std::fwrite(tail, 1, 3, f) == 3);
        std::fclose(f);
    }
    CHECK(SizeOf(x) == 21);
    CHECK(std::fopen((base / "missing.txt").string().c_str(), "r") == nullptr);

    // Copy, rename, directory listings.
    const fs::path y = base / "a" / "y.txt";
    CHECK(fs::copy_file(x, y, ec) && !ec && SizeOf(y) == 21);
    // (Copying onto an existing file, [fs.op.copy.file] 4, is not compared: MinGW's libstdc++ under Wine takes the two
    // files for one (no file identities there) and fails every option, so the reference cannot check it.)
    const fs::path z = base / "a" / "z.txt";
    fs::rename(y, z, ec);
    CHECK(!ec && fs::exists(z) && !fs::exists(y));
    f = std::fopen((base / "a" / "b" / "deep.txt").string().c_str(), "wb");
    if (f) {
        std::fputs("deep", f);
        std::fclose(f);
    }
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(base / "a")) names.push_back(e.path().filename().string());
    std::sort(names.begin(), names.end());
    CHECK(names.size() == 3 && names[0] == "b" && names[1] == "x.txt" && names[2] == "z.txt");
    int all = 0;
    int deepest = 0;
    for (fs::recursive_directory_iterator it(base), end; it != end; ++it) {
        ++all;
        if (it.depth() > deepest) deepest = it.depth();
    }
    std::printf("listing %d %d %d\n", (int)names.size(), all, deepest);
    CHECK(all == 5 && deepest == 2);
    CHECK(fs::absolute(base).is_absolute());
    // current_path(p) sets the working folder (before Round 42 okay-ms called current_path(error_code&) with the path).
    const fs::path cwd = fs::current_path();
    fs::current_path(base / "a");
    CHECK(fs::current_path().filename() == fs::path("a") && fs::exists("x.txt"));
    fs::current_path(cwd);
    CHECK(fs::current_path() == cwd);
    CHECK(fs::relative(z, base) == fs::path("a") / "z.txt");

    // File times: set one, read it back.
    const auto when = fs::last_write_time(x, ec);
    CHECK(!ec);
    const auto earlier = when - std::chrono::hours(5);
    fs::last_write_time(z, earlier, ec);
    CHECK(!ec && fs::last_write_time(z) == earlier && fs::last_write_time(z) < when);

    // Removing.
    CHECK(fs::remove(z, ec) && !ec);
    CHECK(!fs::remove(z, ec) && !ec);  // not there: nothing removed, no error
    const auto removed = fs::remove_all(base, ec);
    std::printf("removed %d\n", (int)removed);
    CHECK(!ec && removed == 5 && !fs::exists(base));

    // The C time functions on a fixed instant (2023-11-14 22:13:20 UTC, a Tuesday).
    const std::time_t t = 1700000000;
    const std::tm* g = std::gmtime(&t);
    CHECK(g != nullptr);
    if (g) {
        char text[96];
        const size_t n = std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S %a %A %b %B %j %y %p %I %w %%", g);
        std::printf("gmtime %s (%d)\n", text, (int)n);
        CHECK(g->tm_year == 123 && g->tm_mon == 10 && g->tm_mday == 14 && g->tm_hour == 22 && g->tm_wday == 2 &&
              g->tm_yday == 317);
        CHECK(std::strftime(text, 4, "%Y-%m", g) == 0);  // does not fit
    }
    std::tm leap{};
    leap.tm_year = 124;
    leap.tm_mon = 1;
    leap.tm_mday = 29;
    leap.tm_hour = 12;
    std::tm copy = leap;
    const std::time_t lt = std::mktime(&copy);
    CHECK(copy.tm_mon == 1 && copy.tm_mday == 29 && copy.tm_wday == 4 && copy.tm_yday == 59);
    const std::tm* back = std::localtime(&lt);
    CHECK(back != nullptr && back->tm_mday == 29 && back->tm_hour == 12);
    std::tm spill{};
    spill.tm_year = 123;
    spill.tm_mon = 11;
    spill.tm_mday = 32;  // December 32nd is January 1st
    std::mktime(&spill);
    CHECK(spill.tm_year == 124 && spill.tm_mon == 0 && spill.tm_mday == 1);
    CHECK(std::time(nullptr) > 1600000000 && std::difftime(10, 4) == 6.0);

    // A '*' width or precision is read from the arguments (ISO/IEC 9899 7.21.6.1 5; the engine's AppendNum writes
    // "%.*f"). Before Round 42 okay-ms's printf did not read '*' and took the precision's int as the value.
    char line[128];
    std::snprintf(line, sizeof(line), "[%.*f|%*d|%-*d|%.*s|%.*f]", 3, 32000.0, 6, 42, 5, 7, 2, "abcdef", -1, 0.5);
    std::printf("star %s\n", line);
    CHECK(std::strcmp(line, "[32000.000|    42|7    |ab|0.500000]") == 0);

    // std::current_exception and std::rethrow_exception ([propagation]; runtime/eh_ptr.cpp): Core/Jobs.cpp keeps a job's
    // exception and throws it again on the waiting thread. Before Round 42 the runtime did not define them.
    std::exception_ptr kept;
    CHECK(!std::current_exception());
    try {
        throw std::runtime_error("kept");
    } catch (...) {
        kept = std::current_exception();
    }
    CHECK(kept);
    std::string what;
    for (int round = 0; round < 2; ++round) {
        try {
            std::rethrow_exception(kept);
        } catch (const std::runtime_error& e) {
            what += e.what();
        }
    }
    std::printf("rethrown %s\n", what.c_str());
    CHECK(what == "keptkept");
    TEST_MAIN_RESULT();
}
