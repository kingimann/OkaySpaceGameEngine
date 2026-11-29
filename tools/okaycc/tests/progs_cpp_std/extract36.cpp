// map::extract and insert(node_type&&) ([container.node], [container.insert.return];
// Core/Localization.cpp's StringTable::Rename).
#include <cstdio>
#include <map>
#include <string>
struct Entry { std::string text; int uses = 0; };
int main() {
    std::map<std::string, Entry> m;
    m["old"].text = "hello"; m["old"].uses = 3; m["b"].text = "bee";
    auto node = m.extract("old");
    std::printf("%d %zu\n", (int)node.empty(), m.size());
    node.key() = "new";
    auto r = m.insert(std::move(node));
    std::printf("%d %s %s %d %zu\n", (int)r.inserted, r.position->first.c_str(), m["new"].text.c_str(), m["new"].uses, m.size());
    auto none = m.extract("zzz");
    std::printf("%d %d\n", (int)none.empty(), (int)m.insert(std::move(none)).inserted);
    for (auto& kv : m) std::printf("%s ", kv.first.c_str());
    std::printf("\n");
    return 0;
}
