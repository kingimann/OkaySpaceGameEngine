// Script Editor: the client of `okayscript lsp` (ScriptIdeLanguageServer.hpp). Written from the Language Server Protocol
// specification 3.17 (the base protocol's headers, JSON-RPC 2.0 messages, the lifecycle, text synchronization by whole texts,
// publishDiagnostics, completion and hover, UTF-16 positions) and RFC 8089 (file URIs); our own code (rule 19a).
#include "ScriptIdeLanguageServer.hpp"

#include "../tools/okay-cli/Process.hpp"   // okaycli::Child: okay's one process starter, with a pipe to the program's input
#include "OkayThreads.hpp"                  // the worker thread and its lock (CLAUDE.md rule 21a: no <thread> or <mutex>)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>

namespace scriptide {

// ---- the pieces with no program behind them -------------------------------------------------------------------------------------

namespace lsp {

std::string Frame(const std::string& json) { return "Content-Length: " + std::to_string(json.size()) + "\r\n\r\n" + json; }

void FrameReader::Feed(std::string_view bytes) {
    if (!broken_) buf_.append(bytes.data(), bytes.size());
}

bool FrameReader::Next(std::string& body) {
    if (broken_) return false;
    const std::size_t end = buf_.find("\r\n\r\n");
    if (end == std::string::npos) {
        if (buf_.size() > 64 * 1024) broken_ = true;   // headers are a few dozen bytes; this is not the protocol
        return false;
    }
    long long length = -1;
    for (std::size_t at = 0; at < end;) {   // the header lines: only Content-Length matters (its name in any case)
        std::size_t le = buf_.find("\r\n", at);
        if (le == std::string::npos || le > end) le = end;
        const std::string line = buf_.substr(at, le - at);
        static const char kName[] = "content-length:";
        const std::size_t n = sizeof kName - 1;
        if (line.size() > n) {
            bool match = true;
            for (std::size_t i = 0; i < n && match; ++i) match = std::tolower((unsigned char)line[i]) == kName[i];
            if (match) {
                std::size_t k = n;
                while (k < line.size() && line[k] == ' ') ++k;
                long long v = 0;
                bool digits = false;
                while (k < line.size() && std::isdigit((unsigned char)line[k]) && v < (1LL << 40)) { v = v * 10 + (line[k++] - '0'); digits = true; }
                if (digits) length = v;
            }
        }
        at = le + 2;
    }
    if (length < 0 || length > (64LL << 20)) { broken_ = true; return false; }
    const std::size_t start = end + 4;
    if (buf_.size() - start < (std::size_t)length) return false;
    body = buf_.substr(start, (std::size_t)length);
    buf_.erase(0, start + (std::size_t)length);
    return true;
}

std::string FileUri(const std::string& path) {
    std::string p = path;
    std::replace(p.begin(), p.end(), '\\', '/');
    std::string out = "file://";
    if (p.size() >= 2 && std::isalpha((unsigned char)p[0]) && p[1] == ':') out += '/';   // C:/x -> file:///C:/x
    static const char* const kHex = "0123456789ABCDEF";
    for (unsigned char c : p) {
        if (std::isalnum(c) || std::strchr("/-._~:", c)) out += (char)c;
        else { out += '%'; out += kHex[c >> 4]; out += kHex[c & 15]; }
    }
    return out;
}

std::string LineOf(const std::string& text, int line0) {
    if (line0 < 0) return std::string();
    std::size_t at = 0;
    for (int k = 0; k < line0; ++k) {
        at = text.find('\n', at);
        if (at == std::string::npos) return std::string();
        ++at;
    }
    std::size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    if (end > at && text[end - 1] == '\r') --end;
    return text.substr(at, end - at);
}

namespace {
// The byte length of the UTF-8 sequence that starts with `c` (a stray continuation byte counts as one).
int SeqLen(unsigned char c) { return c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1; }
} // namespace

int Utf16Units(const std::string& line, int bytes) {
    int units = 0;
    for (int i = 0; i < bytes && i < (int)line.size();) {
        const int n = SeqLen((unsigned char)line[(std::size_t)i]);
        units += n == 4 ? 2 : 1;   // a 4-byte sequence is a surrogate pair in UTF-16
        i += n;
    }
    return units;
}

int BytesOfUtf16(const std::string& line, int units) {
    int i = 0, u = 0;
    while (i < (int)line.size() && u < units) {
        const int n = SeqLen((unsigned char)line[(std::size_t)i]);
        u += n == 4 ? 2 : 1;
        i = std::min((int)line.size(), i + n);
    }
    return i;
}

namespace {
int IntOf(const okay::json::Value* v) { return v && v->IsNumber() ? (int)v->number : 0; }
std::string TextOf(const okay::json::Value* v) {
    if (!v) return std::string();
    if (v->IsString()) return v->string;
    if (v->IsNumber()) { char b[32]; std::snprintf(b, sizeof b, "%.0f", v->number); return b; }
    return std::string();
}
} // namespace

std::vector<Diagnostic> DiagnosticsFrom(const okay::json::Value& params, const std::string& text, bool moduleFile) {
    std::vector<Diagnostic> out;
    const okay::json::Value* list = params.Get("diagnostics");
    if (!list || !list->IsArray()) return out;
    for (const okay::json::Value& d : list->array) {
        if (!d.IsObject()) continue;
        Diagnostic p;
        const okay::json::Value* range = d.Get("range");
        const okay::json::Value* start = range ? range->Get("start") : nullptr;
        const int line0 = start ? std::max(0, IntOf(start->Get("line"))) : 0;
        const int ch = start ? std::max(0, IntOf(start->Get("character"))) : 0;
        p.line = line0 + 1;
        p.col = BytesOfUtf16(LineOf(text, line0), ch) + 1;
        const int sev = IntOf(d.Get("severity"));   // 1 error, 2 warning, 3 information, 4 hint (none: an error)
        p.severity = sev == 2 ? 1 : sev >= 3 ? 2 : 0;
        const std::string code = TextOf(d.Get("code"));
        if (moduleFile && code == "OS2014") continue;   // "nothing to run": a module has no main by design
        p.message = (code.empty() ? std::string() : code + ": ") + TextOf(d.Get("message"));
        p.source = "okayscript";
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<Completion> CompletionsFrom(const okay::json::Value& result) {
    std::vector<Completion> out;
    const okay::json::Value* list = &result;
    if (result.IsObject()) list = result.Get("items");   // a CompletionList
    if (!list || !list->IsArray()) return out;
    for (const okay::json::Value& it : list->array) {
        if (!it.IsObject()) continue;
        Completion c;
        c.label = TextOf(it.Get("label"));
        if (c.label.empty()) continue;
        c.detail = TextOf(it.Get("detail"));
        switch (IntOf(it.Get("kind"))) {   // CompletionItemKind
            case 2: case 4: c.kind = 'm'; break;              // method, constructor
            case 3: c.kind = 'f'; break;                      // function
            case 5: case 10: c.kind = 'p'; break;             // field, property
            case 6: case 12: case 20: case 21: c.kind = 'v'; break;   // variable, value, enum member, constant
            case 7: case 8: case 9: case 13: case 22: case 25: c.kind = 'T'; break;   // class, interface, module, enum, struct, type parameter
            case 14: c.kind = 'k'; break;                     // keyword
            default: break;
        }
        out.push_back(std::move(c));
    }
    return out;
}

std::string HoverTextFrom(const okay::json::Value& result) {
    if (!result.IsObject()) return std::string();
    const okay::json::Value* c = result.Get("contents");
    std::string md;
    if (c && c->IsString()) md = c->string;
    else if (c && c->IsObject()) md = TextOf(c->Get("value"));
    else if (c && c->IsArray()) {
        for (const okay::json::Value& part : c->array) {
            const std::string t = part.IsString() ? part.string : TextOf(part.Get("value"));
            if (!t.empty()) md += (md.empty() ? "" : "\n") + t;
        }
    }
    // the code fences ("```okayscript" and "```") are Markdown's, not the text's
    std::string out, line;
    std::size_t at = 0;
    while (at <= md.size()) {
        std::size_t le = md.find('\n', at);
        if (le == std::string::npos) le = md.size();
        line = md.substr(at, le - at);
        if (line.rfind("```", 0) != 0) out += (out.empty() ? "" : "\n") + line;
        at = le + 1;
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    return out;
}

} // namespace lsp

// ---- the connection ------------------------------------------------------------------------------------------------------

namespace {
double NowSeconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
constexpr int kInitializeId = 0;             // the worker's own requests; the window's start at 1
constexpr int kShutdownId = 1 << 30;
} // namespace

struct LanguageServerClient::Impl {
    // What the window asks for, in order (kept until the server is ready).
    struct Op {
        enum Kind { Open, Change, Close, Request } kind = Open;
        std::string uri, text, method;
        int id = 0, line = 0, character = 0;
    };

    Options opt;
    okay::thr::Mutex* mu = okay::thr::CreateMutex();
    okay::thr::Thread* worker = nullptr;
    std::atomic<bool> quit{false};
    std::atomic<int> nextId{1};
    // under mu
    std::vector<Op> ops;
    std::vector<Event> events;
    State state = State::Off;
    std::string why;

    ~Impl() { okay::thr::DestroyMutex(mu); }

    void lock() { okay::thr::LockMutex(mu); }
    void unlock() { okay::thr::UnlockMutex(mu); }
    void post(Event e) { lock(); events.push_back(std::move(e)); unlock(); }
    void setState(State s, const std::string& text) {
        lock();
        state = s;
        why = text;
        Event e;
        e.kind = Event::StateChanged;
        e.text = text;
        events.push_back(std::move(e));
        unlock();
    }

    // ---- the worker's side ----
    struct Doc { std::string text; int version = 1; };
    std::map<std::string, Doc> docs;   // what the server was told (sent again to a server started again)
    std::unique_ptr<okaycli::Child> child;
    lsp::FrameReader reader;
    std::vector<int> pending;          // requests sent and not answered (answered with null when the server dies)

    bool write(const std::string& json) { return child && child->WriteInput(lsp::Frame(json)); }
    bool notify(const std::string& method, const std::string& params) {
        return write("{\"jsonrpc\":\"2.0\",\"method\":\"" + method + "\",\"params\":" + params + "}");
    }
    bool request(int id, const std::string& method, const std::string& params) {
        return write("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"method\":\"" + method + "\",\"params\":" + params + "}");
    }
    bool sendOpen(const std::string& uri, const Doc& d) {
        return notify("textDocument/didOpen", "{\"textDocument\":{\"uri\":" + okay::json::Quoted(uri) +
                                                  ",\"languageId\":\"okayscript\",\"version\":" + std::to_string(d.version) +
                                                  ",\"text\":" + okay::json::Quoted(d.text) + "}}");
    }
    void apply(const Op& op) {
        const std::string td = "{\"uri\":" + okay::json::Quoted(op.uri);
        switch (op.kind) {
            case Op::Open: {
                if (docs.count(op.uri)) { Op c = op; c.kind = Op::Change; apply(c); return; }
                Doc& d = docs[op.uri];
                d.text = op.text;
                sendOpen(op.uri, d);
                break;
            }
            case Op::Change: {
                auto it = docs.find(op.uri);
                if (it == docs.end()) { Op o = op; o.kind = Op::Open; apply(o); return; }
                it->second.text = op.text;
                ++it->second.version;
                notify("textDocument/didChange", "{\"textDocument\":" + td + ",\"version\":" + std::to_string(it->second.version) +
                                                     "},\"contentChanges\":[{\"text\":" + okay::json::Quoted(op.text) + "}]}");
                break;
            }
            case Op::Close:
                if (docs.erase(op.uri)) notify("textDocument/didClose", "{\"textDocument\":" + td + "}}");
                break;
            case Op::Request:
                pending.push_back(op.id);
                request(op.id, op.method, "{\"textDocument\":" + td + "},\"position\":{\"line\":" + std::to_string(op.line) +
                                              ",\"character\":" + std::to_string(op.character) + "}}");
                break;
        }
    }
    void answerPendingWithNull() {
        for (int id : pending) { Event e; e.kind = Event::Response; e.id = id; post(std::move(e)); }
        pending.clear();
    }

    bool startChild(std::string& error) {
        child.reset(new okaycli::Child());
        reader = lsp::FrameReader();
        std::vector<std::string> argv = {opt.program};
        argv.insert(argv.end(), opt.arguments.begin(), opt.arguments.end());
        if (!child->StartWithInput(argv, opt.workDir, error)) { child.reset(); return false; }
        return request(kInitializeId, "initialize",
                       "{\"processId\":null,\"rootUri\":null,\"capabilities\":{},\"initializationOptions\":{\"fileKind\":" +
                           okay::json::Quoted(opt.fileKind) + "}}");
    }

    // One message from the server. True when it was the answer to `initialize`.
    bool handle(const std::string& body, bool& shutdownAnswered) {
        okay::json::Value msg;
        if (!okay::json::Parse(body, msg) || !msg.IsObject()) return false;
        const okay::json::Value* id = msg.Get("id");
        const okay::json::Value* method = msg.Get("method");
        if (method && method->IsString()) {
            if (method->string == "textDocument/publishDiagnostics") {
                const okay::json::Value* params = msg.Get("params");
                const okay::json::Value* uri = params ? params->Get("uri") : nullptr;
                if (params && uri && uri->IsString()) {
                    Event e;
                    e.kind = Event::Diagnostics;
                    e.uri = uri->string;
                    e.value = *params;
                    post(std::move(e));
                }
            }
            // a request of the server's own (none are used): answered "not supported", so it never waits for us
            if (id && !id->IsNull())
                write("{\"jsonrpc\":\"2.0\",\"id\":" + okay::json::Write(*id) + ",\"error\":{\"code\":-32601,\"message\":\"not supported\"}}");
            return false;
        }
        if (!id || !id->IsNumber()) return false;
        const int n = (int)id->number;
        if (n == kInitializeId) return msg.Get("result") != nullptr;
        if (n == kShutdownId) { shutdownAnswered = true; return false; }
        pending.erase(std::remove(pending.begin(), pending.end(), n), pending.end());
        Event e;
        e.kind = Event::Response;
        e.id = n;
        if (const okay::json::Value* r = msg.Get("result")) e.value = *r;
        post(std::move(e));
        return false;
    }

    // Read what the server wrote. False when it has ended.
    bool read(bool& initialized, bool& shutdownAnswered, bool& any) {
        std::string out, err;
        const bool alive = child->Poll(out, err);
        if (!out.empty()) {
            any = true;
            reader.Feed(out);
            std::string body;
            while (reader.Next(body)) if (handle(body, shutdownAnswered)) initialized = true;
        }
        return alive && !reader.Broken();
    }

    void shutdownChild() {
        if (!child) return;
        if (child->Running()) {
            bool init = false, done = false, any = false;
            if (request(kShutdownId, "shutdown", "null")) {
                const double until = NowSeconds() + 0.5;
                while (!done && NowSeconds() < until && read(init, done, any)) okay::thr::SleepMs(5);
            }
            notify("exit", "null");
            child->CloseInput();
            const double until = NowSeconds() + 0.5;
            while (NowSeconds() < until && read(init, done, any)) okay::thr::SleepMs(5);
            if (child->Running()) child->Stop();
        }
        child.reset();
    }

    void run() {
        int deaths = 0;
        while (!quit.load()) {
            std::string error;
            const double started = NowSeconds();
            setState(State::Starting, "Starting the OkayScript language server (" + opt.program + ")");
            if (!startChild(error)) {
                shutdownChild();
                setState(State::Failed, "The OkayScript language server could not be started: " + (error.empty() ? std::string("no answer") : error));
                return;
            }
            bool ready = false, shutdownAnswered = false;
            std::string ended;
            while (!quit.load()) {
                bool any = false, initialized = false;
                if (!read(initialized, shutdownAnswered, any)) {
                    ended = reader.Broken() ? "wrote something that is not the protocol" : "stopped (exit code " + std::to_string(child->ExitCode()) + ")";
                    break;
                }
                if (initialized && !ready) {   // the spec's order: initialized, then the documents, then requests
                    ready = true;
                    notify("initialized", "{}");
                    for (const auto& kv : docs) sendOpen(kv.first, kv.second);
                    setState(State::Ready, "The OkayScript language server is ready");
                }
                if (!ready && NowSeconds() - started > opt.answerMs / 1000.0) { ended = "did not answer"; break; }
                if (ready) {
                    std::vector<Op> todo;
                    lock(); todo.swap(ops); unlock();
                    for (const Op& op : todo) apply(op);
                    any = any || !todo.empty();
                }
                if (!any) okay::thr::SleepMs(5);
            }
            if (quit.load()) break;
            // it died: say so, answer what it was asked with null, and start it again (a few times in a row at most)
            shutdownChild();
            answerPendingWithNull();
            if (NowSeconds() - started > 30.0) deaths = 0;
            if (++deaths > opt.maxRestarts) {
                setState(State::Failed, "The OkayScript language server " + ended + " " + std::to_string(deaths) +
                                            " times in a row; compiled files are not checked until the Script Editor opens again");
                return;
            }
            setState(State::Starting, "The OkayScript language server " + ended + "; starting it again");
            for (int i = 0; i < 50 * deaths && !quit.load(); ++i) okay::thr::SleepMs(10);   // 0.5 s, then 1 s, then 1.5 s
        }
        shutdownChild();
        answerPendingWithNull();
    }
    std::atomic<bool> finished{false};
    static int Main(void* p) {
        Impl* im = static_cast<Impl*>(p);
        im->run();
        im->finished = true;
        return 0;
    }
};

LanguageServerClient::LanguageServerClient() : m(new Impl()) {}
LanguageServerClient::~LanguageServerClient() { Stop(); }

bool LanguageServerClient::Start(const Options& options) {
    if (m->worker) return true;
    m->opt = options;
    m->quit = false;
    m->worker = okay::thr::CreateThread(&Impl::Main, "okayscript-lsp", m.get());
    if (!m->worker) { m->setState(State::Failed, "could not start a thread for the OkayScript language server"); return false; }
    return true;
}

void LanguageServerClient::RequestStop() { m->quit = true; }
bool LanguageServerClient::Finished() const { return !m->worker || m->finished.load(); }

void LanguageServerClient::Stop() {
    if (!m->worker) return;
    m->quit = true;
    okay::thr::WaitThread(m->worker, nullptr);
    m->worker = nullptr;
    m->lock();
    m->state = State::Stopped;
    m->ops.clear();
    m->unlock();
}

LanguageServerClient::State LanguageServerClient::GetState() const {
    m->lock();
    const State s = m->state;
    m->unlock();
    return s;
}
std::string LanguageServerClient::Why() const {
    m->lock();
    const std::string w = m->why;
    m->unlock();
    return w;
}
const std::string& LanguageServerClient::Program() const { return m->opt.program; }

// Work is only taken while there is a server to give it to (or one on its way): not before Start, after a failure or Stop.
// Called with the lock held.
static bool Taking(const LanguageServerClient::Impl& im) {
    return im.worker && (im.state == LanguageServerClient::State::Starting || im.state == LanguageServerClient::State::Ready ||
                         im.state == LanguageServerClient::State::Off);
}

void LanguageServerClient::Open(const std::string& uri, const std::string& text) {
    Impl::Op op; op.kind = Impl::Op::Open; op.uri = uri; op.text = text;
    m->lock(); if (Taking(*m)) m->ops.push_back(std::move(op)); m->unlock();
}
void LanguageServerClient::Change(const std::string& uri, const std::string& text) {
    m->lock();
    if (!Taking(*m)) { m->unlock(); return; }
    // a change waiting to be sent is replaced by the newer text (the server reads whole texts)
    for (auto it = m->ops.rbegin(); it != m->ops.rend(); ++it) {
        if (it->uri != uri) continue;
        if (it->kind == Impl::Op::Change || it->kind == Impl::Op::Open) { it->text = text; m->unlock(); return; }
        break;
    }
    Impl::Op op; op.kind = Impl::Op::Change; op.uri = uri; op.text = text;
    m->ops.push_back(std::move(op));
    m->unlock();
}
void LanguageServerClient::Close(const std::string& uri) {
    Impl::Op op; op.kind = Impl::Op::Close; op.uri = uri;
    m->lock(); if (Taking(*m)) m->ops.push_back(std::move(op)); m->unlock();
}
int LanguageServerClient::Request(const std::string& method, const std::string& uri, int line0, int character) {
    Impl::Op op;
    op.kind = Impl::Op::Request;
    op.uri = uri;
    op.method = method;
    op.id = m->nextId.fetch_add(1);
    if (op.id >= kShutdownId - 1) { m->nextId = 1; op.id = m->nextId.fetch_add(1); }
    op.line = line0;
    op.character = character;
    const int id = op.id;
    m->lock();
    const bool taken = Taking(*m);
    if (taken) m->ops.push_back(std::move(op));
    m->unlock();
    return taken ? id : 0;
}
std::vector<LanguageServerClient::Event> LanguageServerClient::Take() {
    std::vector<Event> out;
    m->lock(); out.swap(m->events); m->unlock();
    return out;
}

} // namespace scriptide
