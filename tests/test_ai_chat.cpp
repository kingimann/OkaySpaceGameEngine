// The AI chat's model (okay/Automation/Chat.hpp): the server-sent events parser (split chunks, CRLF, multi-line data,
// comments, [DONE]), the Messages API stream put back together (text, tool_use input in pieces, thinking with its
// signature, usage, the error event, bad tool input), token counts that count each request once, chats (new, rename,
// delete, retry, edit, save and load, the text history), the Markdown subset, and the settings file. It also checks that
// a saved chat and the saved settings never contain the API key. Builds from Chat.cpp alone (no engine library). Our own
// test code.
#include "test_framework.hpp"

#include "okay/Automation/Chat.hpp"
#include "okay/Automation/ChatLayout.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace okay::automation::chat;
namespace json = okay::json;
namespace ch = okay::automation::chat;

namespace {

std::string ReadAll(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// A real-looking stream: text, a tool call whose input comes in three pieces, usage, stop.
const char* kStream =
    "event: message_start\r\n"
    "data: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\",\"model\":\"claude-opus-5-5\",\"usage\":{\"input_tokens\":120,\"cache_read_input_tokens\":900,\"output_tokens\":1}}}\r\n"
    "\r\n"
    ": keep-alive comment\n"
    "event: ping\ndata: {\"type\":\"ping\"}\n\n"
    "event: content_block_start\n"
    "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
    "event: content_block_delta\n"
    "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"signature_delta\",\"signature\":\"sig-abc\"}}\n\n"
    "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
    "event: content_block_start\n"
    "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
    "event: content_block_delta\n"
    "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hello, \"}}\n\n"
    "event: content_block_delta\n"
    "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"I will add a cube.\"}}\n\n"
    "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
    "event: content_block_start\n"
    "data: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"object_create\",\"input\":{}}}\n\n"
    "event: content_block_delta\n"
    "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"kind\\\": \\\"cu\"}}\n\n"
    "event: content_block_delta\n"
    "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"be\\\", \\\"position\\\": {\\\"x\\\":0,\"}}\n\n"
    "event: content_block_delta\n"
    "data: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"\\\"y\\\":2,\\\"z\\\":0}}\"}}\n\n"
    "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":2}\n\n"
    "event: message_delta\n"
    "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":42}}\n\n"
    "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";

void TestSse() {
    TEST_STEP("SSE parser");
    {   // the whole stream at once and one byte at a time give the same events
        SseParser a, b;
        std::vector<SseEvent> ea, eb;
        a.Feed(kStream, ea);
        const std::string s = kStream;
        for (char c : s) b.Feed(std::string_view(&c, 1), eb);
        CHECK(ea.size() == 16);
        CHECK(ea.size() == eb.size());
        for (std::size_t i = 0; i < ea.size() && i < eb.size(); ++i) CHECK(ea[i].event == eb[i].event && ea[i].data == eb[i].data);
        CHECK(!ea.empty() && ea[0].event == "message_start");
    }
    {   // multi-line data, a CR split from its LF, a field without a space, an event that ends at the end of the stream
        SseParser p;
        std::vector<SseEvent> ev;
        p.Feed("data: line one\r", ev);
        p.Feed("\ndata:line two\r\n", ev);
        CHECK(ev.size() == 0);
        p.Feed("\r", ev);   // a CR alone ends the (blank) line and dispatches
        CHECK(ev.size() == 1 && ev[0].data == "line one\nline two" && ev[0].event.empty());
        p.Feed("\n", ev);   // its LF is not a second blank line
        CHECK(ev.size() == 1);
        p.Feed("event: last\ndata: [DONE]", ev);
        p.Finish(ev);
        CHECK(ev.size() == 2 && ev[1].event == "last" && ev[1].data == "[DONE]");
        // a blank line with no data dispatches nothing
        p.Feed("event: x\n\n", ev);
        CHECK(ev.size() == 2);
    }
}

void TestAssembler() {
    TEST_STEP("stream assembler");
    SseParser p;
    std::vector<SseEvent> ev;
    StreamAssembler a;
    // Feed in uneven pieces and check the live text grows.
    const std::string s = kStream;
    std::size_t lastLen = 0;
    bool grew = false;
    for (std::size_t i = 0; i < s.size(); i += 37) {
        ev.clear();
        p.Feed(std::string_view(s).substr(i, 37), ev);
        for (const SseEvent& e : ev) a.Take(e);
        if (a.text().size() > lastLen) { if (lastLen) grew = true; lastLen = a.text().size(); }
    }
    CHECK(grew);
    CHECK(a.done() && !a.failed());
    CHECK(a.text() == "Hello, I will add a cube.");
    const json::Value m = a.Message();
    const json::Value* content = m.Get("content");
    CHECK(content && content->array.size() == 3);
    if (content && content->array.size() == 3) {
        CHECK(content->array[0].Get("type")->string == "thinking" && content->array[0].Get("signature")->string == "sig-abc");
        CHECK(content->array[1].Get("text")->string == "Hello, I will add a cube.");
        const json::Value& tu = content->array[2];
        CHECK(tu.Get("id")->string == "toolu_1" && tu.Get("name")->string == "object_create");
        const json::Value* in = tu.Get("input");
        CHECK(in && in->Get("kind") && in->Get("kind")->string == "cube" && in->Get("position")->Get("y")->number == 2);
    }
    CHECK(m.Get("stop_reason")->string == "tool_use");
    CHECK(a.inputTokens() == 1020 && a.outputTokens() == 42);
    CHECK(a.badToolInputs().empty());

    {   // the error event (overloaded mid-stream)
        StreamAssembler e;
        e.Take({"error", "{\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}"});
        CHECK(e.failed() && e.error() == "overloaded_error: Overloaded");
    }
    {   // a tool input cut off (max_tokens): reported, and given an empty input
        StreamAssembler e;
        e.Take({"", "{\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"tool_use\",\"id\":\"t9\",\"name\":\"x\",\"input\":{}}}"});
        e.Take({"", "{\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"a\\\": \\\"unfinished\"}}"});
        e.Take({"", "{\"type\":\"content_block_stop\",\"index\":0}"});
        CHECK(e.badToolInputs().size() == 1 && e.badToolInputs()[0] == "t9");
        CHECK(e.Message().Get("content")->array[0].Get("input")->IsObject());
    }
    {   // OpenAI-style end marker and garbage lines are harmless
        StreamAssembler e;
        e.Take({"", "not json"});
        e.Take({"", "[DONE]"});
        CHECK(e.done() && !e.failed());
    }
}

void TestUsage() {
    TEST_STEP("usage tally");
    UsageTally t;
    Usage u;
    u.input = 10; u.cacheRead = 60000; u.output = 5;
    // Claude Code repeats a message's usage on each of its blocks: counted once.
    t.AddMessage("msg_a", u);
    t.AddMessage("msg_a", u);
    Usage u2 = u;
    u2.output = 50;
    t.AddMessage("msg_a", u2);
    CHECK(t.Get().cacheRead == 60000 && t.Get().output == 50);
    t.AddMessage("msg_b", u);
    CHECK(t.Get().cacheRead == 120000);
    Usage total;
    total.input = 20; total.cacheRead = 100000; total.output = 70;
    t.SetTotal(total);
    CHECK(t.Get().Total() == 100090);
    // Cached reads cost a tenth.
    CHECK_NEAR(CostUsd(total, 4.0, 20.0), (20 * 4.0 + 100000 * 0.4 + 70 * 20.0) / 1e6, 1e-12);
    json::Value obj;
    CHECK(json::Parse("{\"input_tokens\":3,\"cache_creation_input_tokens\":4,\"cache_read_input_tokens\":5,\"output_tokens\":6}", obj));
    const Usage f = Usage::From(&obj);
    CHECK(f.input == 3 && f.cacheWrite == 4 && f.cacheRead == 5 && f.output == 6 && f.AllInput() == 12);
}

void TestChats(const std::filesystem::path& dir) {
    TEST_STEP("chats");
    const std::string fakeKey = "sk-ant-api03-FAKE-KEY-THAT-MUST-NEVER-BE-SAVED";   // lint-allow: secret (a made-up key: the test checks it is never saved)
    ChatStore store;
    store.SetFolder(dir.u8string());
    Conversation& c = store.New(1000);
    CHECK(store.Current() == &c && c.title == "New chat");
    c.title = TitleFrom("add a cube at 0,2,0 and then make it red please, and a light over it too\nsecond line");
    CHECK(c.title.size() <= 52 && c.title.find("...") != std::string::npos && c.title.find("second") == std::string::npos);
    Message q; q.role = Message::Role::User; q.text = "add a cube at 0,2,0"; q.time = 1001;
    Message r; r.role = Message::Role::Assistant; r.text = "Done: **Cube** at 0, 2, 0."; r.time = 1002;
    r.steps.push_back({"Create a cube", "object.create", 2, ""});
    r.usage.input = 100; r.usage.output = 20; r.costUsd = 0.0008; r.model = "claude-opus-5-5"; r.undoSteps = 1;
    Message q2; q2.role = Message::Role::User; q2.text = "make it red"; q2.time = 1003;
    Message r2; r2.role = Message::Role::Assistant; r2.text = "It is red now."; r2.time = 1004;
    c.messages = {q, r, q2, r2};
    c.claudeSession = "sess-2";
    c.sessionBefore = {{0, ""}, {2, "sess-1"}};
    c.updated = 1004;
    CHECK(store.Save(c));

    // The text history alternates and starts with the person.
    const json::Value h = c.TextHistory();
    CHECK(h.array.size() == 4 && h.array[0].Get("role")->string == "user" && h.array[3].Get("content")->string == "It is red now.");
    CHECK(c.TextHistory(2).array.size() == 2);

    // A second chat, newer: it comes first in the sidebar order.
    Conversation& c2 = store.New(2000);
    Message q3; q3.role = Message::Role::User; q3.text = "what does the Inspector do?"; q3.time = 2001;
    c2.messages.push_back(q3);
    c2.updated = 2001;
    CHECK(store.Save(c2));
    CHECK(store.Ordered().size() == 2 && store.Ordered()[0]->id == c2.id);
    const std::string id1 = store.all()[0].id, id2 = c2.id;

    // Load it back.
    ChatStore again;
    again.SetFolder(dir.u8string());
    CHECK(again.Load() == 2);
    Conversation* l1 = again.Find(id1);
    CHECK(l1 && l1->messages.size() == 4 && l1->messages[1].steps.size() == 1 && l1->messages[1].usage.output == 20);
    CHECK(l1 && l1->claudeSession == "sess-2" && l1->SessionBefore(2) == "sess-1" && l1->messages[1].undoSteps == 1);
    CHECK(again.currentId() == id2);

    // Rename, retry, edit.
    CHECK(again.Rename(id1, "Red cube"));
    CHECK(again.Find(id1)->title == "Red cube" && again.Find(id1)->titleSet);
    std::string question;
    Conversation copy = *again.Find(id1);
    CHECK(PrepareRetry(copy, question) && question == "make it red" && copy.messages.size() == 2);
    copy = *again.Find(id1);
    CHECK(PrepareEdit(copy, 0, question) && question == "add a cube at 0,2,0" && copy.messages.empty());
    CHECK(!PrepareEdit(copy, 5, question));
    CHECK(!PrepareEdit(*again.Find(id1), 1, question));   // an answer is not a question

    // The key never lands in a chat file (it is not part of the model at all; settings neither).
    ChatSettings st;
    st.instructions = "Use metres.";
    CHECK(SaveSettingsFile((dir / "settings.txt").u8string(), st));
    for (const auto& e : std::filesystem::directory_iterator(dir)) CHECK(ReadAll(e.path()).find(fakeKey) == std::string::npos);
    CHECK(ReadAll(dir / (id1 + ".json")).find("sk-ant") == std::string::npos);

    // Delete one, then clear everything.
    CHECK(again.Delete(id2) && !again.Find(id2) && !std::filesystem::exists(dir / (id2 + ".json")));
    CHECK(again.currentId() == id1);
    again.Clear();
    CHECK(again.all().empty());
    ChatStore empty;
    empty.SetFolder(dir.u8string());
    CHECK(empty.Load() == 0);
    // A file with a hostile id is not loaded.
    { std::ofstream f(dir / "bad.json"); f << "{\"id\":\"../../evil\",\"messages\":[]}"; }
    CHECK(empty.Load() == 0);
}

void TestMarkdown() {
    TEST_STEP("markdown");
    const std::string md =
        "# Plan\n"
        "Here is **what** I will do with `object.create`:\n"
        "continued line\n"
        "\n"
        "1. Make a *cube*\n"
        "2. Lift it\n"
        "  - nested bullet\n"
        "> a quote\n"
        "---\n"
        "```lua\n"
        "print(\"hi\")\n"
        "  x = 1\n"
        "```\n"
        "2 * 3 = 6 and snake_case_name stay plain\n"
        "```\n"
        "still streaming";
    const std::vector<MdBlock> b = ParseMarkdown(md);
    CHECK(b.size() == 10);
    if (b.size() == 10) {
        CHECK(b[0].kind == MdBlock::Kind::Heading && b[0].level == 1 && b[0].spans[0].text == "Plan");
        CHECK(b[1].kind == MdBlock::Kind::Paragraph && b[1].text.find("continued line") != std::string::npos);
        bool bold = false, code = false;
        for (const Span& s : b[1].spans) { if (s.bold && s.text == "what") bold = true; if (s.code && s.text == "object.create") code = true; }
        CHECK(bold && code);
        CHECK(b[2].kind == MdBlock::Kind::Numbered && b[2].marker == "1." && b[2].spans.size() == 2 && b[2].spans[1].italic);
        CHECK(b[4].kind == MdBlock::Kind::Bullet && b[4].level == 1);
        CHECK(b[5].kind == MdBlock::Kind::Quote && b[6].kind == MdBlock::Kind::Rule);
        CHECK(b[7].kind == MdBlock::Kind::Code && b[7].lang == "lua" && b[7].text == "print(\"hi\")\n  x = 1" && !b[7].open);
        CHECK(b[8].spans.size() == 1 && b[8].spans[0].text == "2 * 3 = 6 and snake_case_name stay plain");
        CHECK(b[9].kind == MdBlock::Kind::Code && b[9].open && b[9].text == "still streaming");
    }
    const std::vector<std::string> code = CodeBlocks(md);
    CHECK(code.size() == 2 && code[0] == "print(\"hi\")\n  x = 1");
    const std::vector<Span> esc = ParseInline("\\*not italic\\* and __bold__");
    CHECK(esc.size() == 2 && esc[0].text == "*not italic* and " && esc[1].bold);
}

void TestSettings() {
    TEST_STEP("settings");
    ChatSettings s;
    s.style = 0;
    s.instructions = "Line one\nLine two \\ with a backslash";
    s.useTemperature = true;
    s.temperature = 0.3f;
    s.fontScale = 1.25f;
    s.enterSends = false;
    s.saveHistory = false;
    s.showSteps = false;
    s.toolMode = ToolMode::LookOnly;
    s.toolGroups = kGroupScene | kGroupScripts;
    s.effort = "high";
    s.toolSearch = false;
    ChatSettings l;
    LoadSettingsText(SaveSettingsText(s), l);
    CHECK(l.style == 0 && l.instructions == s.instructions && l.useTemperature && std::fabs(l.temperature - 0.3f) < 1e-3);
    CHECK(std::fabs(l.fontScale - 1.25f) < 1e-3 && !l.enterSends && !l.saveHistory && !l.showSteps);
    CHECK(l.toolMode == ToolMode::LookOnly && l.toolGroups == (kGroupScene | kGroupScripts) && l.effort == "high" && !l.toolSearch);
    CHECK(ChatSettings().effort == "low" && ChatSettings().toolSearch);   // the token-saving defaults
    ChatSettings bad;
    LoadSettingsText("font_scale=99\neffort=ultra\nstyle=-4\nunknown=1\n", bad);
    CHECK(std::fabs(bad.fontScale - 1.6f) < 1e-3 && bad.effort.empty() && bad.style == 0);

    // Tools offered under each mode.
    ChatSettings t;
    CHECK(t.ToolAllowed("object.create", true) && t.ToolAllowed("scene.hierarchy", false));
    t.toolMode = ToolMode::LookOnly;
    CHECK(!t.ToolAllowed("object.create", true) && t.ToolAllowed("scene.hierarchy", false));
    t.toolMode = ToolMode::ChatOnly;
    CHECK(!t.ToolAllowed("scene.hierarchy", false));
    t.toolMode = ToolMode::LookAndChange;
    t.toolGroups = kGroupScene;
    CHECK(t.ToolAllowed("object.create", true) && !t.ToolAllowed("vs.create", true) && t.ToolAllowed("automation.describe", false));
    CHECK(ToolGroupOf("animgraph.add_state") == kGroupAnimation && ToolGroupOf("terrain.stroke") == kGroupOther);
    CHECK(t.PromptAddendum().empty());
    t.style = 0; t.instructions = "Be kind."; t.toolMode = ToolMode::ChatOnly;
    const std::string a = t.PromptAddendum();
    CHECK(a.find("short") != std::string::npos && a.find("Be kind.") != std::string::npos && a.find("no tools") != std::string::npos);
    CHECK(Grouped(264987) == "264,987" && Grouped(12) == "12");
    Message m;
    m.usage.input = 1200; m.usage.cacheRead = 30000; m.usage.output = 300; m.costUsd = 0.0123;
    CHECK(UsageLine(m) == "in 1,200 \xC2\xB7 cached 30,000 \xC2\xB7 out 300 \xC2\xB7 about $0.012");
}

}  // namespace

// The chat window's layout model with a fixed-width "font" (8 px per character, 16 px lines), so every position can be
// worked out by hand.
ch::LayoutMetrics Mono() {
    ch::LayoutMetrics m;
    m.measure = [](const char* b, const char* e) {
        int chars = 0;
        for (const char* p = b; p < e; ++p) if ((static_cast<unsigned char>(*p) & 0xC0) != 0x80) ++chars;
        return 8.0f * (float)chars;
    };
    m.lineHeight = 16.0f;
    m.barHeight = 20.0f;
    m.scale = 1.0f;
    return m;
}

bool ValidUtf8Piece(const std::string& s) {
    return s.empty() || ((static_cast<unsigned char>(s[0]) & 0xC0) != 0x80);
}

void TestLayout() {
    TEST_STEP("layout");
    using K = ch::TextRun::Kind;
    const ch::LayoutMetrics m = Mono();
    // One line: two words, a space between, a bubble only as wide as the text.
    ch::TextLayout L = ch::LayoutMarkdown("hello world", 1000.0f, m);
    CHECK(L.runs.size() == 2 && L.runs[0].text == "hello" && L.runs[1].text == "world");
    CHECK_NEAR(L.runs[1].x, 48.0f, 1e-4);
    CHECK_NEAR(L.usedW, 88.0f, 1e-4);
    CHECK_NEAR(L.height, 16.0f, 1e-4);
    CHECK_NEAR(L.endX, 88.0f, 1e-4);
    CHECK_NEAR(L.endY, 0.0f, 1e-4);
    // Wrapping: "aaa bbb" is 56 px and fits in 60; "ccc" goes to the next line.
    L = ch::LayoutMarkdown("aaa bbb ccc", 60.0f, m);
    CHECK(L.runs.size() == 3 && L.runs[2].text == "ccc");
    CHECK_NEAR(L.runs[2].x, 0.0f, 1e-4);
    CHECK_NEAR(L.runs[2].y, 16.0f, 1e-4);
    CHECK_NEAR(L.height, 32.0f, 1e-4);
    CHECK_NEAR(L.endY, 16.0f, 1e-4);
    // A word longer than the line is cut where it fits (10 characters of 8 px in 80 px), and nothing is lost.
    L = ch::LayoutMarkdown("abcdefghijklmnopqrstuvwxyz", 80.0f, m);
    std::string joined;
    bool fits = true;
    for (const ch::TextRun& r : L.runs) { joined += r.text; fits &= r.x + r.w <= 80.0f + 1e-4f; }
    CHECK(joined == "abcdefghijklmnopqrstuvwxyz" && fits && L.runs.size() == 3 && L.runs[0].text == "abcdefghij");
    // Cuts never split a UTF-8 character (each e-acute is two bytes and one 8 px character).
    L = ch::LayoutMarkdown("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 20.0f, m);
    bool whole = true;
    joined.clear();
    for (const ch::TextRun& r : L.runs) { whole &= ValidUtf8Piece(r.text) && r.text.size() % 2 == 0; joined += r.text; }
    CHECK(whole && L.runs.size() == 3 && joined.size() == 10);
    // Every word of a long paragraph stays inside the width, at several widths; lines go down in order.
    const std::string para = "The quick brown fox jumps over the lazy dog while a **bold** word and `code` and *slanted* text "
                             "share the line with averyveryverylongwordthatneedscutting and more.";
    for (float w : {50.0f, 97.0f, 160.0f, 333.0f}) {
        L = ch::LayoutMarkdown(para, w, m);
        bool inside = true, ordered = true;
        float lastY = 0.0f;
        for (const ch::TextRun& r : L.runs) { inside &= r.x >= 0.0f && r.x + r.w <= w + 1e-3f; ordered &= r.y >= lastY; lastY = r.y; }
        CHECK(inside && ordered && L.height >= lastY + 16.0f - 1e-3f);
    }
    L = ch::LayoutMarkdown("a **bold** `x` *it*", 1000.0f, m);
    CHECK(L.runs.size() == 4 && L.runs[1].kind == K::Bold && L.runs[2].kind == K::CodeSpan && L.runs[3].kind == K::Italic);
    // A code block: its box, the language, its lines, the Copy button's place, and it fills the width.
    L = ch::LayoutMarkdown("Here:\n\n```cpp\nint a = 1;\nreturn a;\n```", 200.0f, m);
    int box = 0, lang = 0, lines = 0;
    float boxH = 0.0f;
    for (const ch::TextRun& r : L.runs) {
        if (r.kind == K::CodeBox) { ++box; boxH = r.h; }
        if (r.kind == K::Lang && r.text == "cpp") ++lang;
        if (r.kind == K::CodeLine) ++lines;
    }
    CHECK(box == 1 && lang == 1 && lines == 2 && L.code.size() == 1 && L.code[0].text == "int a = 1;\nreturn a;" && L.code[0].lang == "cpp");
    CHECK_NEAR(boxH, 20.0f + 2.0f * 16.0f + 6.0f, 1e-3);   // the bar, two lines, the padding
    CHECK_NEAR(L.usedW, 200.0f, 1e-4);
    CHECK_NEAR(L.endY, L.code[0].y + 20.0f + 16.0f, 1e-3);   // the cursor ends on the last code line
    // A long code line wraps inside the box (200 - 2 * 6 padding = 188 px: 23 characters).
    L = ch::LayoutMarkdown("```\n" + std::string(50, 'x') + "\n```", 200.0f, m);
    lines = 0;
    for (const ch::TextRun& r : L.runs) if (r.kind == K::CodeLine) { ++lines; CHECK(r.x + r.w <= 194.0f + 1e-3f); }
    CHECK(lines == 3);
    // Lists: bullets with a dot and indented text; numbers with their marker in front.
    L = ch::LayoutMarkdown("- one\n- two\n\n1. first\n2. second", 400.0f, m);
    int dots = 0, markers = 0;
    for (const ch::TextRun& r : L.runs) {
        if (r.kind == K::Dot) ++dots;
        if (r.kind == K::Marker) ++markers;
        if (r.text == "one") CHECK_NEAR(r.x, 12.0f, 1e-4);
        if (r.text == "first") CHECK_NEAR(r.x, 22.0f, 1e-4);
    }
    CHECK(dots == 2 && markers == 2);
    // A heading and a quote; nothing at all is one empty line.
    L = ch::LayoutMarkdown("## Title\n\n> said", 400.0f, m);
    bool heading = false, bar = false, rule = false;
    for (const ch::TextRun& r : L.runs) { heading |= r.kind == K::Heading && r.text == "Title"; bar |= r.kind == K::QuoteBar; rule |= r.kind == K::Rule; }
    CHECK(heading && bar && rule);
    L = ch::LayoutMarkdown("", 400.0f, m);
    CHECK(L.runs.empty());
    CHECK_NEAR(L.height, 16.0f, 1e-4);
    // Text still arriving: an open code fence is laid out as code already.
    L = ch::LayoutMarkdown("```py\nprint(1)", 300.0f, m);
    CHECK(L.code.size() == 1 && L.code[0].text == "print(1)");
}

int main() {
    RUN_SUITE("ai_chat");
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("okay_ai_chat_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    TestSse();
    TestAssembler();
    TestUsage();
    TestChats(dir / "chats");
    TestMarkdown();
    TestSettings();
    TestLayout();
    std::error_code ec;
    fs::remove_all(dir, ec);
    TEST_MAIN_RESULT();
}
