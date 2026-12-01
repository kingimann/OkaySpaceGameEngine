// Round 42: std::vector<Selector> made while Selector is only declared (a member of PseudoSel, which
// Selector holds through Compound, as in engine/include/okay/Browser/Css.hpp): its push_back's
// "T keep = std::move(v);" is the move constructor, not a copy of the bytes, and the moved-from
// objects are left empty. Round 41 copied the bytes (two Selectors owned one buffer, freed twice).
#include <cstdio>
#include <string>
#include <vector>
struct AttrSel { std::string name, value; char op = 0; bool ci = false; };
struct Selector;
struct PseudoSel { int kind = 0; int a = 0, b = 0; std::vector<Selector> list; std::vector<char> relative; };
struct Compound { std::string tag; std::string id; std::vector<std::string> classes; std::vector<AttrSel> attrs; std::vector<PseudoSel> pseudos; };
struct Selector { std::vector<Compound> parts; std::vector<char> combinators; int specificity = 0; int pseudoElement = 0; bool dynamic = false; };
static Selector Parse(const std::string &s) {
    Selector sel;
    Compound cur;
    for (char c : s) {
        if (c == ' ') { sel.parts.push_back(cur); sel.combinators.push_back(' '); cur = Compound(); continue; }
        if (c == '#') { cur.id = "x"; continue; }
        cur.tag += c;
        AttrSel a; a.name = "n"; a.value = std::string(1, c);
        cur.attrs.push_back(a);
    }
    sel.parts.push_back(std::move(cur));
    return sel;
}
int main() {
    std::vector<Selector> all;
    for (int i = 0; i < 10; ++i) all.push_back(Parse("ab cd #e" + std::to_string(i)));
    Selector copy = all[3];
    Selector moved = std::move(all[4]);
    int n = 0;
    for (auto &s : all) for (auto &p : s.parts) n += (int)p.attrs.size() + (int)p.tag.size();
    std::printf("%d %d %d %s %s\n", n, (int)copy.parts.size(), (int)moved.parts.size(), copy.parts[2].attrs[0].value.c_str(), moved.parts[0].tag.c_str());
    return 0;
}
