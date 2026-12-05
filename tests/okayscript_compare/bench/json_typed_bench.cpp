// Comparative test (docs/scripting/okayscript_systems_design.md section 68): the same work as
// okayscript/native/tests/compare/json_typed_bench.okay with the engine's own C++ JSON reader and writer (okay::json,
// engine/include/okay/Core/Json.hpp, our own C++ written from RFC 8259): the text is read into a tree with Parse, the
// tree into the same records by hand (as the engine's C++ code does it, CookieStore::FromJson), and the records written
// back by hand with Escape and WriteNumber (CookieStore::ToJson). It must print the same checksums. Built with g++ -O2
// (run_compare.sh adds -I for engine/include). Our own code.
#include "okay/Core/Json.hpp"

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

static std::uint64_t Fnv(const std::string& s) {
    std::uint64_t h = 14695981039346656037ULL;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}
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
        std::vector<Record> doc;
        if (!Read(text, doc)) return 1;
        for (const Record& r : doc) {
            ids += static_cast<std::uint64_t>(r.id);
            if (r.ok) ++oks;
            bytes += r.name.size();
        }
        std::string back = Write(doc);
        bytes += back.size();
        mix = mix * 31 + (Fnv(back) ^ round);
    }
    std::printf("%llu\n%llu\n%llu\n%llu\n%llu\n", static_cast<unsigned long long>(text.size()),
                static_cast<unsigned long long>(ids), static_cast<unsigned long long>(oks),
                static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(mix));
    return 0;
}
