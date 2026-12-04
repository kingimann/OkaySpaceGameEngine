// The C++ side of plugin.okay (design note 56): it finds the folder it runs from, where the test put the library built
// from plugin.library (lib plugin_lib.so on Linux, plugin_lib.dll on Windows) and a text file that is not a library,
// and gives OkayScript their paths. Our own code.
#include "c_abi.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

extern "C" OKAY_C int64_t okay_plugin_calls(const char* path, int64_t n);
extern "C" OKAY_C int64_t okay_plugin_shape(const char* path, int64_t n);
extern "C" OKAY_C int64_t okay_plugin_error(const char* path, int64_t n, int32_t which);

// The folder of this program, with its separator at the end.
static std::string Folder() {
    char buf[4096];
#ifdef _WIN32
    DWORD n = GetModuleFileNameA(nullptr, buf, sizeof buf);
    std::string p(buf, n);
    return p.substr(0, p.find_last_of("\\/") + 1);
#else
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf);
    std::string p(buf, n > 0 ? static_cast<std::size_t>(n) : 0);
    return p.substr(0, p.rfind('/') + 1);
#endif
}

int main() {
    const std::string dir = Folder();
#ifdef _WIN32
    const std::string lib = dir + "plugin_lib.dll";
    const std::string missing = dir + "no_such_library.dll";
    const std::string text = dir + "plugin_not_a_library.dll";
    std::string folder = dir.substr(0, dir.size() - 1);
#else
    const std::string lib = dir + "libplugin_lib.so";
    const std::string missing = dir + "libno_such_library.so";
    const std::string text = dir + "libplugin_not_a_library.so";
    std::string folder = dir.substr(0, dir.size() - 1);
#endif
    if (FILE* f = std::fopen(text.c_str(), "wb")) {
        std::fputs("plain text, not a library\n", f);
        std::fclose(f);
    }
    auto err = [](const std::string& p, int which) {
        return (long long)okay_plugin_error(p.c_str(), (int64_t)p.size(), which);
    };
    std::printf("calls: %lld\n", (long long)okay_plugin_calls(lib.c_str(), (int64_t)lib.size()));
    std::printf("again: %lld\n", (long long)okay_plugin_calls(lib.c_str(), (int64_t)lib.size()));
    std::printf("shape: %lld\n", (long long)okay_plugin_shape(lib.c_str(), (int64_t)lib.size()));
    std::printf("open and close: %lld\n", err(lib, 0));
    std::printf("missing library: %lld\n", err(missing, 0));
    std::printf("not a library: %lld\n", err(text, 0));
    std::printf("a folder: %lld\n", err(folder, 0));
    std::printf("missing name: %lld\n", err(lib, 1));
    std::printf("name with a 0 byte: %lld\n", err(lib, 2));
    std::printf("symbol after close: %lld\n", err(lib, 3));
    std::printf("closed twice: %lld\n", err(lib, 4));
    std::printf("path with a 0 byte: %lld\n", err(lib, 5));
    std::remove(text.c_str());
    return 0;
}
