// std::string::assign from an iterator range and from a string_view ([string.assign] p13 and
// p9): expanded.assign(src, at) with two const char * (Render/GLRendererShaders.cpp),
// text.assign(istreambuf_iterator, istreambuf_iterator) (Browser/Profile.cpp), and operator=(string_view).
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
int main() {
    const char* src = "abc SKIN\nrest";
    const char* at = std::strstr(src, "SKIN\n");
    std::string a = "old";
    a.assign(src, at);
    std::printf("[%s]\n", a.c_str());
    std::vector<char> v{'x', 'y', 'z'};
    a.assign(v.begin(), v.end());
    std::printf("[%s]\n", a.c_str());
    std::string_view sv = "view text";
    a.assign(sv);
    std::printf("[%s] %zu\n", a.c_str(), a.size());
    a.assign(a.c_str() + 5, a.c_str() + 9);  // a range inside the string itself
    std::printf("[%s]\n", a.c_str());
    a.assign(3, '-');
    std::printf("[%s]\n", a.c_str());
    // operator=(string_view) ([string.cons] p30): b.name = tk[1] with a vector<string_view> tk
    // (Render/SmdReader.cpp).
    std::vector<std::string_view> tk{"a", "bone1"};
    std::string name;
    name = tk[1];
    std::printf("[%s]\n", name.c_str());
    return 0;
}
