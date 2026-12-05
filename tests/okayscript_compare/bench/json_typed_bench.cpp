// Comparative test (docs/scripting/okayscript_systems_design.md section 68): the same work as
// okayscript/native/tests/compare/json_typed_bench.okay with the engine's own C++ JSON reader and writer (okay::json,
// engine/include/okay/Core/Json.hpp, our own C++ written from RFC 8259): the text is read into a tree with Parse, the
// tree into the same records by hand (as the engine's C++ code does it, CookieStore::FromJson), and the records written
// back by hand with Escape and WriteNumber (CookieStore::ToJson). It must print the same checksums. Built with g++ -O2
// (run_compare.sh adds -I for engine/include). Our own code.
#include "json_bench_doc.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

struct Record {
    long long id = 0;
    std::string name;
    double score = 0.0;
    std::vector<std::string> tags;
    bool ok = false;
};

static bool Read(const std::string& text, std::vector<Record>& out) {
    okay::json::Value doc;
    if (!okay::json::Parse(text, doc) || !doc.IsArray()) return false;
    out.clear();
    for (const okay::json::Value& v : doc.array) {
        Record r;
        if (const okay::json::Value* x = v.Get("id"); x && x->IsNumber()) r.id = static_cast<long long>(x->number);
        if (const okay::json::Value* x = v.Get("name"); x && x->IsString()) r.name = x->string;
        if (const okay::json::Value* x = v.Get("score"); x && x->IsNumber()) r.score = x->number;
        if (const okay::json::Value* x = v.Get("tags"); x && x->IsArray())
            for (const okay::json::Value& t : x->array)
                if (t.IsString()) r.tags.push_back(t.string);
        if (const okay::json::Value* x = v.Get("ok"); x && x->IsBool()) r.ok = x->boolean;
        out.push_back(std::move(r));
    }
    return true;
}
static std::string Write(const std::vector<Record>& rs) {
    std::string out = "[";
    for (std::size_t i = 0; i < rs.size(); ++i) {
        const Record& r = rs[i];
        if (i) out += ',';
        out += "{\"id\":";
        out += std::to_string(r.id);
        out += ",\"name\":";
        okay::json::Escape(r.name, out);
        out += ",\"score\":";
        okay::json::WriteNumber(r.score, out);
        out += ",\"tags\":[";
        for (std::size_t k = 0; k < r.tags.size(); ++k) {
            if (k) out += ',';
            okay::json::Escape(r.tags[k], out);
        }
        out += "],\"ok\":";
        out += r.ok ? "true" : "false";
        out += '}';
    }
    out += ']';
    return out;
}
int main() {
    const std::string text = JsonBenchDocument();
    std::uint64_t ids = 0, oks = 0, bytes = 0, mix = 0;
    for (std::uint64_t round = 0; round < 30; ++round) {
        std::vector<Record> doc;
        if (!Read(text, doc)) return 1;
        for (const Record& r : doc) {
            ids += static_cast<std::uint64_t>(r.id);
            if (r.ok) ++oks;
            bytes += r.name.size();
        }
        std::string back = Write(doc);
        bytes += back.size();
        mix = mix * 31 + (JsonBenchFnv(back) ^ round);
    }
    JsonBenchPrint(text.size(), ids, oks, bytes, mix);
    return 0;
}
