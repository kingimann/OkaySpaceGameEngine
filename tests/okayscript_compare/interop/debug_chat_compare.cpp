// The AI chat's text model (engine/src/Automation/Chat.cpp: okay::automation::chat) against the OkayScript port
// (okayscript/engine/debug/chat.okay through chat_c.okay, compiled with `okayscript build --emit obj` and linked here).
// Server-sent event streams (event, data, comments, other fields, CR, LF and CRLF endings, a CRLF split between chunks,
// no blank line at the end) cut into random chunks and fed to both parsers; token tallies with repeated message ids and
// a final total; prices; titles from questions (long, UTF-8, blank lines, spaces); Markdown replies made of headings,
// lists, numbered items, quotes, rules, fenced code (closed and still open), paragraphs and inline code, bold, italic,
// escapes and snake_case, damaged now and then, through ParseInline, ParseMarkdown and CodeBlocks; tool groups;
// settings texts (good, damaged, numbers out of range, nan, hexadecimal, NUL bytes) loaded one after another, with the
// saved text, the floats' bits, the prompt addendum and ToolAllowed; Grouped and UsageLine. Every answer: the same text.
// Our own code.
#include "c_abi.hpp"

#include "okay/Automation/Chat.hpp"
#include "../../../engine/src/Automation/Chat.cpp"

#include "compare_util.hpp"

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_debug_chat_sse_new();
OKAY_C void okay_debug_chat_sse_free(uint64_t h);
OKAY_C void okay_debug_chat_sse_feed(uint64_t h, const uint8_t* c, uint64_t nc);
OKAY_C void okay_debug_chat_sse_finish(uint64_t h);
OKAY_C uint64_t okay_debug_chat_sse_take(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_tally_new();
OKAY_C void okay_debug_chat_tally_free(uint64_t h);
OKAY_C void okay_debug_chat_tally_add(uint64_t h, const uint8_t* id, uint64_t nid, int64_t in, int64_t cw, int64_t cr, int64_t out);
OKAY_C void okay_debug_chat_tally_total(uint64_t h, int64_t in, int64_t cw, int64_t cr, int64_t out);
OKAY_C uint64_t okay_debug_chat_tally_get(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C double okay_debug_chat_cost(int64_t in, int64_t cw, int64_t cr, int64_t out, double inPrice, double outPrice);
OKAY_C uint64_t okay_debug_chat_title(const uint8_t* t, uint64_t nt, uint64_t maxChars, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_inline(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_markdown(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_code_blocks(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint32_t okay_debug_chat_tool_group(const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_debug_chat_tool_group_name(uint32_t g, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_settings_new();
OKAY_C void okay_debug_chat_settings_free(uint64_t h);
OKAY_C void okay_debug_chat_settings_load(uint64_t h, const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_debug_chat_settings_text(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C bool okay_debug_chat_tool_allowed(uint64_t h, const uint8_t* t, uint64_t nt, bool mutates);
OKAY_C uint64_t okay_debug_chat_grouped(int64_t n, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_usage_line(int64_t in, int64_t cw, int64_t cr, int64_t out, bool onPlan, double cost,
                                           uint8_t* o, uint64_t room);
}

namespace {

namespace chat = okay::automation::chat;

std::string EventsText(const std::vector<chat::SseEvent>& es) {
    std::string s;
    for (const auto& e : es) s += e.event + "\x1f" + e.data + "\x1e";
    return s;
}
void SpansText(std::string& s, const std::vector<chat::Span>& spans) {
    for (const auto& p : spans) {
        s += p.text + "\x1f";
        s += p.bold ? "b" : "-";
        s += p.italic ? "i" : "-";
        s += p.code ? "c" : "-";
        s += '\x1d';
    }
}
std::string BlocksText(const std::vector<chat::MdBlock>& bs) {
    std::string s;
    for (const auto& b : bs) {
        s += std::to_string((int)b.kind) + "\x1f" + std::to_string(b.level) + "\x1f" + b.marker + "\x1f" + b.lang + "\x1f" + b.text +
             "\x1f" + (b.open ? "open" : "-") + "\x1f";
        SpansText(s, b.spans);
        s += '\x1e';
    }
    return s;
}
std::string HexF(float v) {
    uint32_t b;
    std::memcpy(&b, &v, 4);
    char t[12];
    std::snprintf(t, sizeof t, "%08" PRIx32, b);
    return t;
}
std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}

// ---- inputs

std::string SseStream(InputRandom& r) {
    std::string s;
    const uint32_t events = r.Below(8);
    for (uint32_t e = 0; e < events; ++e) {
        const uint32_t lines = 1 + r.Below(4);
        for (uint32_t l = 0; l < lines; ++l) {
            const uint32_t k = r.Below(10);
            if (k < 3) s += Pick(r, {"event: message_start", "event:content_block_delta", "event", "event: ping"});
            else if (k < 7) s += Pick(r, {"data: {\"type\":\"ping\"}", "data:x", "data", "data:  two spaces", "data: [DONE]", "data:"});
            else if (k == 7) s += Pick(r, {": keep-alive", ":", "id: 7", "retry: 100"});
            else s += Pick(r, {"junk", "Event: x", "data :y", "dat\xc3\xa9: z"});
            s += Pick(r, {"\n", "\n", "\r\n", "\r"});
        }
        s += Pick(r, {"\n", "\r\n", "\r", ""});
    }
    if (r.Below(6) == 0) s = DamagedText(r, s, "\r\n: dataevent", 14, true);
    return s;
}

std::string InlineText(InputRandom& r) {
    std::string s;
    const uint32_t n = r.Below(10);
    for (uint32_t i = 0; i < n; ++i)
        s += Pick(r, {"word", " ", "**", "*", "__", "_", "`", "``", "` code `", "snake_case", "2 * 3", "\\*", "\\a", "\\`", "x",
                      "**bold**", "*it*", "_it_", "a_b_c", "\xc3\xa9", "\t"});
    if (r.Below(8) == 0) s = DamagedText(r, s, "*_`\\ ab", 7, true);
    return s;
}
std::string MarkdownText(InputRandom& r) {
    std::string s;
    const uint32_t lines = r.Below(14);
    for (uint32_t i = 0; i < lines; ++i) {
        const uint32_t k = r.Below(16);
        if (k == 0) {
            s += Pick(r, {"# ", "## ", "###### ", "####### ", "#", "#x ", "  ## "});
            s += InlineText(r);
            s += Pick(r, {"", " ##", "#"});
        } else if (k == 1) {
            s += Pick(r, {"- ", "* ", "+ ", "  - ", "\t* ", "    + ", "-x"});
            s += InlineText(r);
        } else if (k == 2) {
            s += Pick(r, {"1. ", "12) ", "1234567890. ", "3.", "  2. ", "9)x"});
            s += InlineText(r);
        } else if (k == 3) {
            s += Pick(r, {"> ", ">", ">> "});
            s += InlineText(r);
        }
        else if (k == 4) s += Pick(r, {"---", "***", "___", "- - -", "-- -x", "--", "*\t*\t*", "___ "});
        else if (k == 5) s += Pick(r, {"```", "```lua", "~~~ js extra", "  ```", "````", "``` x", "~~~"});
        else if (k == 6) s += "";
        else s += InlineText(r);
        s += Pick(r, {"\n", "\n", "\r\n"});
    }
    if (r.Below(8) == 0) s = DamagedText(r, s, "#->`*_ \n1.~", 11, true);
    return s;
}
std::string TitleText(InputRandom& r) {
    std::string s;
    const uint32_t n = r.Below(14);
    for (uint32_t i = 0; i < n; ++i) s += Pick(r, {"make", " ", "a", "small", "arena", "\n", "\r\n", "  ", "\xc3\xa9t\xc3\xa9", "\xe2\x82\xac",
                                                  "verylongwordwithoutanyspaces", "with", "four", "pillars"});
    return s;
}
std::string NumberText(InputRandom& r) {
    return Pick(r, {"0", "1", "2", "3", "-1", "0.5", "0.755", "1.6", "0.8", "0.79", "1.61", "nan", "-nan", "inf", "-inf", "0x1p-1",
                    " 0.25", "1e400", "abc", "", "1.0x", "127", "128", "64", "5", "  12", "0.333333", "\t0.7", "0.12345",
                    "0.9"});
}
std::string SettingsText(InputRandom& r) {
    std::string s;
    const uint32_t n = r.Below(12);
    for (uint32_t i = 0; i < n; ++i) {
        const std::string key = Pick(r, {"style", "instructions", "use_temperature", "temperature", "font_scale", "enter_sends",
                                         "save_history", "show_steps", "show_usage", "show_times", "tool_mode", "tool_groups",
                                         "effort", "stream", "tool_search", "unknown", "", " style"});
        std::string value;
        const uint32_t k = r.Below(4);
        if (key == "instructions" || key == "effort")
            value = Pick(r, {"low", "medium", "high", "xhigh", "max", "MAX", "be brief\\nplease", "a\\\\b", "", "x\\", "\\nlow"});
        else if (key == "tool_mode")
            value = Pick(r, {"chat", "look", "change", "", "Chat"});
        else if (k == 0)
            value = Pick(r, {"1", "0", "true", "", " 1"});
        else if (r.Below(20) == 0)
            value = std::string("1\0" "5", 3);   // a NUL byte: strtod stops there
        else
            value = NumberText(r);
        s += key + "=" + value + Pick(r, {"\n", "\r\n", "\n", "=\n"});
    }
    if (r.Below(6) == 0) s = DamagedText(r, s, "=\n1._ ", 6, true);
    return s;
}

}  // namespace

int main() {
    InputRandom rnd(0xc4a7ULL);
    int compared = 0, bad = 0;
    auto Check = [&](const std::string& a, const std::string& b, const char* what, int i) {
        ++compared;
        if (!SameTextShown(a, b, what, i)) ++bad;
    };

    // ---- server-sent events
    long long events = 0;
    for (int i = 0; i < 20000; ++i) {
        const std::string s = SseStream(rnd);
        chat::SseParser p;
        const uint64_t h = okay_debug_chat_sse_new();
        std::vector<chat::SseEvent> got;
        std::string a, b;
        size_t at = 0;
        while (at < s.size()) {
            const size_t n = std::min<size_t>(s.size() - at, 1 + rnd.Below(12));
            const std::string piece = s.substr(at, n);
            got.clear();
            p.Feed(piece, got);
            a += EventsText(got) + "|";
            okay_debug_chat_sse_feed(h, CBytes(piece), piece.size());
            b += CBufferText([&](uint8_t* o, uint64_t m) { return okay_debug_chat_sse_take(h, o, m); }) + "|";
            events += (long long)got.size();
            at += n;
        }
        got.clear();
        p.Finish(got);
        a += EventsText(got);
        okay_debug_chat_sse_finish(h);
        b += CBufferText([&](uint8_t* o, uint64_t m) { return okay_debug_chat_sse_take(h, o, m); });
        Check(a, b, "events", i);
        okay_debug_chat_sse_free(h);
    }
    ReportCount("event streams", compared, bad);
    std::printf("events: %lld\n", events);

    // ---- token counts, prices, Grouped, UsageLine
    compared = bad = 0;
    for (int i = 0; i < 4000; ++i) {
        chat::UsageTally t;
        const uint64_t h = okay_debug_chat_tally_new();
        const uint32_t n = rnd.Below(8);
        for (uint32_t k = 0; k < n; ++k) {
            const std::string id = Pick(rnd, {"", "msg_1", "msg_2", "msg_3"});
            chat::Usage u;
            u.input = rnd.Below(100000);
            u.cacheWrite = rnd.Below(3) == 0 ? rnd.Below(50000) : 0;
            u.cacheRead = rnd.Below(3) == 0 ? rnd.Below(500000) : 0;
            u.output = rnd.Below(20000);
            if (rnd.Below(20) == 0) {
                t.SetTotal(u);
                okay_debug_chat_tally_total(h, u.input, u.cacheWrite, u.cacheRead, u.output);
            } else {
                t.AddMessage(id, u);
                okay_debug_chat_tally_add(h, CBytes(id), id.size(), u.input, u.cacheWrite, u.cacheRead, u.output);
            }
        }
        const chat::Usage g = t.Get();
        Check(std::to_string(g.input) + " " + std::to_string(g.cacheWrite) + " " + std::to_string(g.cacheRead) + " " +
                  std::to_string(g.output) + " " + std::to_string(g.AllInput()) + " " + std::to_string(g.Total()),
              CBufferText([&](uint8_t* o, uint64_t m) { return okay_debug_chat_tally_get(h, o, m); }), "tally", i);
        static const double prices[] = {0.0, 1.0, 3.0, 15.0, 0.8, 75.0, 5.0};
        const double inP = prices[rnd.Below(7)];
        const double outP = prices[rnd.Below(7)];
        const double c1 = chat::CostUsd(g, inP, outP);
        const double c2 = okay_debug_chat_cost(g.input, g.cacheWrite, g.cacheRead, g.output, inP, outP);
        uint64_t b1, b2;
        std::memcpy(&b1, &c1, 8);
        std::memcpy(&b2, &c2, 8);
        Check(std::to_string(b1), std::to_string(b2), "cost", i);
        chat::Message m;
        m.usage = g;
        m.onPlan = rnd.Below(4) == 0;
        const uint32_t ck = rnd.Below(6);
        m.costUsd = ck == 0 ? 0.0 : ck == 1 ? std::numeric_limits<double>::quiet_NaN() : ck == 2 ? 0.0005 : c1;
        if (rnd.Below(10) == 0) m.usage = chat::Usage{};
        Check(chat::UsageLine(m), CBufferText([&](uint8_t* o, uint64_t k) {
                  return okay_debug_chat_usage_line(m.usage.input, m.usage.cacheWrite, m.usage.cacheRead, m.usage.output, m.onPlan,
                                                    m.costUsd, o, k);
              }), "usage line", i);
        okay_debug_chat_tally_free(h);
    }
    for (int i = 0; i < 20000; ++i) {
        const uint32_t shift = rnd.Below(63);
        long long n = (long long)(rnd.Next() >> (shift + 1));
        if (rnd.Below(2) == 0) n = -n;
        Check(chat::Grouped(n), CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_grouped(n, o, k); }), "grouped", i);
    }
    ReportCount("tokens, prices and usage lines", compared, bad);

    // ---- titles
    compared = bad = 0;
    for (int i = 0; i < 30000; ++i) {
        const std::string t = TitleText(rnd);
        const size_t mx = rnd.Below(3) == 0 ? rnd.Below(20) : 48;
        Check(chat::TitleFrom(t, mx), CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_title(CBytes(t), t.size(), mx, o, k); }),
              "title", i);
    }
    ReportCount("titles", compared, bad);

    // ---- Markdown
    compared = bad = 0;
    long long blocks = 0, codeBlocks = 0;
    for (int i = 0; i < 40000; ++i) {
        const std::string t = InlineText(rnd);
        std::string a;
        SpansText(a, chat::ParseInline(t));
        Check(a, CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_inline(CBytes(t), t.size(), o, k); }), "inline", i);
    }
    for (int i = 0; i < 30000; ++i) {
        const std::string t = MarkdownText(rnd);
        const auto bs = chat::ParseMarkdown(t);
        blocks += (long long)bs.size();
        Check(BlocksText(bs), CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_markdown(CBytes(t), t.size(), o, k); }),
              "markdown", i);
        std::string a;
        for (const std::string& c : chat::CodeBlocks(t)) { a += c + "\x1e"; ++codeBlocks; }
        Check(a, CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_code_blocks(CBytes(t), t.size(), o, k); }), "code",
              i);
    }
    ReportCount("markdown", compared, bad);
    std::printf("blocks: %lld, code blocks: %lld\n", blocks, codeBlocks);

    // ---- tool groups and settings
    compared = bad = 0;
    static const char* commands[] = {"scene.create_object", "object", "transform.move", "play.step", "physics.raycast", "anim.play",
                                     "modeling.extrude", "script.run", "vs.add_node", "project.open", "assets.list", "ui.button",
                                     "terrain.raise", "automation.describe", "automation.list", "log.read", "", ".x", "camera.",
                                     "input.map", "Scene.x", "undo"};
    for (const char* c : commands) {
        const std::string s = c;
        const unsigned g = chat::ToolGroupOf(s);
        Check(std::to_string(g) + chat::ToolGroupName(g),
              std::to_string(okay_debug_chat_tool_group(CBytes(s), s.size())) +
                  CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_tool_group_name(g, o, k); }),
              "group", 0);
    }
    for (unsigned g = 0; g < 130; ++g)
        Check(chat::ToolGroupName(g), CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_tool_group_name(g, o, k); }),
              "group name", (int)g);
    for (int i = 0; i < 6000; ++i) {
        chat::ChatSettings s;
        const uint64_t h = okay_debug_chat_settings_new();
        const uint32_t loads = 1 + rnd.Below(3);
        for (uint32_t l = 0; l < loads; ++l) {
            const std::string t = SettingsText(rnd);
            chat::LoadSettingsText(t, s);
            okay_debug_chat_settings_load(h, CBytes(t), t.size());
        }
        Check(chat::SaveSettingsText(s) + HexF(s.temperature) + " " + HexF(s.fontScale) + "\n" + s.PromptAddendum(),
              CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_settings_text(h, o, k); }), "settings", i);
        for (int k = 0; k < 4; ++k) {
            const std::string c = commands[rnd.Below(sizeof commands / sizeof commands[0])];
            const bool mut = rnd.Below(2) == 0;
            Check(std::to_string(s.ToolAllowed(c, mut)), std::to_string(okay_debug_chat_tool_allowed(h, CBytes(c), c.size(), mut)),
                  "allowed", i);
        }
        // the saved text read back into fresh settings gives the same text again
        const std::string saved = chat::SaveSettingsText(s);
        chat::ChatSettings back;
        chat::LoadSettingsText(saved, back);
        const uint64_t h2 = okay_debug_chat_settings_new();
        okay_debug_chat_settings_load(h2, CBytes(saved), saved.size());
        Check(chat::SaveSettingsText(back) + HexF(back.temperature) + " " + HexF(back.fontScale) + "\n" + back.PromptAddendum(),
              CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_settings_text(h2, o, k); }), "settings again", i);
        okay_debug_chat_settings_free(h2);
        okay_debug_chat_settings_free(h);
    }
    ReportCount("tool groups and settings", compared, bad);

    if (TimingWanted()) {
        std::vector<std::string> md;
        InputRandom tr(7);
        for (int i = 0; i < 2000; ++i) md.push_back(MarkdownText(tr));
        const double c = BestSeconds([&] {
            size_t k = 0;
            for (const auto& t : md) k += chat::ParseMarkdown(t).size();
            if (k == 1) std::printf("x");
        });
        const double o = BestSeconds([&] {
            uint8_t one[1];
            for (const auto& t : md) okay_debug_chat_markdown(CBytes(t), t.size(), one, 0);
        });
        TimingLine("markdown", c, o, (double)md.size(), "reply");
    }

    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return DifferTotal() == 0 ? 0 : 1;
}
