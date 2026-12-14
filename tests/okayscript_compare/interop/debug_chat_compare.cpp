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
#include "okay/Automation/ChatLayout.hpp"

#include "compare_util.hpp"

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
OKAY_C uint64_t okay_debug_chat_stream_new();
OKAY_C void okay_debug_chat_stream_free(uint64_t h);
OKAY_C void okay_debug_chat_stream_take(uint64_t h, const uint8_t* e, uint64_t ne, const uint8_t* d, uint64_t nd);
OKAY_C uint64_t okay_debug_chat_stream_state(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_conversation(const uint8_t* t, uint64_t nt, uint64_t upTo, uint64_t editIndex, uint8_t* out, uint64_t room);
OKAY_C bool okay_debug_chat_safe_id(const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_debug_chat_ordered(const uint8_t* t, uint64_t nt, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_chat_layout(const uint8_t* t, uint64_t nt, float width, const uint8_t* w, uint64_t nw, float lineHeight,
                                       float barHeight, float scale, uint8_t* out, uint64_t room);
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

// ---- the Messages API stream and saved chats (design note 108)

namespace json = okay::json;

std::string PickText(InputRandom& r, std::initializer_list<const char*> v) { return *(v.begin() + r.Below((uint32_t)v.size())); }

json::Value RandomIndex(InputRandom& r, int blocks) {
    const uint32_t k = r.Below(24);
    if (k == 0) return json::Value::Num(-1);
    if (k == 1) return json::Value::Num(1e300);
    if (k == 2) return json::Value::Num(5000);
    if (k == 3) return json::Value::Num(1.5);
    if (k == 4) return json::Value::Str("2");
    if (k == 5) return json::Value::Num(r.Below(2) == 0 ? 4096 : 4095);   // the cap's edge
    return json::Value::Num(r.Below((uint32_t)blocks + 1));
}
// One stream event (its "event:" name and its data), as the Messages API sends them, now and then odd.
chat::SseEvent StreamEvent(InputRandom& r, int& blocks, std::string& pendingJson) {
    chat::SseEvent e;
    json::Value v = json::Value::Obj();
    const uint32_t k = r.Below(30);
    std::string type;
    if (k == 0) type = "message_start";
    else if (k < 4) type = "content_block_start";
    else if (k < 16) type = "content_block_delta";
    else if (k < 19) type = "content_block_stop";
    else if (k < 21) type = "message_delta";
    else if (k == 21) type = "message_stop";
    else if (k == 22) type = "ping";
    else if (k == 23) type = "error";
    else if (k == 24) { e.data = PickText(r, {"[DONE]", "{", "5", "\"x\"", ""}); return e; }
    else if (k == 25) type = "something_new";
    else type = "content_block_delta";
    const bool named = r.Below(6) == 0;   // the type only as the event's name
    e.event = r.Below(3) == 0 || named ? type : std::string();
    if (!named) v.Set("type", json::Value::Str(type));
    if (type == "message_start") {
        if (r.Below(8) != 0) {
            json::Value m = json::Value::Obj();
            if (r.Below(5) != 0) m.Set("id", json::Value::Str(PickText(r, {"msg_1", "msg_\xc3\xa9"})));
            if (r.Below(5) != 0) m.Set("model", r.Below(6) == 0 ? json::Value::Num(3) : json::Value::Str("claude-opus-5-5"));
            if (r.Below(4) != 0) {
                if (r.Below(6) == 0) m.Set("usage", json::Value::Str("u"));
                else {
                    json::Value u = json::Value::Obj();
                    u.Set("input_tokens", json::Value::Num(RandInt(r, 0, 5000)));
                    u.Set("cache_read_input_tokens", json::Value::Num(RandInt(r, 0, 900)));
                    if (r.Below(9) == 0) u.Set("output_tokens", json::Value::Num(1e300));   // saturates (never summed)
                    m.Set("usage", u);
                }
            }
            v.Set("message", r.Below(12) == 0 ? json::Value::Arr() : m);
        }
    } else if (type == "content_block_start") {
        v.Set("index", RandomIndex(r, blocks));
        if (r.Below(10) != 0) {
            json::Value cb = json::Value::Obj();
            const uint32_t t = r.Below(6);
            if (t < 2) {
                cb.Set("type", json::Value::Str("text"));
                if (r.Below(3) != 0) cb.Set("text", json::Value::Str(PickText(r, {"", "Hello", "\n"})));
            } else if (t < 4) {
                cb.Set("type", json::Value::Str(r.Below(4) == 0 ? "server_tool_use" : "tool_use"));
                if (r.Below(6) != 0) cb.Set("id", json::Value::Str("toolu_" + std::to_string(blocks)));
                cb.Set("name", json::Value::Str("object_create"));
                if (r.Below(2) == 0) cb.Set("input", json::Value::Obj());
                pendingJson = PickText(r, {"{\"name\":\"Box\",\"position\":[1,2,3]}", "{}", "{\"a\":", "[1]", "{\"t\":\"\\u00e9\"}"});
            } else if (t == 4) {
                cb.Set("type", json::Value::Str("thinking"));
                cb.Set("thinking", json::Value::Str(""));
            } else {
                cb.Set("type", json::Value::Num(2));
            }
            v.Set("content_block", r.Below(15) == 0 ? json::Value::Str("cb") : cb);
        }
        ++blocks;
    } else if (type == "content_block_delta") {
        v.Set("index", RandomIndex(r, blocks));
        if (r.Below(12) != 0) {
            json::Value d = json::Value::Obj();
            const uint32_t t = r.Below(10);
            if (t < 4) {
                d.Set("type", json::Value::Str("text_delta"));
                d.Set("text", json::Value::Str(PickText(r, {"Hi", " there", "\n", "", "\xc3\xa9 x", "line\n"})));
            } else if (t < 7) {
                d.Set("type", json::Value::Str("input_json_delta"));
                const size_t n = pendingJson.empty() ? 0 : 1 + r.Below((uint32_t)pendingJson.size());
                d.Set("partial_json", json::Value::Str(pendingJson.substr(0, n)));
                pendingJson.erase(0, n);
            } else if (t == 7) {
                d.Set("type", json::Value::Str("thinking_delta"));
                d.Set("thinking", json::Value::Str(PickText(r, {"Let me", " think"})));
            } else if (t == 8) {
                d.Set("type", json::Value::Str("signature_delta"));
                d.Set("signature", json::Value::Str(PickText(r, {"sig1", "sig2"})));
            } else {
                d.Set("type", r.Below(2) ? json::Value::Str("citations_delta") : json::Value::Num(1));
            }
            v.Set("delta", d);
        }
    } else if (type == "content_block_stop") {
        v.Set("index", RandomIndex(r, blocks));
    } else if (type == "message_delta") {
        if (r.Below(4) != 0) v.Set("delta", json::Value::Obj().Set("stop_reason", json::Value::Str(PickText(r, {"end_turn", "tool_use", "max_tokens"}))));
        if (r.Below(3) != 0) {
            json::Value u = json::Value::Obj().Set("output_tokens", json::Value::Num(RandInt(r, 0, 900)));
            if (r.Below(3) == 0) u.Set("cache_creation_input_tokens", json::Value::Num(RandInt(r, 0, 99)));
            if (r.Below(5) == 0) u.Set("input_tokens", json::Value::Num(-7.5));
            v.Set("usage", r.Below(8) == 0 ? json::Value::Num(1) : u);
        }
    } else if (type == "error") {
        if (r.Below(5) != 0) {
            json::Value err = json::Value::Obj();
            if (r.Below(4) != 0) err.Set("type", json::Value::Str("overloaded_error"));
            if (r.Below(4) != 0) err.Set("message", json::Value::Str("Overloaded"));
            v.Set("error", err);
        }
    }
    e.data = json::Write(v);
    return e;
}
std::string StreamStateText(const chat::StreamAssembler& a) {
    std::string s = std::string(a.started() ? "1" : "0") + "\x1f" + (a.done() ? "1" : "0") + "\x1f" + (a.failed() ? "1" : "0") + "\x1f" + a.error() +
                    "\x1f" + a.text() + "\x1f" + json::Write(a.Message()) + "\x1f";
    for (const std::string& b : a.badToolInputs()) s += b + "\x1d";
    return s + "\x1f" + std::to_string(a.inputTokens()) + "\x1f" + std::to_string(a.outputTokens());
}

chat::Conversation RandomConversation(InputRandom& r) {
    chat::Conversation c;
    c.id = PickText(r, {"c1700000000-00ab", "c1-x", "", "a b", "c\xc3\xa9"});
    c.title = PickText(r, {"New chat", "Make a \"level\"", ""});
    c.titleSet = r.Below(2) == 0;
    c.created = RandInt(r, 0, 9);
    c.updated = RandInt(r, 0, 9);
    if (r.Below(2) == 0) c.claudeSession = "sess-1";
    const uint32_t n = r.Below(9);
    for (uint32_t i = 0; i < n; ++i) {
        chat::Message m;
        const uint32_t role = r.Below(5);
        m.role = role < 2 ? chat::Message::Role::User : role < 4 ? chat::Message::Role::Assistant : chat::Message::Role::Notice;
        m.text = PickText(r, {"Make a cube", "", "Done.\nTwo lines", "\xc3\xa9"});
        m.time = RandInt(r, 0, 2000000000);
        m.streaming = r.Below(10) == 0;
        if (m.role == chat::Message::Role::Assistant) {
            const uint32_t steps = r.Below(3);
            for (uint32_t k = 0; k < steps; ++k) {
                chat::StepView sv;
                sv.plain = "Create a cube";
                sv.command = "object.create";
                sv.state = RandInt(r, 0, 4);
                if (r.Below(2) == 0) sv.detail = "It broke";
                m.steps.push_back(sv);
            }
            m.usage.input = RandInt(r, 0, 5000);
            m.usage.cacheRead = RandInt(r, 0, 50000);
            m.usage.output = RandInt(r, 0, 900);
            m.costUsd = r.Below(2) == 0 ? 0.0 : RandInt(r, 1, 999) / 1000.0;
            m.model = "claude-opus-5-5";
            m.onPlan = r.Below(3) == 0;
            m.failed = r.Below(5) == 0;
            m.undoSteps = RandInt(r, 0, 4);
        }
        c.messages.push_back(m);
    }
    const uint32_t b = r.Below(3);
    for (uint32_t i = 0; i < b; ++i) c.sessionBefore.emplace_back((size_t)RandInt(r, 0, 6), "s" + std::to_string(i));
    return c;
}
// Something wrong put into a saved chat now and then: wrong kinds, odd numbers.
void Damage(InputRandom& r, json::Value& v) {
    const uint32_t k = r.Below(12);
    json::Value odd = k == 0 ? json::Value::Num(1e300) : k == 1 ? json::Value::Num(-5e10) : k == 2 ? json::Value::Str("x") : k == 3 ? json::Value::Num(-3)
                    : k == 4 ? json::Value::Num(2.75) : k == 5 ? json::Value::Arr() : json::Value();
    const char* keys[] = {"id", "title", "title_set", "created", "updated", "claude_session", "session_before", "messages"};
    const uint32_t which = r.Below(10);
    if (which < 8) { v.Set(keys[which], odd); return; }
    json::Value* ms = nullptr;
    for (auto& kv : v.object) if (kv.first == "messages") ms = &kv.second;
    if (!ms || !ms->IsArray() || ms->array.empty()) return;
    json::Value& m = ms->array[r.Below((uint32_t)ms->array.size())];
    const char* mk[] = {"role", "text", "time", "steps", "usage", "cost", "undo_steps", "failed", "on_plan"};
    if (r.Below(8) == 0) { m = odd; return; }
    const uint32_t mw = r.Below(9);
    if (mw == 3 && r.Below(2) == 0) {
        m.Set("steps", json::Value::Arr().Push(json::Value::Obj().Set("state", odd)).Push(json::Value::Num(1)));
        return;
    }
    m.Set(mk[mw], odd);
}

std::string LayoutText(const chat::TextLayout& l) {
    auto f = [](float v) { return HexBits(v) + "\x1f"; };
    std::string s = f(l.width) + f(l.height) + f(l.usedW) + f(l.endX) + f(l.endY) + "\x1e";
    for (const chat::TextRun& r : l.runs) s += std::to_string((int)r.kind) + "\x1f" + f(r.x) + f(r.y) + f(r.w) + f(r.h) + r.text + "\x1e";
    for (const auto& c : l.code) s += f(c.y) + f(c.barH) + c.text + "\x1f" + c.lang + "\x1e";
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
        Check(chat::SaveSettingsText(s) + HexBits(s.temperature) + " " + HexBits(s.fontScale) + "\n" + s.PromptAddendum(),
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
        Check(chat::SaveSettingsText(back) + HexBits(back.temperature) + " " + HexBits(back.fontScale) + "\n" + back.PromptAddendum(),
              CBufferText([&](uint8_t* o, uint64_t k) { return okay_debug_chat_settings_text(h2, o, k); }), "settings again", i);
        okay_debug_chat_settings_free(h2);
        okay_debug_chat_settings_free(h);
    }
    ReportCount("tool groups and settings", compared, bad);

    // ---- the Messages API stream (StreamAssembler)
    compared = bad = 0;
    long long streamEvents = 0, badInputs = 0;
    for (int i = 0; i < 6000; ++i) {
        chat::StreamAssembler a;
        const uint64_t h = okay_debug_chat_stream_new();
        int blocks = 0;
        std::string pending;
        const uint32_t n = 1 + rnd.Below(40);
        for (uint32_t k = 0; k < n; ++k) {
            const chat::SseEvent e = StreamEvent(rnd, blocks, pending);
            a.Take(e);
            okay_debug_chat_stream_take(h, CBytes(e.event), e.event.size(), CBytes(e.data), e.data.size());
            ++streamEvents;
            if (rnd.Below(6) == 0 || k + 1 == n)
                Check(StreamStateText(a), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_chat_stream_state(h, o, room); }),
                      "stream", i);
        }
        badInputs += (long long)a.badToolInputs().size();
        okay_debug_chat_stream_free(h);
    }
    ReportCount("stream assembler", compared, bad);
    std::printf("stream events: %lld, bad tool inputs: %lld\n", streamEvents, badInputs);

    // ---- saved chats (Conversation's JSON, the text history, Retry and Edit), ids, the order of chats
    compared = bad = 0;
    int readBack = 0;
    for (int i = 0; i < 8000; ++i) {
        const chat::Conversation src = RandomConversation(rnd);
        json::Value v = src.ToJson();
        if (rnd.Below(3) == 0) Damage(rnd, v);
        std::string text = json::Write(v);
        if (rnd.Below(40) == 0) text = PickText(rnd, {"[]", "{", "5", "{\"id\":7}"});
        const size_t upTo = rnd.Below(4) == 0 ? (size_t)-1 : (size_t)rnd.Below(10);
        const size_t edit = rnd.Below(10);
        json::Value parsed;
        chat::Conversation c;
        const bool ok = json::Parse(text, parsed) && chat::Conversation::FromJson(parsed, c);
        if (ok) ++readBack;
        const size_t last = c.LastUserIndex();
        std::string want = std::string(ok ? "1" : "0") + "\x1f" + json::Write(c.ToJson()) + "\x1f" + json::Write(c.TextHistory(upTo)) + "\x1f" +
                           std::to_string(last) + "\x1f" + c.SessionBefore(last);
        chat::Conversation r = c;
        std::string q;
        const bool went = chat::PrepareRetry(r, q);
        want += std::string("\x1f") + (went ? "1" : "0") + "\x1f" + q + "\x1f" + json::Write(r.ToJson());
        chat::Conversation e = c;
        std::string q2;
        const bool went2 = chat::PrepareEdit(e, edit, q2);
        want += std::string("\x1f") + (went2 ? "1" : "0") + "\x1f" + q2 + "\x1f" + json::Write(e.ToJson());
        Check(want, CBufferText([&](uint8_t* o, uint64_t room) {
                  return okay_debug_chat_conversation(CBytes(text), text.size(), (uint64_t)upTo, (uint64_t)edit, o, room);
              }), "conversation", i);
    }
    for (int i = 0; i < 4000; ++i) {
        std::string id;
        const uint32_t n = rnd.Below(70);
        for (uint32_t k = 0; k < n; ++k) id.push_back((char)(rnd.Below(5) == 0 ? rnd.Below(256) : PickText(rnd, {"a", "Z", "0", "-", "_"})[0]));
        const bool want = chat::SafeId(id);   // ChatStore's: a chat with an unsafe id is never saved
        ++compared;
        if (!SameIntShown(want, okay_debug_chat_safe_id(CBytes(id), id.size()), "safe id", i)) ++bad;
    }
    for (int i = 0; i < 3000; ++i) {
        chat::ChatStore store;
        std::string text;
        const uint32_t n = rnd.Below(12);
        for (uint32_t k = 0; k < n; ++k) {
            chat::Conversation& c = store.New(0);
            c.updated = RandInt(rnd, -3, 3);
            c.created = RandInt(rnd, -3, 3);
            text += std::to_string(c.updated) + " " + std::to_string(c.created) + "\n";
        }
        std::string want;
        for (const chat::Conversation* c : store.Ordered()) want += std::to_string(c - &store.all()[0]) + "\n";
        Check(want, CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_chat_ordered(CBytes(text), text.size(), o, room); }), "ordered", i);
    }
    ReportCount("saved chats", compared, bad);
    std::printf("chats read back: %d\n", readBack);

    // ---- the chat window's layout (ChatLayout.hpp), measured by a float width per byte
    compared = bad = 0;
    long long runs = 0;
    for (int i = 0; i < 6000; ++i) {
        float table[256];
        const bool whole = rnd.Below(2) == 0;
        const float base = RandIn(rnd, 4.0f, 9.0f);
        for (int b = 0; b < 256; ++b) {
            const uint32_t k = rnd.Below(6);
            table[b] = k == 0 ? 0.0f : k == 1 ? base : RandIn(rnd, 1.0f, 14.0f);
            if (whole) table[b] = (float)(int)table[b];   // whole widths: a piece fits the room exactly now and then
        }
        std::string wbytes(1024, '\0');
        std::memcpy(&wbytes[0], table, 1024);
        const float scale = rnd.Below(2) == 0 ? 1.0f : RandIn(rnd, 0.8f, 1.6f);
        float width = rnd.Below(10) == 0 ? RandIn(rnd, 0.0f, 12.0f) : RandIn(rnd, 30.0f, 420.0f);
        if (whole) width = (float)(int)width;
        chat::LayoutMetrics m;
        m.measure = [&](const char* b, const char* e) {
            float w = 0.0f;
            for (const char* p = b; p < e; ++p) w += table[(uint8_t)*p];
            return w;
        };
        m.lineHeight = 16.0f * scale;
        m.barHeight = 20.0f * scale;
        m.scale = scale;
        std::string text = MarkdownText(rnd);
        if (rnd.Below(8) == 0) text += "\n```\n\tlong_code_line_" + std::string(rnd.Below(200), 'x') + "\n";
        if (rnd.Below(10) == 0) text += " averyveryverylongwordwithoutanybreak\xc3\xa9\xc3\xa9\xc3\xa9";
        const chat::TextLayout l = chat::LayoutMarkdown(text, width, m);
        runs += (long long)l.runs.size();
        Check(LayoutText(l), CBufferText([&](uint8_t* o, uint64_t room) {
                  return okay_debug_chat_layout(CBytes(text), text.size(), width, CBytes(wbytes), 1024, m.lineHeight, m.barHeight, scale, o, room);
              }), "layout", i);
    }
    ReportCount("layout", compared, bad);
    std::printf("runs laid out: %lld\n", runs);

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
