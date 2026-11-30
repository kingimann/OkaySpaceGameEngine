// std::filesystem::is_symlink and directory_entry::is_symlink ([fs.op.is.symlink],
// [fs.dir.entry.obs]): the link itself (symlink_status). /proc/self/exe is a link on Linux. A string
// literal argument takes the const path& overload, not the file_status one ([over.ics.ref] p2).
#include <cstdio>
#include <filesystem>
namespace fs = std::filesystem;
int main() {
    std::error_code ec;
    fs::directory_entry e(fs::path("/proc/self/exe"));
    std::printf("%d %d %d %d\n", (int)fs::is_symlink("/proc/self/exe"), (int)fs::is_symlink(fs::path("/"), ec),
                (int)e.is_symlink(ec), (int)fs::directory_entry(fs::path("/tmp")).is_symlink());
    std::printf("%d %d\n", (int)fs::is_directory("/tmp"), (int)fs::is_regular_file("/tmp"));
    return 0;
}
