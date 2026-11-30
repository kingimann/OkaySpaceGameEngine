// Link-and-run test of the runtime changes of Round 45, linked with okay-ms's own runtime (okayrt.lib): the C library
// functions called without std:: after <cstdio>, <cstdlib> and <cstring> ([support.c.headers.other] 1), atoi with
// leading white space and a sign, atol and atoll (ISO/IEC 9899 7.22.1.2), and std::filesystem's canonical and
// weakly_canonical, which now open the existing part of the path and ask for its final name
// (runtime/fs_links.cpp: [fs.op.canonical], [fs.op.weakly.canonical]). Built by okay-cl (/O0 /O1 /O2) and by MinGW g++
// (whose library is Microsoft's msvcrt), run under Wine; the printed text must agree. Symbolic links themselves are
// not printed: Wine 9 does not make them (its CreateSymbolicLinkW reports success and makes nothing; okay-ms's runtime
// then reports ERROR_NOT_SUPPORTED, MinGW's library reports links as not available). Written for okay-ms from the
// documents named; no code from any other project.
#include "mini.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

int main() {
    RUN_SUITE("round45");
    // Global C names.
    int a = 0, b = 0;
    CHECK(sscanf("2026-11", "%d-%d", &a, &b) == 2);
    printf("sscanf %d %d\n", a, b);
    char buf[32];
    snprintf(buf, sizeof buf, "%s|%d", "x", a - 2000);
    printf("snprintf [%s] %d\n", buf, (int)strlen(buf));
    CHECK(strcmp(buf, "x|26") == 0);
    printf("atoi %d %d %d\n", atoi("  42"), atoi("+7"), atoi("\n-3z"));
    printf("atol %ld atoll %lld\n", atol(" 123456"), atoll("-9000000000"));
    CHECK(atoll("-9000000000") == -9000000000LL);

    // canonical and weakly_canonical: an existing folder, a file below it, a part that does not exist, and "..".
    namespace fs = std::filesystem;
    const fs::path base = fs::temp_directory_path() / "okayms_r45_canon";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base / "sub");
    if (FILE* f = std::fopen((base / "sub" / "f.txt").string().c_str(), "w")) { std::fputs("x", f); std::fclose(f); }
    const fs::path root = fs::weakly_canonical(base, ec);
    CHECK(!ec && !root.empty());
    const fs::path c1 = fs::weakly_canonical(base / "sub" / "f.txt", ec);
    printf("wc file [%s] %d\n", c1.lexically_relative(root).generic_string().c_str(), (int)!!ec);
    const fs::path c2 = fs::weakly_canonical(base / "sub" / "missing" / "deeper.txt", ec);
    printf("wc missing [%s] %d\n", c2.lexically_relative(root).generic_string().c_str(), (int)!!ec);
    const fs::path c3 = fs::weakly_canonical(base / "sub" / ".." / "sub" / "." / "f.txt", ec);
    printf("wc dots [%s] %d\n", c3.lexically_relative(root).generic_string().c_str(), (int)!!ec);
    const fs::path c4 = fs::canonical(base / "sub" / "f.txt", ec);
    printf("canonical [%s] %d\n", c4.lexically_relative(root).generic_string().c_str(), (int)!!ec);
    fs::canonical(base / "nothing.txt", ec);
    printf("canonical missing %d\n", (int)!!ec);
    printf("is_symlink %d %d\n", (int)fs::is_symlink(base / "sub"), (int)fs::is_symlink(base / "nothing"));
    fs::remove_all(base, ec);
    TEST_MAIN_RESULT();
}
