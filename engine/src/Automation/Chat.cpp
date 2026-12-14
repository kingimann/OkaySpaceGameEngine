// The AI chat's model (okay/Automation/Chat.hpp). Written from the WHATWG HTML standard's server-sent events section, the
// Anthropic Messages API's public streaming and usage documentation, and CommonMark's description of headings, lists,
// block quotes, fenced code and emphasis (a small subset of our own). Our own code.
#include "okay/Automation/Chat.hpp"
#include "okay/Core/NumberParse.hpp"   // numparse::ReadDouble, FixedText: the same numbers on every platform
#include "okay/Core/SafeCast.hpp"
#include "okay/Core/StringUtil.hpp"   // str::SkipSpacesTabs

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <system_error>

namespace okay::automation::chat {

// ---- SseParser ---------------------------------------------------------------------------------------------------------

void SseParser::Feed(std::string_view chunk, std::vector<SseEvent>& out) {
    for (char c : chunk) {
        if (m_lastCR) {
            m_lastCR = false;
            if (c == '\n') continue;   // the LF of a CRLF pair that was split from its CR
        }
        if (c == '\r' || c == '\n') {
            m_lastCR = c == '\r';
            Line(m_line, out);
            m_line.clear();
            continue;
        }
        m_line.push_back(c);
    }
}

void SseParser::Finish(std::vector<SseEvent>& out) {
    if (!m_line.empty()) { Line(m_line, out); m_line.clear(); }
    Line(std::string_view(), out);   // the blank line the stream did not send
}

void SseParser::Line(std::string_view line, std::vector<SseEvent>& out) {
    if (line.empty()) {   // dispatch
        if (m_haveData) {
            SseEvent e;
            e.event = m_event;
            e.data = m_data;
            if (!e.data.empty() && e.data.back() == '\n') e.data.pop_back();
            out.push_back(std::move(e));
        }
        m_event.clear();
        m_data.clear();
        m_haveData = false;
        return;
    }
    if (line[0] == ':') return;   // a comment (keep-alive)
    std::string_view field = line, value;
    const std::size_t colon = line.find(':');
    if (colon != std::string_view::npos) {
        field = line.substr(0, colon);
        value = line.substr(colon + 1);
        if (!value.empty() && value[0] == ' ') value.remove_prefix(1);
    }
    if (field == "event") m_event.assign(value);
    else if (field == "data") { m_data.append(value); m_data.push_back('\n'); m_haveData = true; }
    // "id" and "retry" do not matter for one request's answer.
}

// ---- StreamAssembler ---------------------------------------------------------------------------------------------------

namespace {
const std::string* Str(const json::Value& v, const char* key) {
    const json::Value* x = v.IsObject() ? v.Get(key) : nullptr;
    return x && x->IsString() ? &x->string : nullptr;
}
// Numbers through SafeInt64 / SafeInt: a huge or NaN number is clamped, not an undefined cast (design note 108).
long long Int(const json::Value* obj, const char* key) {
    const json::Value* x = obj && obj->IsObject() ? obj->Get(key) : nullptr;
    return x && x->IsNumber() ? SafeInt64(x->number) : 0LL;
}
int SmallInt(const json::Value* obj, const char* key) {
    const json::Value* x = obj && obj->IsObject() ? obj->Get(key) : nullptr;
    return x && x->IsNumber() ? SafeInt(x->number) : 0;
}
json::Value* Field(json::Value& obj, const char* key) {
    for (auto& kv : obj.object) if (kv.first == key) return &kv.second;
    return nullptr;
}
}  // namespace

StreamAssembler::Block& StreamAssembler::At(std::size_t index) {
    if (index > 4096) index = 4096;   // a hostile index cannot make us allocate without end
    if (m_blocks.size() <= index) m_blocks.resize(index + 1);
    return m_blocks[index];
}

void StreamAssembler::Take(const SseEvent& e) {
    if (e.data == "[DONE]") { m_done = true; return; }
    json::Value v;
    if (!json::Parse(e.data, v) || !v.IsObject()) return;
    const std::string* typep = Str(v, "type");
    const std::string type = typep ? *typep : e.event;
    if (type == "ping") return;
    if (type == "error") {
        const json::Value* err = v.Get("error");
        const std::string* et = err ? Str(*err, "type") : nullptr;
        const std::string* em = err ? Str(*err, "message") : nullptr;
        m_error = (et ? *et : std::string("error")) + (em ? ": " + *em : std::string());
        return;
    }
    if (type == "message_start") {
        m_started = true;
        if (const json::Value* m = v.Get("message")) {
            if (const std::string* id = Str(*m, "id")) m_id = *id;
            if (const std::string* md = Str(*m, "model")) m_model = *md;
            if (const json::Value* u = m->Get("usage")) if (u->IsObject()) m_usage = *u;
        }
        return;
    }
    const json::Value* idx = v.Get("index");
    const std::size_t index = idx && idx->IsNumber() && idx->number >= 0 ? SafeSize(idx->number) : 0;
    if (type == "content_block_start") {
        Block& b = At(index);
        if (const json::Value* cb = v.Get("content_block")) b.value = *cb;
        b.open = true;
        b.partial.clear();
        const std::string* bt = Str(b.value, "type");
        if (bt && *bt == "text") {
            if (const std::string* t = Str(b.value, "text")) { if (!m_text.empty() && !t->empty()) m_text += "\n\n"; m_text += *t; }
            else if (!m_text.empty()) m_text += "\n\n";
        }
        return;
    }
    if (type == "content_block_delta") {
        Block& b = At(index);
        const json::Value* d = v.Get("delta");
        if (!d) return;
        const std::string* dt = Str(*d, "type");
        if (!dt) return;
        auto append = [&](const char* key, const std::string& s) {
            if (!b.value.IsObject()) b.value = json::Value::Obj();
            if (json::Value* f = Field(b.value, key)) { if (f->IsString()) f->string += s; else *f = json::Value::Str(s); }
            else b.value.Set(key, json::Value::Str(s));
        };
        if (*dt == "text_delta") {
            if (const std::string* t = Str(*d, "text")) {
                if (!Field(b.value, "text") && !m_text.empty() && m_text.back() != '\n') m_text += "\n\n";
                append("text", *t);
                m_text += *t;
            }
        } else if (*dt == "input_json_delta") {
            if (const std::string* p = Str(*d, "partial_json")) b.partial += *p;
        } else if (*dt == "thinking_delta") {
            if (const std::string* t = Str(*d, "thinking")) append("thinking", *t);
        } else if (*dt == "signature_delta") {
            if (const std::string* s = Str(*d, "signature")) {
                if (json::Value* f = Field(b.value, "signature")) *f = json::Value::Str(*s);
                else b.value.Set("signature", json::Value::Str(*s));
            }
        }
        return;
    }
    if (type == "content_block_stop") {
        Block& b = At(index);
        b.open = false;
        const std::string* bt = Str(b.value, "type");
        if (bt && (*bt == "tool_use" || *bt == "server_tool_use")) {
            json::Value input = json::Value::Obj();
            bool ok = true;
            if (!b.partial.empty()) ok = json::Parse(b.partial, input) && input.IsObject();
            if (!ok) {
                input = json::Value::Obj();
                if (const std::string* id = Str(b.value, "id")) m_badInputs.push_back(*id);
            }
            if (json::Value* f = Field(b.value, "input")) *f = std::move(input);
            else b.value.Set("input", std::move(input));
        }
        return;
    }
    if (type == "message_delta") {
        if (const json::Value* d = v.Get("delta")) if (const std::string* s = Str(*d, "stop_reason")) m_stop = *s;
        if (const json::Value* u = v.Get("usage")) if (u->IsObject()) {
            if (!m_usage.IsObject()) m_usage = json::Value::Obj();
            for (const auto& kv : u->object) {   // message_delta's counts are the totals so far: they replace
                if (json::Value* f = Field(m_usage, kv.first.c_str())) *f = kv.second;
                else m_usage.Set(kv.first, kv.second);
            }
        }
        return;
    }
    if (type == "message_stop") { m_done = true; return; }
}

json::Value StreamAssembler::Message() const {
    json::Value content = json::Value::Arr();
    for (const Block& b : m_blocks) {
        if (!b.value.IsObject()) continue;   // an index the stream skipped
        json::Value v = b.value;
        const std::string* bt = Str(v, "type");
        if (bt && (*bt == "tool_use" || *bt == "server_tool_use") && !v.Get("input")) v.Set("input", json::Value::Obj());
        content.Push(std::move(v));
    }
    json::Value m = json::Value::Obj();
    m.Set("id", json::Value::Str(m_id));
    m.Set("type", json::Value::Str("message"));
    m.Set("role", json::Value::Str("assistant"));
    m.Set("model", json::Value::Str(m_model));
    m.Set("content", std::move(content));
    m.Set("stop_reason", m_stop.empty() ? json::Value() : json::Value::Str(m_stop));
    m.Set("usage", m_usage);
    return m;
}

long long StreamAssembler::inputTokens() const {
    return Int(&m_usage, "input_tokens") + Int(&m_usage, "cache_creation_input_tokens") + Int(&m_usage, "cache_read_input_tokens");
}
long long StreamAssembler::outputTokens() const { return Int(&m_usage, "output_tokens"); }

// ---- Usage -------------------------------------------------------------------------------------------------------------

Usage Usage::From(const json::Value* u) {
    Usage r;
    r.input = Int(u, "input_tokens");
    r.cacheWrite = Int(u, "cache_creation_input_tokens");
    r.cacheRead = Int(u, "cache_read_input_tokens");
    r.output = Int(u, "output_tokens");
    return r;
}

void UsageTally::AddMessage(const std::string& id, const Usage& u) {
    if (!id.empty())
        for (auto& m : m_messages)
            if (m.first == id) {   // the same request seen again: keep the larger count of each field
                m.second.input = std::max(m.second.input, u.input);
                m.second.cacheWrite = std::max(m.second.cacheWrite, u.cacheWrite);
                m.second.cacheRead = std::max(m.second.cacheRead, u.cacheRead);
                m.second.output = std::max(m.second.output, u.output);
                return;
            }
    m_messages.emplace_back(id, u);
}

Usage UsageTally::Get() const {
    if (m_haveTotal) return m_total;
    Usage sum;
    for (const auto& m : m_messages) sum += m.second;
    return sum;
}

double CostUsd(const Usage& u, double in, double out) {
    return ((double)u.input * in + (double)u.cacheWrite * in * 1.25 + (double)u.cacheRead * in * 0.1 + (double)u.output * out) / 1e6;
}

// ---- Conversation ------------------------------------------------------------------------------------------------------

namespace {
json::Value UsageJson(const Usage& u) {
    return json::Value::Obj().Set("input", json::Value::Num((double)u.input)).Set("cache_write", json::Value::Num((double)u.cacheWrite))
        .Set("cache_read", json::Value::Num((double)u.cacheRead)).Set("output", json::Value::Num((double)u.output));
}
Usage UsageFrom(const json::Value* v) {
    Usage u;
    u.input = Int(v, "input"); u.cacheWrite = Int(v, "cache_write"); u.cacheRead = Int(v, "cache_read"); u.output = Int(v, "output");
    return u;
}
std::string GetStr(const json::Value& v, const char* k) { const std::string* s = Str(v, k); return s ? *s : std::string(); }
bool GetBool(const json::Value& v, const char* k) { const json::Value* x = v.Get(k); return x && x->IsBool() && x->boolean; }
const char* RoleName(Message::Role r) { return r == Message::Role::User ? "user" : r == Message::Role::Assistant ? "assistant" : "notice"; }
}  // namespace

json::Value Conversation::ToJson() const {
    json::Value msgs = json::Value::Arr();
    for (const Message& m : messages) {
        if (m.streaming) continue;
        json::Value o = json::Value::Obj();
        o.Set("role", json::Value::Str(RoleName(m.role)));
        o.Set("text", json::Value::Str(m.text));
        o.Set("time", json::Value::Num((double)m.time));
        if (m.role == Message::Role::Assistant) {
            json::Value steps = json::Value::Arr();
            for (const StepView& s : m.steps)
                steps.Push(json::Value::Obj().Set("plain", json::Value::Str(s.plain)).Set("command", json::Value::Str(s.command))
                               .Set("state", json::Value::Num(s.state)).Set("detail", json::Value::Str(s.detail)));
            o.Set("steps", std::move(steps));
            o.Set("usage", UsageJson(m.usage));
            o.Set("cost", json::Value::Num(m.costUsd));
            o.Set("model", json::Value::Str(m.model));
            o.Set("on_plan", json::Value::Boolean(m.onPlan));
            o.Set("failed", json::Value::Boolean(m.failed));
            o.Set("undo_steps", json::Value::Num(m.undoSteps));
        }
        msgs.Push(std::move(o));
    }
    json::Value before = json::Value::Arr();
    for (const auto& b : sessionBefore) before.Push(json::Value::Obj().Set("index", json::Value::Num((double)b.first)).Set("session", json::Value::Str(b.second)));
    return json::Value::Obj().Set("version", json::Value::Num(1)).Set("id", json::Value::Str(id)).Set("title", json::Value::Str(title))
        .Set("title_set", json::Value::Boolean(titleSet)).Set("created", json::Value::Num((double)created)).Set("updated", json::Value::Num((double)updated))
        .Set("claude_session", json::Value::Str(claudeSession)).Set("session_before", std::move(before)).Set("messages", std::move(msgs));
}

bool Conversation::FromJson(const json::Value& v, Conversation& c) {
    if (!v.IsObject()) return false;
    c = Conversation();
    c.id = GetStr(v, "id");
    if (c.id.empty()) return false;
    c.title = GetStr(v, "title");
    c.titleSet = GetBool(v, "title_set");
    c.created = Int(&v, "created");
    c.updated = Int(&v, "updated");
    c.claudeSession = GetStr(v, "claude_session");
    if (const json::Value* b = v.Get("session_before")) if (b->IsArray())
        for (const json::Value& x : b->array) c.sessionBefore.emplace_back((std::size_t)Int(&x, "index"), GetStr(x, "session"));
    if (const json::Value* ms = v.Get("messages")) if (ms->IsArray()) for (const json::Value& o : ms->array) {
        if (!o.IsObject()) continue;
        Message m;
        const std::string role = GetStr(o, "role");
        m.role = role == "user" ? Message::Role::User : role == "assistant" ? Message::Role::Assistant : Message::Role::Notice;
        m.text = GetStr(o, "text");
        m.time = Int(&o, "time");
        if (const json::Value* st = o.Get("steps")) if (st->IsArray()) for (const json::Value& s : st->array) {
            StepView sv;
            sv.plain = GetStr(s, "plain"); sv.command = GetStr(s, "command"); sv.state = SmallInt(&s, "state"); sv.detail = GetStr(s, "detail");
            m.steps.push_back(std::move(sv));
        }
        m.usage = UsageFrom(o.Get("usage"));
        if (const json::Value* x = o.Get("cost")) if (x->IsNumber()) m.costUsd = x->number;
        m.model = GetStr(o, "model");
        m.onPlan = GetBool(o, "on_plan");
        m.failed = GetBool(o, "failed");
        m.undoSteps = SmallInt(&o, "undo_steps");
        m.revision = 1;
        c.messages.push_back(std::move(m));
    }
    return true;
}

json::Value Conversation::TextHistory(std::size_t upTo) const {
    // Alternating user / assistant text turns, as the API asks: consecutive messages of one side are joined, notices and
    // failed replies are left out, and the history starts with the person.
    json::Value out = json::Value::Arr();
    std::string pendRole, pendText;
    auto flush = [&]() {
        if (pendRole.empty() || pendText.empty()) { pendRole.clear(); pendText.clear(); return; }
        out.Push(json::Value::Obj().Set("role", json::Value::Str(pendRole)).Set("content", json::Value::Str(pendText)));
        pendRole.clear(); pendText.clear();
    };
    for (std::size_t i = 0; i < messages.size() && i < upTo; ++i) {
        const Message& m = messages[i];
        if (m.role == Message::Role::Notice || m.streaming || (m.role == Message::Role::Assistant && (m.failed || m.text.empty()))) continue;
        const std::string role = m.role == Message::Role::User ? "user" : "assistant";
        if (out.array.empty() && pendRole.empty() && role != "user") continue;
        if (role != pendRole) flush();
        pendRole = role;
        if (!pendText.empty()) pendText += "\n\n";
        pendText += m.text;
    }
    flush();
    return out;
}

std::size_t Conversation::LastUserIndex() const {
    for (std::size_t i = messages.size(); i-- > 0;) if (messages[i].role == Message::Role::User) return i;
    return static_cast<std::size_t>(-1);
}

std::string Conversation::SessionBefore(std::size_t userIndex) const {
    for (const auto& b : sessionBefore) if (b.first == userIndex) return b.second;
    return std::string();
}

std::string TitleFrom(const std::string& text, std::size_t maxChars) {
    std::string t;
    for (char c : text) { if (c == '\n' || c == '\r') { if (!t.empty()) break; continue; } t.push_back(c); }
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t.size() <= maxChars) return t.empty() ? std::string("New chat") : t;
    std::size_t cut = maxChars;
    while (cut > 0 && (static_cast<unsigned char>(t[cut]) & 0xC0) == 0x80) --cut;   // not inside a UTF-8 character
    const std::size_t sp = t.rfind(' ', cut);
    if (sp != std::string::npos && sp > maxChars / 2) cut = sp;
    return t.substr(0, cut) + "...";
}

bool PrepareRetry(Conversation& c, std::string& question) {
    const std::size_t u = c.LastUserIndex();
    if (u == static_cast<std::size_t>(-1)) return false;
    question = c.messages[u].text;
    c.messages.erase(c.messages.begin() + (std::ptrdiff_t)u, c.messages.end());
    return true;
}

bool PrepareEdit(Conversation& c, std::size_t userIndex, std::string& question) {
    if (userIndex >= c.messages.size() || c.messages[userIndex].role != Message::Role::User) return false;
    question = c.messages[userIndex].text;
    c.messages.erase(c.messages.begin() + (std::ptrdiff_t)userIndex, c.messages.end());
    return true;
}

// ---- ChatStore ---------------------------------------------------------------------------------------------------------

namespace {
namespace fs = std::filesystem;
bool SafeId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
    return true;
}
fs::path ChatFile(const std::string& folder, const std::string& id) { return fs::u8path(folder) / fs::u8path(id + ".json"); }
}  // namespace

std::size_t ChatStore::Load() {
    m_chats.clear();
    if (m_folder.empty()) return 0;
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(m_folder), ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".json") continue;
        std::ifstream f(it->path(), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        json::Value v;
        Conversation c;
        if (json::Parse(ss.str(), v) && Conversation::FromJson(v, c) && SafeId(c.id) && !Find(c.id)) m_chats.push_back(std::move(c));
    }
    const std::vector<const Conversation*> order = Ordered();
    m_current = order.empty() ? std::string() : order.front()->id;
    return m_chats.size();
}

bool ChatStore::Save(const Conversation& c) const {
    if (m_folder.empty() || !SafeId(c.id)) return false;
    std::error_code ec;
    fs::create_directories(fs::u8path(m_folder), ec);
    const fs::path path = ChatFile(m_folder, c.id);
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        const std::string text = json::Write(c.ToJson());
        f.write(text.data(), (std::streamsize)text.size());
        if (!f) return false;
    }
    fs::rename(tmp, path, ec);
    if (ec) { fs::remove(path, ec); ec.clear(); fs::rename(tmp, path, ec); }
    return !ec;
}

void ChatStore::SaveAll() const { for (const Conversation& c : m_chats) Save(c); }

Conversation& ChatStore::New(std::int64_t now) {
    static std::mt19937 rng{std::random_device{}()};
    Conversation c;
    char id[48];
    std::snprintf(id, sizeof id, "c%lld-%04x", (long long)now, (unsigned)(rng() & 0xFFFF));
    c.id = id;
    while (Find(c.id)) c.id += "x";
    c.title = "New chat";
    c.created = c.updated = now;
    m_chats.push_back(std::move(c));
    m_current = m_chats.back().id;
    return m_chats.back();
}

Conversation* ChatStore::Find(const std::string& id) {
    for (Conversation& c : m_chats) if (c.id == id) return &c;
    return nullptr;
}

Conversation* ChatStore::Current() { return Find(m_current); }

bool ChatStore::Rename(const std::string& id, const std::string& title) {
    Conversation* c = Find(id);
    if (!c) return false;
    std::string t = TitleFrom(title, 80);
    c->title = t;
    c->titleSet = true;
    Save(*c);
    return true;
}

bool ChatStore::Delete(const std::string& id) {
    auto it = std::find_if(m_chats.begin(), m_chats.end(), [&](const Conversation& c) { return c.id == id; });
    if (it == m_chats.end()) return false;
    if (!m_folder.empty() && SafeId(id)) { std::error_code ec; fs::remove(ChatFile(m_folder, id), ec); }
    m_chats.erase(it);
    if (m_current == id) {
        const std::vector<const Conversation*> order = Ordered();
        m_current = order.empty() ? std::string() : order.front()->id;
    }
    return true;
}

void ChatStore::Clear() {
    if (!m_folder.empty()) {
        std::error_code ec;
        std::vector<fs::path> files;
        for (fs::directory_iterator it(fs::u8path(m_folder), ec), end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".json" || it->path().extension() == ".tmp") files.push_back(it->path());
        for (const fs::path& p : files) fs::remove(p, ec);
    }
    m_chats.clear();
    m_current.clear();
}

std::vector<const Conversation*> ChatStore::Ordered() const {
    std::vector<const Conversation*> v;
    for (const Conversation& c : m_chats) v.push_back(&c);
    std::stable_sort(v.begin(), v.end(), [](const Conversation* a, const Conversation* b) {
        return a->updated != b->updated ? a->updated > b->updated : a->created > b->created;
    });
    return v;
}

// ---- Markdown ----------------------------------------------------------------------------------------------------------

std::vector<Span> ParseInline(std::string_view t) {
    // `code` first (nothing inside it is emphasis), then ** / __ (bold) and * / _ (italic) that open and close on the
    // same line; an unmatched marker is plain text (so 2 * 3 stays as it is).
    std::vector<Span> out;
    bool bold = false, italic = false;
    std::string cur;
    auto push = [&](bool code = false) {
        if (cur.empty()) return;
        Span s;
        s.text = cur; s.bold = bold; s.italic = italic; s.code = code;
        if (!out.empty() && !code && !out.back().code && out.back().bold == bold && out.back().italic == italic) out.back().text += cur;
        else out.push_back(std::move(s));
        cur.clear();
    };
    auto closes = [&](std::size_t from, std::string_view mark) {
        const std::size_t e = t.find(mark, from);
        return e != std::string_view::npos && e > from;
    };
    for (std::size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '\\' && i + 1 < t.size() && std::ispunct(static_cast<unsigned char>(t[i + 1]))) { cur.push_back(t[i + 1]); i += 2; continue; }
        if (c == '`') {
            std::size_t n = 1;
            while (i + n < t.size() && t[i + n] == '`') ++n;
            const std::string fence(n, '`');
            const std::size_t e = t.find(fence, i + n);
            if (e != std::string_view::npos) {
                push();
                std::string code(t.substr(i + n, e - i - n));
                if (code.size() >= 2 && code.front() == ' ' && code.back() == ' ') code = code.substr(1, code.size() - 2);
                cur = code;
                push(true);
                i = e + n;
                continue;
            }
            cur.append(fence);
            i += n;
            continue;
        }
        if ((c == '*' || c == '_') && i + 1 < t.size() && t[i + 1] == c) {
            const std::string_view mark = c == '*' ? "**" : "__";
            if (bold || closes(i + 2, mark)) { push(); bold = !bold; i += 2; continue; }
        } else if (c == '*' || c == '_') {
            const bool wordInside = c == '_' && i > 0 && std::isalnum(static_cast<unsigned char>(t[i - 1]));   // snake_case
            const bool next = i + 1 < t.size() && t[i + 1] != ' ';
            if (!wordInside && (italic || (next && closes(i + 1, std::string_view(&t[i], 1))))) { push(); italic = !italic; ++i; continue; }
        }
        cur.push_back(c);
        ++i;
    }
    push();
    return out;
}

namespace {
std::size_t Indent(std::string_view l) {
    std::size_t n = 0;
    for (char c : l) { if (c == ' ') ++n; else if (c == '\t') n += 4; else break; }
    return n;
}
}  // namespace

std::vector<MdBlock> ParseMarkdown(std::string_view text) {
    std::vector<MdBlock> out;
    std::vector<std::string_view> lines;
    for (std::size_t s = 0; s <= text.size();) {
        std::size_t e = text.find('\n', s);
        if (e == std::string_view::npos) e = text.size();
        std::string_view l = text.substr(s, e - s);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        lines.push_back(l);
        s = e + 1;
        if (e == text.size()) break;
    }
    auto addPara = [&](MdBlock::Kind k, std::string_view body, int level = 0, std::string marker = std::string()) {
        MdBlock b;
        b.kind = k; b.level = level; b.marker = std::move(marker);
        b.text.assign(body);
        b.spans = ParseInline(body);
        out.push_back(std::move(b));
    };
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string_view raw = lines[i];
        const std::string_view l = str::SkipSpacesTabs(raw);
        if (l.empty()) continue;
        if (l.rfind("```", 0) == 0 || l.rfind("~~~", 0) == 0) {   // fenced code
            const char f = l[0];
            MdBlock b;
            b.kind = MdBlock::Kind::Code;
            std::string_view lang = l;
            while (!lang.empty() && lang.front() == f) lang.remove_prefix(1);
            lang = str::SkipSpacesTabs(lang);
            b.lang.assign(lang.substr(0, lang.find(' ')));
            b.open = true;
            std::string code;
            for (++i; i < lines.size(); ++i) {
                const std::string_view cl = str::SkipSpacesTabs(lines[i]);
                if (cl.size() >= 3 && cl[0] == f && cl[1] == f && cl[2] == f && str::SkipSpacesTabs(cl.substr(3)).empty()) { b.open = false; break; }
                code.append(lines[i]);
                code.push_back('\n');
            }
            if (!code.empty()) code.pop_back();
            b.text = std::move(code);
            out.push_back(std::move(b));
            continue;
        }
        if (l[0] == '#') {   // heading
            std::size_t n = 0;
            while (n < l.size() && l[n] == '#') ++n;
            if (n <= 6 && (n == l.size() || l[n] == ' ')) {
                std::string_view body = str::SkipSpacesTabs(l.substr(n));
                while (!body.empty() && (body.back() == '#' || body.back() == ' ')) body.remove_suffix(1);
                addPara(MdBlock::Kind::Heading, body, (int)n);
                continue;
            }
        }
        if ((l[0] == '-' || l[0] == '*' || l[0] == '_') && l.size() >= 3) {   // --- *** ___
            bool rule = true;
            int count = 0;
            for (char c : l) { if (c == l[0]) ++count; else if (c != ' ') { rule = false; break; } }
            if (rule && count >= 3) { MdBlock b; b.kind = MdBlock::Kind::Rule; out.push_back(std::move(b)); continue; }
        }
        if (l[0] == '>') {
            std::string_view body = l.substr(1);
            if (!body.empty() && body[0] == ' ') body.remove_prefix(1);
            addPara(MdBlock::Kind::Quote, body);
            continue;
        }
        const int level = (int)(Indent(raw) / 2);
        if ((l[0] == '-' || l[0] == '*' || l[0] == '+') && l.size() >= 2 && l[1] == ' ') {
            addPara(MdBlock::Kind::Bullet, str::SkipSpacesTabs(l.substr(2)), level);
            continue;
        }
        {   // 1. / 1)
            std::size_t n = 0;
            while (n < l.size() && n < 9 && std::isdigit(static_cast<unsigned char>(l[n]))) ++n;
            if (n > 0 && n + 1 < l.size() && (l[n] == '.' || l[n] == ')') && l[n + 1] == ' ') {
                addPara(MdBlock::Kind::Numbered, str::SkipSpacesTabs(l.substr(n + 2)), level, std::string(l.substr(0, n + 1)));
                continue;
            }
        }
        // A paragraph: the following plain lines join it (a single line break is a space, as in Markdown).
        std::string para(l);
        while (i + 1 < lines.size()) {
            const std::string_view nx = str::SkipSpacesTabs(lines[i + 1]);
            if (nx.empty() || nx[0] == '#' || nx[0] == '>' || nx.rfind("```", 0) == 0 || nx.rfind("~~~", 0) == 0) break;
            if ((nx[0] == '-' || nx[0] == '*' || nx[0] == '+') && nx.size() >= 2 && nx[1] == ' ') break;
            std::size_t n = 0;
            while (n < nx.size() && n < 9 && std::isdigit(static_cast<unsigned char>(nx[n]))) ++n;
            if (n > 0 && n + 1 < nx.size() && (nx[n] == '.' || nx[n] == ')') && nx[n + 1] == ' ') break;
            para += ' ';
            para.append(nx);
            ++i;
        }
        addPara(MdBlock::Kind::Paragraph, para);
    }
    return out;
}

std::vector<std::string> CodeBlocks(std::string_view text) {
    std::vector<std::string> v;
    for (const MdBlock& b : ParseMarkdown(text)) if (b.kind == MdBlock::Kind::Code) v.push_back(b.text);
    return v;
}

// ---- Settings ----------------------------------------------------------------------------------------------------------

unsigned ToolGroupOf(const std::string& command) {
    const std::string g = command.substr(0, command.find('.'));
    for (const char* s : {"scene", "object", "transform", "component", "prefab", "selection", "light", "material", "viewport", "undo", "camera"})
        if (g == s) return kGroupScene;
    for (const char* s : {"play", "physics", "nav", "test", "input"}) if (g == s) return kGroupPlay;
    for (const char* s : {"anim", "animgraph", "timeline", "model", "modeling"}) if (g == s) return kGroupAnimation;
    for (const char* s : {"script", "vs", "api"}) if (g == s) return kGroupScripts;
    for (const char* s : {"project", "asset", "file", "build", "package", "assets"}) if (g == s) return kGroupProject;
    if (g == "ui") return kGroupUi;
    return kGroupOther;
}

const char* ToolGroupName(unsigned g) {
    switch (g) {
    case kGroupScene: return "Scene and objects";
    case kGroupPlay: return "Play, physics and navigation";
    case kGroupAnimation: return "Animation and modeling";
    case kGroupScripts: return "Scripts and visual scripts";
    case kGroupProject: return "Project, files and builds";
    case kGroupUi: return "Game UI";
    case kGroupOther: return "Everything else (terrain, menu items, log, jobs)";
    default: return "?";
    }
}

bool ChatSettings::ToolAllowed(const std::string& command, bool mutates) const {
    if (toolMode == ToolMode::ChatOnly) return false;
    if (toolMode == ToolMode::LookOnly && mutates) return false;
    // automation.describe and the read-only log stay whatever the groups say: they let Claude learn what exists.
    if (command == "automation.describe" || command == "automation.list") return true;
    return (toolGroups & ToolGroupOf(command)) != 0;
}

std::string ChatSettings::PromptAddendum() const {
    std::string s;
    if (style == 0) s += "Keep answers short: a few sentences or a short list.\n";
    else if (style == 2) s += "Give detailed answers with explanations and examples where they help.\n";
    if (toolMode == ToolMode::ChatOnly) s += "You have no tools in this chat: answer from what the person tells you, and say what they could do in the editor.\n";
    else if (toolMode == ToolMode::LookOnly) s += "You may only look (read-only tools); do not try to change anything. Say what the person could change.\n";
    if (!instructions.empty()) s += "The person's own instructions for this chat:\n" + instructions + "\n";
    return s;
}

namespace {
std::string EscapeLine(const std::string& v) {
    std::string o;
    for (char c : v) { if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else if (c == '\r') continue; else o.push_back(c); }
    return o;
}
std::string UnescapeLine(const std::string& v) {
    std::string o;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size()) { ++i; o.push_back(v[i] == 'n' ? '\n' : v[i]); }
        else o.push_back(v[i]);
    }
    return o;
}
const char* ModeName(ToolMode m) { return m == ToolMode::ChatOnly ? "chat" : m == ToolMode::LookOnly ? "look" : "change"; }
}  // namespace

std::string SaveSettingsText(const ChatSettings& s) {
    const std::string t = numparse::FixedText(s.temperature, 2);
    const std::string f = numparse::FixedText(s.fontScale, 2);
    std::string o;
    o += "style=" + std::to_string(s.style) + "\n";
    o += "instructions=" + EscapeLine(s.instructions) + "\n";
    o += std::string("use_temperature=") + (s.useTemperature ? "1" : "0") + "\n";
    o += std::string("temperature=") + t + "\n";
    o += std::string("font_scale=") + f + "\n";
    o += std::string("enter_sends=") + (s.enterSends ? "1" : "0") + "\n";
    o += std::string("save_history=") + (s.saveHistory ? "1" : "0") + "\n";
    o += std::string("show_steps=") + (s.showSteps ? "1" : "0") + "\n";
    o += std::string("show_usage=") + (s.showUsage ? "1" : "0") + "\n";
    o += std::string("show_times=") + (s.showTimes ? "1" : "0") + "\n";
    o += std::string("tool_mode=") + ModeName(s.toolMode) + "\n";
    o += "tool_groups=" + std::to_string(s.toolGroups) + "\n";
    o += "effort=" + EscapeLine(s.effort) + "\n";
    o += std::string("stream=") + (s.stream ? "1" : "0") + "\n";
    o += std::string("tool_search=") + (s.toolSearch ? "1" : "0") + "\n";
    return o;
}

void LoadSettingsText(const std::string& text, ChatSettings& s) {
    // strtod's rules on the value's text up to a NUL byte (numparse: the same on Windows), clamped; NaN stays NaN, so the
    // whole numbers go through SafeInt / SafeUInt32 (NaN is 0).
    auto num = [](const std::string& v, double lo, double hi, double def) {
        double d = 0.0;
        if (numparse::ReadDouble(std::string_view(v.c_str()), d) == 0) return def;
        return d < lo ? lo : d > hi ? hi : d;
    };
    str::ForEachKeyValueLine(text, [&](const std::string& k, const std::string& v) {
        if (k == "style") s.style = SafeInt(num(v, 0, 2, 1));
        else if (k == "instructions") s.instructions = UnescapeLine(v);
        else if (k == "use_temperature") s.useTemperature = v == "1";
        else if (k == "temperature") s.temperature = (float)num(v, 0, 1, 1);
        else if (k == "font_scale") s.fontScale = (float)num(v, 0.8, 1.6, 1);
        else if (k == "enter_sends") s.enterSends = v == "1";
        else if (k == "save_history") s.saveHistory = v == "1";
        else if (k == "show_steps") s.showSteps = v == "1";
        else if (k == "show_usage") s.showUsage = v == "1";
        else if (k == "show_times") s.showTimes = v == "1";
        else if (k == "tool_mode") s.toolMode = v == "chat" ? ToolMode::ChatOnly : v == "look" ? ToolMode::LookOnly : ToolMode::LookAndChange;
        else if (k == "tool_groups") s.toolGroups = SafeUInt32(num(v, 0, kGroupAll, kGroupAll)) & kGroupAll;
        else if (k == "effort") {
            const std::string e = UnescapeLine(v);
            s.effort = (e == "low" || e == "medium" || e == "high" || e == "xhigh" || e == "max") ? e : std::string();
        }
        else if (k == "stream") s.stream = v == "1";
        else if (k == "tool_search") s.toolSearch = v == "1";
    });
}

bool SaveSettingsFile(const std::string& path, const ChatSettings& s) {
    std::error_code ec;
    const fs::path p = fs::u8path(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const std::string t = SaveSettingsText(s);
    f.write(t.data(), (std::streamsize)t.size());
    return bool(f);
}

bool LoadSettingsFile(const std::string& path, ChatSettings& s) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    LoadSettingsText(ss.str(), s);
    return true;
}

std::string Grouped(long long n) {
    const bool neg = n < 0;
    std::string d = std::to_string(neg ? -n : n), out;
    for (std::size_t i = 0; i < d.size(); ++i) { if (i && (d.size() - i) % 3 == 0) out += ','; out += d[i]; }
    return neg ? "-" + out : out;
}

std::string UsageLine(const Message& m) {
    const Usage& u = m.usage;
    if (u.Total() == 0) return std::string();
    std::string s = "in " + Grouped(u.input + u.cacheWrite);
    if (u.cacheRead) s += " \xC2\xB7 cached " + Grouped(u.cacheRead);
    s += " \xC2\xB7 out " + Grouped(u.output);
    if (m.onPlan) s += " \xC2\xB7 on your Claude plan";
    else if (m.costUsd > 0) s += " \xC2\xB7 about $" + numparse::FixedText(m.costUsd, 3);
    return s;
}

} // namespace okay::automation::chat
