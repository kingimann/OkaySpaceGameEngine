// std::filesystem::space and space_info ([fs.op.space]): the error_code form and the throwing form;
// path::has_root_name and has_root_directory ([fs.path.query]).
#include <cstdio>
#include <cstdint>
#include <filesystem>
namespace fs = std::filesystem;
int main() {
    std::error_code ec;
    const fs::space_info sp = fs::space("/", ec);
    std::printf("%d %d %d %d\n", (int)(bool)ec, sp.capacity > 0, sp.free <= sp.capacity, sp.available <= sp.free);
    const fs::space_info bad = fs::space("/no/such/okaycc39", ec);
    std::printf("%d %d %d\n", (int)(bool)ec, ec.value(), bad.available == static_cast<std::uintmax_t>(-1));
    try {
        fs::space("/no/such/okaycc39");
        std::printf("no throw\n");
    } catch (const fs::filesystem_error &e) {
        std::printf("threw %d\n", e.code().value());
    }
    std::printf("%d\n", fs::space("/").capacity == sp.capacity);
    std::printf("%d %d %d %d\n", fs::path("/a/b").has_root_name(), fs::path("/a/b").has_root_directory(),
                fs::path("a/b").has_root_directory(), fs::path("a").has_root_name());
    return 0;
}
