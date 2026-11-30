// Link-and-run test of inline functions' static locals across two objects (Round 36, [dcl.inline] 6), and of inline
// variables and a lambda's static local in an inline function (Round 37): the main file and
// inline_part.cpp both use Registry::Names(), Registry::Made(), Counter() and Greeting() from inline_shared.hpp, and see
// one object each, and static members declared in a class and defined in one file only (Round 42). Before Round 36
// okay-cl gave every object its own copy (an internal symbol), so the part's additions
// were not seen here. Built by okay-cl (/O0 /O1 /O2) and by MinGW g++, run under Wine; the printed text must agree.
#include "mini.hpp"
#include "inline_shared.hpp"

int main() {
    RUN_SUITE("inline_static");
    Registry::Names().push_back("main");
    const int n = part::AddFromPart("part");
    CHECK(n == 2);
    CHECK(Registry::Names().size() == 2);
    CHECK(Registry::Names().size() == 2 && Registry::Names()[1] == "part");
    CHECK(Registry::Made() == 101);
    ++Counter();
    const int c = part::CounterFromPart();
    CHECK(c == 2 && Counter() == 2);
    const std::string g = part::GreetingFromPart();
    CHECK(g == "hello there!");
    Greeting() += "?";
    CHECK(Greeting() == "hello there!?");
    CHECK(part::GreetingFromPart() == "hello there!?!");
    // Round 37: inline variables and a lambda's static local in an inline function, changed by the part.
    CHECK(LambdaTicks() == 1);
    const int ticks = part::InlineVarsFromPart();
    CHECK(ticks == 2);
    CHECK(g_inlineCount == 15 && part::g_scale == 2.5f && !Settings::visible && Settings::levels[2] == 30);
    CHECK(part::g_label[0] == 'p');
    // Round 38: one startup value, one constructed object, one destructor call at the end for each.
    CHECK(g_started == 41);
    CHECK(SharedTracked().id == 9);
    const int started = part::StartupFromPart();
    CHECK(started == 41 + 5 + 12);
    CHECK(Palette::name == "palette!" && &Palette::Default.hue != nullptr && Palette::Default.hue == 12);
    CHECK(g_text == "start-up+part" && g_tracked.name == "tracked-p" && SharedTracked().id == 10);
    // Round 41: `inline T C::m = v;` outside the class, changed by the part.
    LogLike::level = 5;
    CHECK(part::LogLikeFromPart() == 9);
    CHECK(LogLike::level == 9 && LogLike::tag == "log-part");
    // Round 42: members defined only in the part, a class template's members, an inline function through an alias.
    Declared::count += 1;
    PerType<int>::seen += 10;
    CHECK(part::DeclaredFromPart() == 16 + 8);
    CHECK(Declared::count == 16 && Declared::table[0] == 1 && Declared::table[3] == 44);
    CHECK(Declared::label == "declared-part" && Declared::kName[0] == 'd');
    CHECK(PerType<int>::seen == 18 && PerType<int>::zero == 2 && PerType<char>::seen == 7);
    CHECK(MakeBox(5).v == 10);
    std::printf("declared %d %d %s %s pertype %d %d\n", Declared::count, Declared::table[3], Declared::label.c_str(),
                Declared::kName, PerType<int>::seen, PerType<int>::zero);
    std::printf("loglike %d %s\n", LogLike::level, LogLike::tag.c_str());
    std::printf("startup %d %s %s %d %s\n", g_started, g_text.c_str(), g_tracked.name.c_str(), SharedTracked().id,
                Palette::name.c_str());
    std::printf("names %d counter %d greeting %s\n", (int)Registry::Names().size(), Counter(), Greeting().c_str());
    std::printf("inline vars %d %d %d %s ticks %d\n", g_inlineCount, (int)(part::g_scale * 10), Settings::levels[2],
                part::g_label, LambdaTicks());
    TEST_MAIN_RESULT();
}
