// A member typedef through a namespace's typedef of a class: std::filesystem::file_time_type::clock
// and fs::file_time_type::clock after namespace fs = std::filesystem; ([class.qual], [fs.filesystem.syn]).
#include <cstdio>
#include <chrono>
#include <filesystem>
namespace fs = std::filesystem;
int main() {
    using c1 = std::filesystem::file_time_type::clock;
    using clock = fs::file_time_type::clock;
    using d = clock::duration;
    std::chrono::seconds s{2};
    long long ticks = (long long)std::chrono::duration_cast<clock::duration>(s).count();
    long long now = (long long)clock::now().time_since_epoch().count();
    std::printf("%lld %d %d\n", ticks, now != 0, (int)sizeof(d) + (int)sizeof(c1::duration));
    return 0;
}
