// std::char_traits<char>::find, copy, move, assign ([char.traits.require])
#include <cstdio>
#include <string>
int main() {
    const char *set = "/?#";
    using T = std::char_traits<char>;
    const char *hit = T::find(set, T::length(set), '?');
    std::printf("%d %d\n", hit ? (int)(hit - set) : -1, T::find(set, 3, 'x') == nullptr ? 1 : 0);
    char buf[16] = "abcdefgh";
    T::move(buf + 2, buf, 4);
    std::printf("%s\n", buf);
    T::copy(buf, "XY", 2);
    T::assign(buf + 6, 2, 'z');
    char c = 'q';
    T::assign(c, 'r');
    std::printf("%s %c\n", buf, c);
    return 0;
}
