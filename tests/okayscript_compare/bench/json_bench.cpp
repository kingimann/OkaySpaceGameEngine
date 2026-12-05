// Comparative test (docs/scripting/okayscript_systems_design.md sections 32 and 62): the same work as
// okayscript/native/tests/compare/json_bench.okay
// with the engine's own JSON reader and writer (okay::json, engine/include/okay/Core/Json.hpp, our own C++ written from
// RFC 8259); it must print the same checksums. Built with g++ -O2 (run_compare.sh adds -I for engine/include). Our own
// code.
#include "okay/Core/Json.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

static std::uint64_t Fnv(const std::string& s) {
    std::uint64_t h = 14695981039346656037ULL;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}
int main() {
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
    std::uint64_t ids = 0, oks = 0, bytes = 0, mix = 0;
    for (std::uint64_t round = 0; round < 30; ++round) {
        okay::json::Value doc;
        if (!okay::json::Parse(text, doc)) return 1;
        for (const okay::json::Value& r : doc.array) {
            ids += static_cast<std::uint64_t>(r.Get("id")->number);
            if (r.Get("ok")->boolean) ++oks;
            bytes += r.Get("name")->string.size();
        }
        std::string back = okay::json::Write(doc);
        bytes += back.size();
        mix = mix * 31 + (Fnv(back) ^ round);
    }
    std::printf("%llu\n%llu\n%llu\n%llu\n%llu\n", static_cast<unsigned long long>(text.size()),
                static_cast<unsigned long long>(ids), static_cast<unsigned long long>(oks),
                static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(mix));
    return 0;
}
