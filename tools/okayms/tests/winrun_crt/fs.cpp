// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): C++17 std::filesystem on MinGW's runtime, compared
// with Wine. Directory iteration ends cleanly (MinGW's readdir tells the end from a failure by Win32's last error after
// _wfindnext64), and remove_all, rename, copy, sizes and temp_directory_path work. Error codes are printed as numbers
// only (the message texts are FormatMessage's, which differ from Wine's on purpose: docs/platform/okay_winrun.md).
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
namespace fs = std::filesystem;

int main() {
    const fs::path d = fs::temp_directory_path() / "okayms_winrun_fs";
    std::error_code ec;
    fs::remove_all(d, ec);
    std::printf("create %d\n", (int)fs::create_directories(d / "sub" / "deeper"));
    for (const char* n : {"a.log", "a.log.1", "a.log.2", "sub/b.txt", "sub/deeper/c.bin"}) std::ofstream(d / n) << "data:" << n;
    std::vector<std::string> names;
    for (const auto& e : fs::recursive_directory_iterator(d)) names.push_back(fs::relative(e.path(), d).generic_string() + (e.is_directory() ? "/" : ""));
    std::sort(names.begin(), names.end());
    for (const auto& n : names) std::printf("entry %s\n", n.c_str());
    // Log rotation, as the engine's Log does it.
    fs::remove(d / "a.log.2", ec);
    std::printf("remove %d\n", ec.value());
    fs::rename(d / "a.log.1", d / "a.log.2", ec);
    std::printf("rename %d\n", ec.value());
    fs::rename(d / "a.log", d / "a.log.1", ec);
    std::printf("rename %d exists %d %d %d\n", ec.value(), (int)fs::exists(d / "a.log"), (int)fs::exists(d / "a.log.1"), (int)fs::exists(d / "a.log.2"));
    std::printf("size %d\n", (int)fs::file_size(d / "a.log.1"));
    fs::copy_file(d / "sub" / "b.txt", d / "copy.txt", ec);
    std::printf("copy %d size %d\n", ec.value(), (int)fs::file_size(d / "copy.txt"));
    int count = 0;
    for (const auto& e : fs::directory_iterator(d)) count += e.is_regular_file() ? 1 : 0;
    std::printf("files at top %d\n", count);
    fs::remove(d / "missing", ec);
    std::printf("remove missing %d\n", ec.value());
    const auto removed = fs::remove_all(d, ec);
    std::printf("remove_all %d error %d exists %d\n", (int)removed, ec.value(), (int)fs::exists(d));
    return 0;
}
