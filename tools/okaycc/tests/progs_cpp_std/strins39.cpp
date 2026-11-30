// std::string::insert(p, n, c) with p an iterator ([string.insert]), beside insert(pos, n, c) with
// a position 0.
#include <cstdio>
#include <string>
int main() {
    std::string s = "7";
    s.insert(s.begin(), 2, ' ');
    std::string t = "ab";
    std::string::iterator at = t.insert(t.begin() + 1, 3, '-');
    std::string u = "x";
    u.insert(0, 2, '0');
    u.insert(u.end(), 1, '!');
    std::printf("[%s] [%s] %d [%s]\n", s.c_str(), t.c_str(), (int)(at - t.begin()), u.c_str());
    return 0;
}
