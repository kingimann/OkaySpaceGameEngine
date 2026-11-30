// Round 42: a hexadecimal escape takes every hex digit that follows ([lex.ccon] p7), so "\xA8ce"
// is one escape of value 0xA8CE; for a narrow string its value is implementation-defined (p8) and
// okay-cc keeps the low byte, as g++ does (with a warning). Round 41 stopped with "escape does not
// fit in a character" (tests/test_dxf_reader.cpp's "pi\xC3\xA8ce.dxf").
#include <cstdio>
#include <string>
int main() {
    std::string a = "m\xC3\xBCller";
    std::string b = "pi\xC3\xA8ce.dxf";
    for (unsigned char c : a) std::printf("%d ", c);
    std::printf("| ");
    for (unsigned char c : b) std::printf("%d ", c);
    std::printf("\n");
    return 0;
}
