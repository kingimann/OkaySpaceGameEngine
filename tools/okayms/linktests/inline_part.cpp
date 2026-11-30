// The second object of link_inline_static (Round 36): it uses the inline functions of inline_shared.hpp, whose static
// locals are the same objects as the main file's.
// A lambda before the header (Round 37): this file numbers its lambdas differently from the main file, so the lambda
// in LambdaTicks() is not found by a per-file lambda number.
static int EarlyLambda() {
    auto one = [] { return 1; };
    return one();
}
#include "inline_shared.hpp"

int Declared::count = 10;
int Declared::table[4] = {1, 2, 3, 4};
std::string Declared::label = "declared";
const char* const Declared::kName = "decl";

namespace part {
int AddFromPart(const char* name) {
    Registry::Names().push_back(name);
    ++Registry::Made();
    return static_cast<int>(Registry::Names().size());
}
int CounterFromPart() { return ++Counter(); }
int InlineVarsFromPart() {
    g_inlineCount += 10;
    g_scale = 2.5f;
    g_label = "part";
    Settings::visible = false;
    Settings::levels[2] = 30;
    return LambdaTicks() + EarlyLambda() - 1;
}
std::string GreetingFromPart() {
    Greeting() += "!";
    return Greeting();
}
// Round 41: the out-of-class inline static members are the main file's objects.
int LogLikeFromPart() {
    LogLike::level += 4;
    LogLike::tag += "-part";
    return LogLike::level;
}
// Round 42: the one definition of Declared's members; PerType<int>'s members and MakeBox are the main file's too.
int DeclaredFromPart() {
    Declared::count += 5;
    Declared::table[3] = 44;
    Declared::label += "-part";
    PerType<int>::seen += 1;
    PerType<int>::zero += 2;
    return Declared::count + MakeBox(4).v;
}
// Round 38: the startup values were made once, by whichever file started first.
int StartupFromPart() {
    g_text += "+part";
    g_tracked.name += "-p";
    Palette::name += "!";
    SharedTracked().id += 1;
    return g_started + StartCalls() + Palette::Default.hue;
}
}  // namespace part
