// (std::max)(a, b): a parenthesized function template name, then the call ([expr.prim.paren]).
#include <cstdio>
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>
namespace fs = std::filesystem;
static fs::path MP(const fs::path &r) { return r / "m.txt"; }
int main() {
    std::vector<int> va{1, 2, 3}, vb{4};
    std::size_t n = 0;
    for (std::size_t i = 0; i < (std::max)(va.size(), vb.size()); ++i) ++n;
    std::error_code ec;
    fs::remove(MP("/nonexistent_dir_x").string() + ".new", ec);
    std::printf("%d %d %d\n", (int)n, (std::min)(3, 4), (int)(bool)ec);
    return 0;
}
