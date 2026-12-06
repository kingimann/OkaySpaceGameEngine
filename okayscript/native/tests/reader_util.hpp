// Helpers the test programs that read executables share: a little-endian integer from a byte vector, a failure
// message on standard error, and the check of a build's map. Our own code.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

inline std::uint64_t le(const std::vector<unsigned char>& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

inline int fail(const std::string& why) {
    std::fprintf(stderr, "%s\n", why.c_str());
    return 1;
}

// The map (`okayscript build --map`) lists everything the executable was made from, one "kind name module" line each;
// every module must be the program's own module, one it imports ("module NAME" lines), the prelude okay.core,
// OkayCodegen's start code ("okaycodegen") or a windows-x64 program's operating system layer ("okayscript-os").
// "import NAME DLL" lines (windows-x64) are the functions the executable imports; they go to `imports` as "DLL NAME".
// Returns "" when the map is right, else what is wrong.
inline std::string checkMap(const std::string& path, std::vector<std::string>* imports = nullptr) {
    std::ifstream mapFile(path);
    std::string line;
    std::string program;
    int entries = 0;
    std::vector<std::string> imported;  // "module NAME" lines: the files the program imports
    while (std::getline(mapFile, line)) {
        std::istringstream ls(line);
        std::string kind, name, module;
        ls >> kind >> name >> module;
        if (kind == "program") {
            program = name;
            continue;
        }
        if (kind.empty()) continue;
        if (kind == "module") {
            imported.push_back(name);
            continue;
        }
        if (kind == "import") {
            if (imports) imports->push_back(module + " " + name);
            continue;
        }
        ++entries;
        if (module != program && module != "okay.core" && module != "okaycodegen" && module != "okayscript-os" &&
            std::find(imported.begin(), imported.end(), module) == imported.end())
            return "map: " + name + " comes from " + module;
    }
    if (program.empty() || entries == 0) return "map: empty or no program line";
    return "";
}
