// What json_bench.cpp and json_typed_bench.cpp share (docs/scripting/okayscript_systems_design.md sections 62 and 68):
// the 4,000-record document both read, the hash of the text written back, and the five checksums both print. Their
// OkayScript twins (okayscript/native/tests/compare/json_bench.okay, json_typed_bench.okay) make the same document.
// Our own code.
#pragma once
#include "okay/Core/Json.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

inline std::uint64_t JsonBenchFnv(const std::string& s) {
    std::uint64_t h = 14695981039346656037ULL;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}
// 4,000 records `{"id":i,"name":"item n","score":i+0.5,"tags":["a","b\n"],"ok":true|false}` in an array.
inline std::string JsonBenchDocument() {
    std::string text = "[";
    for (long long i = 0; i < 4000; ++i) {
        if (i > 0) text += ',';
        text += "{\"id\":";
        text += std::to_string(i);
        text += ",\"name\":\"item ";
        text += std::to_string(i * 7919 % 10007);
        text += "\",\"score\":";
        okay::json::WriteNumber(static_cast<double>(i) + 0.5, text);
        text += ",\"tags\":[\"a\",\"b\\n\"],\"ok\":";
        text += i % 3 == 0 ? "true" : "false";
        text += '}';
    }
    text += ']';
    return text;
}
inline void JsonBenchPrint(std::uint64_t textSize, std::uint64_t ids, std::uint64_t oks, std::uint64_t bytes, std::uint64_t mix) {
    std::printf("%llu\n%llu\n%llu\n%llu\n%llu\n", static_cast<unsigned long long>(textSize),
                static_cast<unsigned long long>(ids), static_cast<unsigned long long>(oks),
                static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(mix));
}
