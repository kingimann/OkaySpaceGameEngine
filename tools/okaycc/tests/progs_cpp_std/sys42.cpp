// Round 42: std::system ("/bin/sh -c", the child's wait status), mkdtemp, tzset, and
// std::filesystem::create_symlink and create_directory_symlink. Round 41 had none of them.
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <string>
#include <unistd.h>
namespace fs = std::filesystem;
int main() {
    std::printf("before\n");
    std::fflush(stdout);  // (g++ buffers a file fully; okay-cc writes each line)
    int st = std::system("echo from-shell; exit 3");
    std::printf("status %d %d\n", st >> 8, std::system(nullptr) != 0 ? 1 : 0);
    char tmpl[] = "/tmp/okaysys42_XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (!dir) return 1;
    std::string d = dir;
    std::printf("made %d %d\n", fs::is_directory(d) ? 1 : 0, (int)d.size());
    tzset();
    fs::create_directories(d + "/real");
    fs::create_directory_symlink(d + "/real", d + "/link");
    { FILE *f = std::fopen((d + "/real/a.txt").c_str(), "w"); std::fputs("x", f); std::fclose(f); }
    fs::create_symlink(d + "/real/a.txt", d + "/alink");
    std::printf("links %d %d %d\n", fs::is_symlink(fs::symlink_status(d + "/link")) ? 1 : 0,
                fs::exists(d + "/link/a.txt") ? 1 : 0, fs::is_symlink(fs::symlink_status(d + "/alink")) ? 1 : 0);
    std::error_code ec;
    fs::create_symlink(d + "/real", d + "/link", ec);
    std::printf("again %d\n", ec ? 1 : 0);
    fs::remove_all(d);
    std::printf("gone %d\n", fs::exists(d) ? 0 : 1);
    return 0;
}
