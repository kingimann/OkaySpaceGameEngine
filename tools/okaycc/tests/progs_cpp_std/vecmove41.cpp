// vector::insert(pos, T&&) and emplace(pos, args...) ([vector.modifiers]): a moved-in element keeps
// what it owns. Round 40 had only insert(pos, const T&), whose copy of a class holding a
// std::unique_ptr left the pointer behind, so the element was empty (Browser/Browser.cpp's style
// sheets: every linked sheet was lost).
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
struct Sheet { int n; };
struct Src { std::string url; std::unique_ptr<Sheet> sheet; int depth = 0; };
static void Count(const std::vector<Src>& v) {
    int n = 0;
    for (const Src& s : v) if (s.sheet) ++n;
    std::printf("%d of %d:", n, (int)v.size());
    for (const Src& s : v) std::printf(" %s%s", s.url.c_str(), s.sheet ? "*" : "");
    std::printf("\n");
}
int main() {
    std::vector<Src> v;
    Src a; a.url = "inline"; a.sheet.reset(new Sheet{1});
    v.insert(v.begin(), std::move(a));
    Src l; l.url = "main.css";
    v.insert(v.begin(), std::move(l));
    Count(v);
    v.erase(v.begin());
    Count(v);
    Src m; m.url = "main.css"; m.sheet.reset(new Sheet{2});
    std::vector<Src> imports;
    Src is; is.url = "base.css"; imports.push_back(std::move(is));
    v.insert(v.begin(), std::move(m));
    for (std::size_t k = 0; k < imports.size(); ++k) v.insert(v.begin() + (std::ptrdiff_t)k, std::move(imports[k]));
    Count(v);
    v.emplace(v.begin() + 1, Src{"emplaced", std::unique_ptr<Sheet>(new Sheet{3}), 1});
    Count(v);
    std::printf("%d %d\n", v[1].sheet->n, v[2].sheet->n);
    return 0;
}
