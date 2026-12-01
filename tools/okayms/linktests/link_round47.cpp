// Link-and-run test of the header and runtime parts Round 47 added for shared/LongPathForm.hpp (main's long-path code,
// which stopped tests/test_project_version.cpp from compiling): std::wstring from a std::wstring_view ([string.cons] 8),
// wstring_view's front, back and find ([string.view.access], [string.view.find]), std::make_error_code
// ([syserr.errcode.nonmembers] 1) with errc's io_error and not_a_directory, std::filesystem::symlink_status
// ([fs.op.symlink.status]) and the C runtime's _wfindfirst64, _wfindnext64 and _findclose (Microsoft's C runtime
// reference; okay-ms's runtime has them on FindFirstFileW and FindNextFileW). Built by okay-cl (/O0 /O1 /O2) and by MinGW
// g++, run under Wine; the printed text must agree. Written for okay-ms from the documents named; no code from any other
// project.
#include "mini.hpp"

#include <io.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace fs = std::filesystem;

static void mk(const fs::path& file) {
    std::ofstream out(file);
    out << "x";
}

int main() {
    RUN_SUITE("round47");
    const std::wstring_view v = L"C:\\a\\bc";
    const std::wstring s(v);
    std::printf("string from view: %d %d\n", (int)s.size(), (int)(s == L"C:\\a\\bc"));
    CHECK(s.size() == 7 && s == L"C:\\a\\bc");
    std::printf("find %d %d %d, front %d back %d\n", (int)v.find(L'\\'), (int)v.find(L'\\', 3), (int)(v.find(L'z') == std::wstring_view::npos),
                (int)(v.front() == L'C'), (int)(v.back() == L'c'));
    CHECK(v.find(L'\\') == 2 && v.find(L'\\', 3) == 4 && v.find(L'z') == std::wstring_view::npos);

    const std::error_code a = std::make_error_code(std::errc::invalid_argument);
    const std::error_code b = std::make_error_code(std::errc::not_a_directory);
    const std::error_code c = std::make_error_code(std::errc::io_error);
    std::printf("codes %d %d %d %s\n", a.value(), b.value(), c.value(), a.category().name());
    CHECK(a.value() == 22 && b.value() == 20 && c.value() == 5 && (bool)a);

    const fs::path base = fs::temp_directory_path() / "okayms_r47_find";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base / "sub", ec);
    mk(base / "one.txt");
    mk(base / "two.txt");
    std::printf("symlink_status: dir %d file %d missing %d\n",
                (int)(fs::symlink_status(base / "sub", ec).type() == fs::file_type::directory),
                (int)(fs::symlink_status(base / "one.txt", ec).type() == fs::file_type::regular),
                (int)(fs::symlink_status(base / "none", ec).type() == fs::file_type::not_found));
    CHECK(fs::symlink_status(base / "sub", ec).type() == fs::file_type::directory);

    std::wstring pattern = (base / "*").wstring();
    _wfinddata64_t d;
    const intptr_t h = _wfindfirst64(pattern.c_str(), &d);
    int files = 0, dirs = 0, dots = 0;
    long long bytes = 0;
    if (h != -1) {
        do {
            const std::wstring name = d.name;
            if (name == L"." || name == L"..") ++dots;
            else if (d.attrib & _A_SUBDIR) ++dirs;
            else {
                ++files;
                bytes += d.size;
            }
        } while (_wfindnext64(h, &d) == 0);
        _findclose(h);
    }
    std::printf("found: files %d dirs %d dots %d bytes %lld\n", files, dirs, dots, bytes);
    CHECK(h != -1 && files == 2 && dirs == 1 && bytes == 2);
    std::wstring nothing = (base / "none" / "*").wstring();
    std::printf("missing folder: %d\n", (int)(_wfindfirst64(nothing.c_str(), &d) == -1));
    fs::remove_all(base, ec);
    TEST_MAIN_RESULT();
}
