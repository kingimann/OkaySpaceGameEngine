#pragma once

// Whole-file reads and writes for the okay-ms command-line drivers (okay-cl, okay-link, okay-lib) and tests: one copy
// of these helpers for all of them (docs/engine/shared_code.md).

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace okayms {

// ASCII lower case, for comparing option and file names (okay-link, okay-pedump, the linker). okay-ms is built on its
// own, without the engine, so it cannot use okay::str::LowerAscii.
inline std::string lower_ascii(std::string text) {  // dup-allow: okay-ms is standalone (no engine library)
    for (char& c : text) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return text;
}

inline bool file_exists(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    return static_cast<bool>(in);
}

// The file's bytes; on failure *error is set and the result is empty.
inline std::vector<uint8_t> read_file(const std::string& path, std::string* error) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) {
        *error = "cannot open " + path;
        return {};
    }
    // One read of the whole file (its size from the end position). A stream that cannot tell its size (a pipe) is read
    // byte by byte as before. (OkayLink round 3: reading the libraries a byte at a time showed at the top of okay-link's
    // profile.)
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0) {
        in.clear();
        in.seekg(0, std::ios::beg);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (size > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), size)) {
        *error = "cannot read " + path;
        return {};
    }
    return bytes;
}

inline bool write_file(const std::string& path, const std::vector<uint8_t>& bytes, std::string* error) {
    std::ofstream out(path.c_str(), std::ios::binary);
    if (!out) {
        *error = "cannot write " + path;
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        *error = "cannot write " + path;
        return false;
    }
    return true;
}

}  // namespace okayms
