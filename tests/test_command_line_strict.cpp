// okay::CommandLine's number getters (engine/src/Core/CommandLine.cpp): a value with a NUL byte inside. The number used
// to be read with strtol/strtod and accepted when they stopped at a NUL (`*end == '\0'`), so "5\0x" counted as 5 and the
// rest was ignored; now the whole value must be the number. Found by the OkayScript port's comparison
// (tests/okayscript_compare/interop/command_line_compare.cpp, design note 87). Also ordinary values, so the fix changed
// nothing else. Our own code.
#include "test_framework.hpp"
#include "okay/Core/CommandLine.hpp"
#include <string>
#include <vector>

int main() {
    RUN_SUITE("command_line_strict");
    okay::CommandLine cl;
    cl.Value("width", "N").Value("scale", "X").Value("good", "N").Value("half", "X");
    CHECK(cl.Parse(std::vector<std::string>{"--width=" + std::string("5\0x", 3), "--scale=" + std::string("2.5\0", 4),
                                            "--good=12", "--half=0.5"}));
    CHECK(cl.GetInt("width", 7) == 7);
    CHECK(cl.GetFloat("scale", 1.0f) == 1.0f);
    int w = 3;
    CHECK(!cl.TryGetInt("width", 0, 100, w) && w == 3);
    float s = 0.25f;
    CHECK(!cl.TryGetFloat("scale", 0.0f, 10.0f, s) && s == 0.25f);
    // ordinary values still read
    CHECK(cl.GetInt("good", 7) == 12);
    CHECK(cl.GetFloat("half", 1.0f) == 0.5f);
    int g = 0;
    CHECK(cl.TryGetInt("good", 0, 100, g) && g == 12);
    TEST_MAIN_RESULT();
}
