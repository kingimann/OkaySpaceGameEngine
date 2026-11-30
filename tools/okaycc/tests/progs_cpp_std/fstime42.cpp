// Round 42: std::filesystem::last_write_time(p, t) and (p, t, ec) set a file's modification time
// ([fs.op.last.write.time] p3-p4), to the nanosecond. Round 41 had only the forms that read it.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
namespace fs = std::filesystem;
int main() {
    fs::path p = fs::temp_directory_path() / "okay_lwt42.txt";
    { std::ofstream(p) << "x"; }
    auto before = fs::last_write_time(p);
    std::error_code ec;
    fs::last_write_time(p, fs::file_time_type::clock::now() + std::chrono::seconds(100), ec);
    auto after = fs::last_write_time(p);
    long secs = (long)std::chrono::duration_cast<std::chrono::seconds>(after - before).count();
    std::printf("%d %d\n", ec ? 1 : 0, secs >= 99 && secs <= 101 ? 1 : 0);
    fs::last_write_time(p, before);
    std::printf("%d\n", fs::last_write_time(p) == before ? 1 : 0);
    fs::remove(p);
    return 0;
}
