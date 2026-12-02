// Round 42: std::filesystem::copy ([fs.op.copy]): a file, a file into a folder, a folder with
// copy_options::recursive (and none: its files only). Round 41 had no filesystem::copy, so
// fs::copy(a, b, opts) took the algorithm std::copy.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
namespace fs = std::filesystem;
static void Write(const fs::path &p, const std::string &t) { std::ofstream(p) << t; }
static std::vector<std::string> List(const fs::path &d) {
    std::vector<std::string> out;
    for (auto &e : fs::recursive_directory_iterator(d)) out.push_back(fs::relative(e.path(), d).string());
    std::sort(out.begin(), out.end());
    return out;
}
int main() {
    fs::path root = fs::temp_directory_path() / "okay_fscopy42";
    fs::remove_all(root);
    fs::create_directories(root / "src" / "sub" / "deep");
    Write(root / "src" / "a.txt", "alpha");
    Write(root / "src" / "sub" / "b.txt", "beta");
    Write(root / "src" / "sub" / "deep" / "c.txt", "gamma");
    fs::copy(root / "src", root / "all", fs::copy_options::recursive);
    fs::copy(root / "src", root / "flat");
    fs::create_directories(root / "into");
    fs::copy(root / "src" / "a.txt", root / "into");
    fs::copy(root / "src" / "a.txt", root / "renamed.txt");
    for (const char *d : {"all", "flat", "into"}) {
        std::printf("%s:", d);
        for (auto &n : List(root / d)) std::printf(" %s", n.c_str());
        std::printf("\n");
    }
    std::ifstream in(root / "renamed.txt");
    std::string t;
    in >> t;
    std::printf("%s\n", t.c_str());
    fs::remove_all(root);
    return 0;
}
