// Comparative test (docs/scripting/okayscript_systems_design.md sections 32 and 62): the same work as
// okayscript/native/tests/compare/json_bench.okay
// with the engine's own JSON reader and writer (okay::json, engine/include/okay/Core/Json.hpp, our own C++ written from
// RFC 8259); it must print the same checksums. Built with g++ -O2 (run_compare.sh adds -I for engine/include). Our own
// code.
#include "json_bench_doc.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

int main() {
    const std::string text = JsonBenchDocument();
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
        mix = mix * 31 + (JsonBenchFnv(back) ^ round);
    }
    JsonBenchPrint(text.size(), ids, oks, bytes, mix);
    return 0;
}
