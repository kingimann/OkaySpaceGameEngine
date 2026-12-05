// Comparative test (design note section 32; round E5): the same work as text_bench.okay with std::string and
// std::string_view; it must print the same checksums. Built with g++ -O2. Our own code.
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

static std::uint64_t Fnv(std::string_view s) {
    std::uint64_t h = 14695981039346656037ULL;  // dup-allow: the benchmark's C++ twin must do the .okay side's work
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}
static std::string_view Trim(std::string_view s) {  // dup-allow: the benchmark twin cannot include engine headers (okayscript/ is standalone)
    std::size_t a = 0, b = s.size();
    auto space = [](unsigned char c) { return c == 32 || (c >= 9 && c <= 13); };
    while (a < b && space(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && space(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}
static std::string Replace(std::string_view s, std::string_view from, std::string_view to) {
    std::string out;
    out.reserve(s.size());
    std::size_t at = 0, kept = 0;
    while (at + from.size() <= s.size()) {
        if (s[at] == from[0] && s.compare(at, from.size(), from) == 0) {
            out.append(s.substr(kept, at - kept));
            out.append(to);
            at += from.size();
            kept = at;
        } else {
            ++at;
        }
    }
    out.append(s.substr(kept));
    return out;
}
int main() {
    std::string text;
    char buf[96];
    for (std::uint64_t i = 0; i < 20000; ++i) {
        std::snprintf(buf, sizeof buf, "%llu, item %llu ,%llu.%02llu, %s\n", static_cast<unsigned long long>(i),
                      static_cast<unsigned long long>(i * 7919 % 10007), static_cast<unsigned long long>(i * 31 % 977),
                      static_cast<unsigned long long>(i % 100), i % 3 == 0 ? "true" : "false");
        text += buf;
    }
    std::uint64_t fields = 0, bytes = 0, mix = 0;
    std::vector<std::string_view> parts;
    for (std::uint64_t round = 0; round < 20; ++round) {
        std::string_view rest(text);
        while (!rest.empty()) {  // lines: up to each '\n' (the text ends with one)
            std::size_t nl = rest.find('\n');
            std::string_view line = rest.substr(0, nl == std::string_view::npos ? rest.size() : nl);
            rest = nl == std::string_view::npos ? std::string_view() : rest.substr(nl + 1);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            parts.clear();
            std::string_view r = line;
            while (true) {
                std::size_t c = r.find(',');
                std::string_view f = Trim(r.substr(0, c == std::string_view::npos ? r.size() : c));
                parts.push_back(f);
                bytes += f.size();
                if (c == std::string_view::npos) break;
                r = r.substr(c + 1);
            }
            fields += parts.size();
            std::string joined;
            for (std::size_t k = 0; k < parts.size(); ++k) {
                if (k) joined += ';';
                joined.append(parts[k]);
            }
            mix = mix * 31 + Fnv(joined);
        }
        std::string replaced = Replace(text, "item", "thing");
        mix ^= Fnv(replaced) + round;
        bytes += replaced.size();
    }
    std::printf("%llu\n%llu\n%llu\n", static_cast<unsigned long long>(fields), static_cast<unsigned long long>(bytes),
                static_cast<unsigned long long>(mix));
    return 0;
}
