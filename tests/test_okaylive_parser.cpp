// OkayLive round 1: the chat command parser and the text helpers (okay/Stream/StreamCommands.hpp, StreamText.hpp).
// Written for this engine; the folded code points were checked against the Unicode code charts by hand.
#include "test_framework.hpp"
#include "okay/Core/Utf8.hpp"
#include "okay/Stream/StreamCommands.hpp"
#include "okay/Stream/StreamText.hpp"
#include <string>
#include <vector>

using namespace okay::stream;

namespace {
std::string U8(char32_t cp) { std::string s; okay::utf8::Append(s, cp); return s; }
} // namespace

int main() {
    RUN_SUITE("okaylive parser: prefix, words, case");
    {
        ParsedCommand c = ParseCommand("!vote 2 now");
        CHECK(c.isCommand && c.name == "vote" && c.args == std::vector<std::string>({"2", "now"}) && c.argText == "2 now");
        c = ParseCommand("!JUMP");
        CHECK(c.isCommand && c.name == "jump" && c.args.empty() && c.argText.empty());
        c = ParseCommand("   !Jump   High   ");
        CHECK(c.isCommand && c.name == "jump" && c.args == std::vector<std::string>({"High"}) && c.argText == "High");
        CHECK(!ParseCommand("jump").isCommand);
        CHECK(!ParseCommand("hello !jump").isCommand);   // the prefix must start the message
        CHECK(!ParseCommand("! jump").isCommand);
        CHECK(!ParseCommand("!").isCommand);
        CHECK(!ParseCommand("").isCommand);
        CHECK(!ParseCommand("     ").isCommand);
        CHECK(ParseCommand("!!").isCommand && ParseCommand("!!").name == "!");   // "!" is a name after the prefix

        ParseOptions o;
        o.prefix = "?";
        CHECK(ParseCommand("?help me", o).name == "help");
        CHECK(!ParseCommand("!help", o).isCommand);
        o.prefix = "!!";
        CHECK(ParseCommand("!!boss", o).name == "boss");
        CHECK(!ParseCommand("!boss", o).isCommand);
        o.prefix = "";
        CHECK(!ParseCommand("boss", o).isCommand);   // an empty prefix turns commands off, not on for every message
    }

    RUN_SUITE("okaylive parser: quotes");
    {
        ParsedCommand c = ParseCommand("!say \"hello world\" x");
        CHECK(c.args == std::vector<std::string>({"hello world", "x"}));
        CHECK(c.argText == "\"hello world\" x");
        c = ParseCommand("!say \"open quote runs on");
        CHECK(c.args == std::vector<std::string>({"open quote runs on"}));
        c = ParseCommand("!say \"\" b");
        CHECK(c.args == std::vector<std::string>({"", "b"}));
        c = ParseCommand("!say a\"b c");   // a quote inside a word is just a character
        CHECK(c.args == std::vector<std::string>({"a\"b", "c"}));
    }

    RUN_SUITE("okaylive parser: control characters, unicode");
    {
        ParsedCommand c = ParseCommand("!jump\tnow\nplease");
        CHECK(c.name == "jump" && c.args == std::vector<std::string>({"now", "please"}));
        c = ParseCommand(std::string("!jump\0x", 7));
        CHECK(c.name == "jump" && c.args == std::vector<std::string>({"x"}));
        c = ParseCommand("!jump " + U8(0x202E) + "evil");   // a bidi override cannot flip what is drawn
        CHECK(c.args == std::vector<std::string>({"evil"}));
        // Non-ASCII names fold: Greek, Cyrillic, Latin-1, full-width.
        CHECK(ParseCommand("!" + U8(0x0391) + U8(0x0392)).name == U8(0x03B1) + U8(0x03B2));
        CHECK(ParseCommand("!" + U8(0x041F) + U8(0x0420) + U8(0x0418)).name == U8(0x043F) + U8(0x0440) + U8(0x0438));
        CHECK(ParseCommand("!CAF" + U8(0x00C9)).name == "caf" + U8(0x00E9));
        CHECK(ParseCommand(U8(0xFF01) + std::string("jump")).isCommand == false);   // a full-width '!' is not the prefix
        CHECK(ParseCommand("!" + U8(0xFF2A) + U8(0xFF35) + U8(0xFF2D) + U8(0xFF30)).name == "jump");
        // Arguments keep their case and their characters.
        c = ParseCommand("!name " + U8(0x00C9) + "lodie " + U8(0x1F600));
        CHECK(c.args.size() == 2 && c.args[0] == U8(0x00C9) + "lodie" && c.args[1] == U8(0x1F600));
        // Bad UTF-8 never reaches the game.
        c = ParseCommand(std::string("!jump \xC3\x28 \xFF"));
        CHECK(c.isCommand && okay::utf8::IsValid(c.argText));
        for (auto& a : c.args) CHECK(okay::utf8::IsValid(a));
        // A non-breaking space is not a word break (kept simple; only ASCII spaces split).
        c = ParseCommand("!a" + U8(0x00A0) + "b");
        CHECK(c.name == "a" + U8(0x00A0) + "b");
    }

    RUN_SUITE("okaylive parser: long input caps");
    {
        ParseOptions o;
        std::string longName = "!" + std::string(33, 'n');
        CHECK(!ParseCommand(longName, o).isCommand);
        CHECK(ParseCommand("!" + std::string(32, 'n'), o).isCommand);
        std::string many = "!roll";
        for (int i = 0; i < 100; ++i) many += " a" + std::to_string(i);
        ParsedCommand c = ParseCommand(many, o);
        CHECK(c.args.size() == o.maxArgs && c.args.back() == "a15");
        c = ParseCommand("!say " + std::string(300, 'x'), o);
        CHECK(c.args.size() == 1 && c.args[0].size() == o.maxArgBytes);
        c = ParseCommand("!say " + std::string(10000, 'y'), o);
        CHECK(c.argText.size() == o.maxInputBytes - 5);   // the whole message was cut to 500 bytes first
        // Cutting never splits a character.
        std::string emoji;
        for (int i = 0; i < 400; ++i) emoji += U8(0x1F600);
        c = ParseCommand("!e " + emoji, o);
        CHECK(okay::utf8::IsValid(c.argText) && c.argText.size() <= 497 && c.argText.size() % 4 == 0);
        CHECK(okay::utf8::IsValid(c.args[0]) && c.args[0].size() == 100);
        o.maxInputBytes = 3;
        CHECK(!ParseCommand("!jump", o).isCommand || ParseCommand("!jump", o).name == "ju");
    }

    RUN_SUITE("okaylive text: sanitize, names, folding");
    {
        CHECK(SanitizeText("a\x01" "b\x7F" "c", 100) == "a b c");
        CHECK(SanitizeText("abcdef", 3) == "abc");
        CHECK(SanitizeText(U8(0x00E9) + U8(0x00E9), 3) == U8(0x00E9));   // never half a character
        CHECK(SanitizeText(std::string("\xC2\x85", 2), 10) == " ");          // C1 control (NEL)
        CHECK(SafeDisplayName("  Bob  ") == "Bob");
        CHECK(SafeDisplayName("") == "viewer");
        CHECK(SafeDisplayName("\t\n ") == "viewer");
        CHECK(SafeDisplayName(std::string(100, 'z')).size() == 25);
        std::string longUnicode;
        for (int i = 0; i < 40; ++i) longUnicode += U8(0x00E9);
        CHECK(okay::utf8::Length(SafeDisplayName(longUnicode)) == 25);
        CHECK(SafeDisplayName("Ev" + U8(0x202E) + "il") == "Ev il");
        CHECK(FoldCase("HeLLo World") == "hello world");
        CHECK(FoldCodePoint(0x00D7) == 0x00D7);   // the multiplication sign is not a letter
        CHECK(FoldCodePoint(0x00DE) == 0x00FE);
        CHECK(FoldCodePoint(0x00DF) == 0x00DF);   // sharp s stays (its fold is two letters: not simple)
        CHECK(FoldCodePoint(0x03A2) == 0x03A2);   // the empty Greek slot
        CHECK(FoldCodePoint(0x03A9) == 0x03C9);
        CHECK(FoldCodePoint(0x0401) == 0x0451);   // Ё -> ё
        CHECK(FoldCodePoint(0x042F) == 0x044F);   // Я -> я
        CHECK(FoldCodePoint(0xFF21) == U'a');     // full-width A -> a
        CHECK(FoldCodePoint(0xFF10) == U'0');
        CHECK(FoldCodePoint(0x0430) == 0x0430);   // Cyrillic small а is not folded to Latin a (look-alikes stay)
        CHECK(FoldCase(std::string("\xFF", 1)) == U8(0xFFFD));
    }
    TEST_MAIN_RESULT();
}
