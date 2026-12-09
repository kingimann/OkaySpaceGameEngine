// The Script Editor's compiled OkayScript (shared/ScriptIdeRunKinds.hpp, shared/ScriptIdeLanguageServer.hpp): which files are game
// scripts, programs and module files (real files of the repository), what the okayscript command is asked for each, the starter
// texts of New OkayScript Program / Module, the language server protocol's pieces (frames, file URIs, UTF-16 columns, the
// diagnostics, completion and hover answers), and the client against a stand-in server (this program run with --fake-lsp: it
// answers, dies once and is started again) and, when OKAY_TEST_OKAYSCRIPT names an okayscript built by
// okayscript/native/build.sh, against the real `okayscript lsp` and `okayscript check`.
#include "test_framework.hpp"
#include "ScriptIdeRunKinds.hpp"
#include "ScriptIdeLanguageServer.hpp"
#include "Process.hpp"        // okaycli::SelfPath, Run
#include "OkayThreads.hpp"    // SleepMs

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace fs = std::filesystem;
namespace si = scriptide;
using K = si::RunKind;

namespace {

std::string ReadFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
void WriteFile(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << text;
}

// ---- the stand-in server: this program with --fake-lsp <folder> -----------------------------------------------------------------
// It answers initialize, publishes one error for every opened or changed text that has the word "oops" in it (line and UTF-16
// column of the word), answers completion with two items and hover with a code fence. The first time it sees a text with "CRASH"
// it writes <folder>/crashed and ends with exit code 3, so the client has to start it again; a text with "ALWAYS_CRASH" ends it
// every time.
bool ReadFrame(std::string& body) {
    long long length = -1;
    for (;;) {
        std::string line;
        int c;
        while ((c = std::getchar()) != EOF && c != '\n') line += (char)c;
        if (c == EOF) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) { if (length >= 0) break; continue; }
        if (line.rfind("Content-Length:", 0) == 0) length = std::atoll(line.c_str() + 15);
    }
    body.assign((std::size_t)length, '\0');
    return length == 0 || std::fread(&body[0], 1, body.size(), stdin) == body.size();
}
void WriteFrame(const std::string& json) {
    const std::string f = si::lsp::Frame(json);
    std::fwrite(f.data(), 1, f.size(), stdout);
    std::fflush(stdout);
}
int FakeServer(const std::string& folder) {
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);   // the byte counts are of the bytes as sent: no "\r\n" translation
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::string body;
    while (ReadFrame(body)) {
        okay::json::Value msg;
        if (!okay::json::Parse(body, msg)) continue;
        const okay::json::Value* m = msg.Get("method");
        const okay::json::Value* id = msg.Get("id");
        const std::string method = m && m->IsString() ? m->string : std::string();
        const std::string idText = id ? okay::json::Write(*id) : std::string("null");
        if (method == "initialize") WriteFrame("{\"jsonrpc\":\"2.0\",\"id\":" + idText + ",\"result\":{\"capabilities\":{}}}");
        else if (method == "shutdown") WriteFrame("{\"jsonrpc\":\"2.0\",\"id\":" + idText + ",\"result\":null}");
        else if (method == "exit") return 0;
        else if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
            const okay::json::Value* p = msg.Get("params");
            const okay::json::Value* td = p ? p->Get("textDocument") : nullptr;
            std::string uri = td && td->Get("uri") ? td->Get("uri")->string : std::string(), text;
            if (method == "textDocument/didOpen") text = td && td->Get("text") ? td->Get("text")->string : std::string();
            else if (const okay::json::Value* ch = p ? p->Get("contentChanges") : nullptr; ch && ch->IsArray() && !ch->array.empty())
                text = ch->array.back().Get("text") ? ch->array.back().Get("text")->string : std::string();
            if (text.find("ALWAYS_CRASH") != std::string::npos) return 3;
            std::error_code ec;
            if (text.find("CRASH") != std::string::npos && !fs::exists(fs::u8path(folder) / "crashed", ec)) {
                WriteFile(fs::u8path(folder) / "crashed", "1");
                return 3;
            }
            std::string diags;
            const std::size_t at = text.find("oops");
            if (at != std::string::npos) {
                const std::size_t ls = text.rfind('\n', at);
                const std::size_t start = ls == std::string::npos ? 0 : ls + 1;
                int line = 0;
                for (std::size_t k = 0; k < start; ++k) line += text[k] == '\n';
                const int col = si::lsp::Utf16Units(text.substr(start), (int)(at - start));
                diags = "{\"range\":{\"start\":{\"line\":" + std::to_string(line) + ",\"character\":" + std::to_string(col) +
                        "},\"end\":{\"line\":" + std::to_string(line) + ",\"character\":" + std::to_string(col + 4) +
                        "}},\"severity\":1,\"code\":\"OS2001\",\"message\":\"unknown name `oops`\"}";
            }
            WriteFrame("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":" +
                       okay::json::Quoted(uri) + ",\"diagnostics\":[" + diags + "]}}");
        } else if (method == "textDocument/completion") {
            WriteFrame("{\"jsonrpc\":\"2.0\",\"id\":" + idText + ",\"result\":[{\"label\":\"Sqrt\",\"kind\":3,\"detail\":\"function "
                       "Sqrt(double x) -> double\"},{\"label\":\"Pi\",\"kind\":21}]}");
        } else if (method == "textDocument/hover") {
            WriteFrame("{\"jsonrpc\":\"2.0\",\"id\":" + idText + ",\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":"
                       "\"```okayscript\\nfunction Add(long a, long b) -> long\\n```\\nThe sum.\"}}}");
        } else if (id) {
            WriteFrame("{\"jsonrpc\":\"2.0\",\"id\":" + idText + ",\"error\":{\"code\":-32601,\"message\":\"unknown\"}}");
        }
    }
    return 0;
}

// Pump the client until `done` says so or `ms` pass; every event goes to `all`.
template <class F>
bool PumpUntil(si::LanguageServerClient& c, std::vector<si::LanguageServerClient::Event>& all, int ms, F done) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    for (;;) {
        for (auto& e : c.Take()) all.push_back(std::move(e));
        if (done()) return true;
        if (std::chrono::steady_clock::now() >= until) return false;
        okay::thr::SleepMs(5);
    }
}
const si::LanguageServerClient::Event* LastDiagnostics(const std::vector<si::LanguageServerClient::Event>& all, const std::string& uri) {
    const si::LanguageServerClient::Event* found = nullptr;
    for (const auto& e : all) if (e.kind == si::LanguageServerClient::Event::Diagnostics && e.uri == uri) found = &e;
    return found;
}
const si::LanguageServerClient::Event* ResponseTo(const std::vector<si::LanguageServerClient::Event>& all, int id) {
    for (const auto& e : all) if (e.kind == si::LanguageServerClient::Event::Response && e.id == id) return &e;
    return nullptr;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::string(argv[1]) == "--fake-lsp") return FakeServer(argv[2]);
    const fs::path src = fs::u8path(OKAY_SOURCE_DIR);
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) / ("okay_test_script_ide_compiled_" + std::to_string((long long)std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir, ec);

    TEST_STEP("kinds of files: game scripts, programs, module files");
    {
        // the repository's own files
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "examples/okayscript_native/hello.okay")) == K::Program);
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "examples/okayscript_native/primes.okay")) == K::Program);
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "examples/okayscript_async/async_echo_client.okay")) == K::Program);   // module + main
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "examples/okayscript_old_project/Tools/stats.okay")) == K::Module);
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "okayscript/okay/math.okay")) == K::Module);       // the standard library
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "okayscript/okay/async.okay")) == K::Module);
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "examples/scripting/okayscript/player.okay")) == K::GameScript);
        CHECK(si::DetectRunKind("okayscript", ReadFile(src / "examples/scripting/okayscript/target.okay")) == K::GameScript);
        // every module file of the standard library is a module or a program, never a game script
        int stdFiles = 0, stdGame = 0;
        for (const auto& e : fs::recursive_directory_iterator(src / "okayscript/okay", ec)) {
            if (e.path().extension() != ".okay") continue;
            ++stdFiles;
            if (!si::IsCompiledKind(si::DetectRunKind("okayscript", ReadFile(e.path())))) { ++stdGame; std::cerr << "    game script? " << e.path() << "\n"; }
        }
        CHECK(stdFiles > 10 && stdGame == 0);
        // the rules, one by one
        CHECK(si::DetectRunKind("okayscript", "module m\nfunction F() -> long { return 1 }\n") == K::Module);
        CHECK(si::DetectRunKind("okayscript", "// a library\n\nmodule tools.text\nimport okay.math\n") == K::Module);
        CHECK(si::DetectRunKind("okayscript", "module m\nfunction main() {\n    print(1)\n}\n") == K::Program);
        CHECK(si::DetectRunKind("okayscript", "module m\nvoid main() { print(1) }\n") == K::Program);
        CHECK(si::DetectRunKind("okayscript", "module m\nint main() {\n    return 0\n}\n") == K::Program);
        CHECK(si::DetectRunKind("okayscript", "module m\nstruct S {\n    void main() { }\n}\n") == K::Module);   // a member, not the program's main
        CHECK(si::DetectRunKind("okayscript", "module m\nfunction on_update(dt) {\n}\n") == K::Module);   // a module is compiled, whatever its names
        CHECK(si::DetectRunKind("okayscript", "// module x\nprint(1)\n") == K::Program);   // in a comment: not a module line
        CHECK(si::DetectRunKind("okayscript", "var modules = 1\n") == K::GameScript);
        CHECK(si::DetectRunKind("okayscript", "module\nprint(1)\n") == K::Program);          // no name: not a module line
        CHECK(si::DetectRunKind("okayscript", "print(\"hi\")\n") == K::Program);              // as before
        CHECK(si::DetectRunKind("okayscript", "function on_start() {\n}\nprint(1)\n") == K::GameScript);
        CHECK(si::DetectRunKind("okayscript", "var speed = 3\n") == K::GameScript);
        CHECK(si::DetectRunKind("lua", "module m\n") == K::GameScript);
        CHECK(si::ModuleNameOf("// x\nmodule okay.math\n") == "okay.math" && si::ModuleNameOf("modules = 1\n").empty() &&
              si::ModuleNameOf("module 3x\n").empty() && si::ModuleNameOf("var s = \"module m\"\n").empty());
        CHECK(std::string(si::RunKindName(K::Module)) == "Module" && std::string(si::RunKindName(K::ScriptVm)) == "Script VM");
        for (int k = 0; k <= si::kRunKindLast; ++k) CHECK(std::string(si::RunKindHelp((K)k)).size() > 20);
        CHECK(std::string(si::RunVerb(K::Module)) == "Check" && std::string(si::RunVerb(K::Program)) == "Run");
    }

    TEST_STEP("what the okayscript command is asked");
    {
        using A = si::CompilerAction;
        using V = std::vector<std::string>;
        CHECK(si::CompilerArguments(K::Program, A::Run, "a.okay", {"x", "y z"}) == (V{"run", "a.okay", "x", "y z"}));
        CHECK(si::CompilerArguments(K::Program, A::Check, "a.okay", {"x"}) == (V{"check", "a.okay"}));
        CHECK(si::CompilerArguments(K::Program, A::Build, "a.okay", {"x"}) == (V{"build", "a.okay"}));
        CHECK(si::CompilerArguments(K::ScriptVm, A::Run, "a.okay", {"x"}) == (V{"script", "a.okay", "x"}));
        CHECK(si::CompilerArguments(K::Module, A::Run, "m.okay", {"x"}) == (V{"check", "m.okay", "--emit", "obj"}));   // no main: checked
        CHECK(si::CompilerArguments(K::Module, A::Check, "m.okay") == (V{"check", "m.okay", "--emit", "obj"}));
        CHECK(si::CompilerArguments(K::Module, A::Build, "m.okay") == (V{"build", "m.okay", "--emit", "obj"}));
        CHECK(si::CompilerArguments(K::GameScript, A::Run, "g.okay").empty() && si::CompilerArguments(K::Auto, A::Run, "g.okay").empty());
    }

    TEST_STEP("starter texts of New OkayScript Program and New OkayScript Module");
    const std::string program = si::CompiledStarter(K::Program, "Hello"), module = si::CompiledStarter(K::Module, "Greeter");
    {
        CHECK(si::DetectRunKind("okayscript", program) == K::Program && si::ModuleNameOf(program) == "Hello");
        CHECK(si::DetectRunKind("okayscript", module) == K::Module && si::ModuleNameOf(module) == "Greeter");
        CHECK(program.find("function main()") != std::string::npos && module.find("function main") == std::string::npos);
    }

    TEST_STEP("the protocol's pieces: frames, file URIs, UTF-16 columns");
    {
        namespace L = si::lsp;
        CHECK(L::Frame("{}") == "Content-Length: 2\r\n\r\n{}");
        L::FrameReader r;
        std::string body;
        const std::string two = L::Frame("{\"a\":1}") + "content-length: 10\r\nContent-Type: x\r\n\r\n{\"b\":\"\xC3\xA9\"}";
        for (char c : two.substr(0, 10)) r.Feed(std::string(1, c));   // a byte at a time
        CHECK(!r.Next(body));
        r.Feed(two.substr(10));
        CHECK(r.Next(body) && body == "{\"a\":1}");
        CHECK(r.Next(body) && body == "{\"b\":\"\xC3\xA9\"}");
        CHECK(!r.Next(body) && !r.Broken());
        L::FrameReader bad;
        bad.Feed("Hello: there\r\n\r\n{}");
        CHECK(!bad.Next(body) && bad.Broken());
        CHECK(L::FileUri("/home/me/My Game/a.okay") == "file:///home/me/My%20Game/a.okay");
        CHECK(L::FileUri("C:\\Games\\x#1\\a.okay") == "file:///C:/Games/x%231/a.okay");
        const std::string line = "a\xC3\xA9\xF0\x9F\x98\x80" "b";   // a, e-acute (2 bytes), an emoji (4 bytes, 2 UTF-16 units), b
        CHECK(L::Utf16Units(line, 1) == 1 && L::Utf16Units(line, 3) == 2 && L::Utf16Units(line, 7) == 4 && L::Utf16Units(line, 8) == 5);
        CHECK(L::BytesOfUtf16(line, 2) == 3 && L::BytesOfUtf16(line, 4) == 7 && L::BytesOfUtf16(line, 5) == 8 && L::BytesOfUtf16(line, 99) == 8);
        CHECK(L::LineOf("x\r\ny\nz", 1) == "y" && L::LineOf("x\r\ny", 0) == "x" && L::LineOf("x", 3).empty());

        okay::json::Value v;
        CHECK(okay::json::Parse("{\"uri\":\"file:///a.okay\",\"diagnostics\":[{\"range\":{\"start\":{\"line\":1,\"character\":4}},"
                                "\"severity\":1,\"code\":\"OS2001\",\"message\":\"unknown name `x`\"},{\"range\":{\"start\":{\"line\":0,"
                                "\"character\":0}},\"severity\":2,\"message\":\"unused\"}]}", v));
        const std::vector<si::Diagnostic> ds = L::DiagnosticsFrom(v, "first\n\xC3\xA9\xC3\xA9\xF0\x9F\x98\x80x = 1\n");
        CHECK(ds.size() == 2);
        if (ds.size() == 2) {
            // UTF-16 column 4 on "ee<emoji>x": the bytes before x are 2 + 2 + 4, so x is byte column 9
            CHECK(ds[0].line == 2 && ds[0].col == 9 && ds[0].severity == 0 && ds[0].message == "OS2001: unknown name `x`" && ds[0].source == "okayscript");
            CHECK(ds[1].line == 1 && ds[1].col == 1 && ds[1].severity == 1 && ds[1].message == "unused");
        }
        CHECK(okay::json::Parse("{\"diagnostics\":[{\"severity\":1,\"code\":\"OS2014\",\"message\":\"nothing to run\"}]}", v));
        CHECK(L::DiagnosticsFrom(v, "module m\n").size() == 1 && L::DiagnosticsFrom(v, "module m\n", true).empty());
        CHECK(okay::json::Parse("[{\"label\":\"Sqrt\",\"kind\":3,\"detail\":\"function Sqrt(double x) -> double\"},{\"label\":\"Vec\",\"kind\":22},"
                                "{\"label\":\"\"},{\"label\":\"if\",\"kind\":14}]", v));
        const std::vector<L::Completion> cs = L::CompletionsFrom(v);
        CHECK(cs.size() == 3 && cs[0].label == "Sqrt" && cs[0].kind == 'f' && cs[0].detail.find("double") != std::string::npos &&
              cs[1].kind == 'T' && cs[2].kind == 'k');
        CHECK(okay::json::Parse("{\"isIncomplete\":false,\"items\":[{\"label\":\"x\",\"kind\":6}]}", v));
        CHECK(L::CompletionsFrom(v).size() == 1 && L::CompletionsFrom(v)[0].kind == 'v');
        CHECK(okay::json::Parse("{\"contents\":{\"kind\":\"markdown\",\"value\":\"```okayscript\\nfunction F() -> long\\n```\\nWhat F does.\"}}", v));
        CHECK(L::HoverTextFrom(v) == "function F() -> long\nWhat F does.");
        CHECK(okay::json::Parse("null", v) && L::HoverTextFrom(v).empty());
    }

    TEST_STEP("the client against a stand-in server: diagnostics, completion, hover, a death and a new start, shutdown");
    {
        const std::string self = okaycli::SelfPath();
        CHECK(!self.empty());
        const fs::path fakeDir = dir / "fake";
        fs::create_directories(fakeDir, ec);
        si::LanguageServerClient c;
        si::LanguageServerClient::Options o;
        o.program = self;
        o.arguments = {"--fake-lsp", fakeDir.u8string()};
        std::vector<si::LanguageServerClient::Event> all;
        CHECK(c.Start(o));
        const std::string uri = si::lsp::FileUri((dir / "a.okay").u8string());
        c.Open(uri, "module a\n\xC3\xA9 oops\n");   // queued until the server is ready
        CHECK(PumpUntil(c, all, 10000, [&] { return LastDiagnostics(all, uri) != nullptr; }));
        CHECK(c.GetState() == si::LanguageServerClient::State::Ready);
        if (const auto* e = LastDiagnostics(all, uri)) {
            const std::vector<si::Diagnostic> ds = si::lsp::DiagnosticsFrom(e->value, "module a\n\xC3\xA9 oops\n");
            CHECK(ds.size() == 1 && ds[0].line == 2 && ds[0].col == 4 && ds[0].message == "OS2001: unknown name `oops`");
        }
        // a change: the error goes
        all.clear();
        c.Change(uri, "module a\nfine\n");
        CHECK(PumpUntil(c, all, 10000, [&] { return LastDiagnostics(all, uri) != nullptr; }));
        if (const auto* e = LastDiagnostics(all, uri)) CHECK(si::lsp::DiagnosticsFrom(e->value, "").empty());
        // completion and hover answers come back under their ids
        const int cid = c.Request("textDocument/completion", uri, 1, 2);
        const int hid = c.Request("textDocument/hover", uri, 1, 2);
        CHECK(cid > 0 && hid > 0 && cid != hid);
        CHECK(PumpUntil(c, all, 10000, [&] { return ResponseTo(all, cid) && ResponseTo(all, hid); }));
        if (const auto* e = ResponseTo(all, cid)) CHECK(si::lsp::CompletionsFrom(e->value).size() == 2);
        if (const auto* e = ResponseTo(all, hid)) CHECK(si::lsp::HoverTextFrom(e->value) == "function Add(long a, long b) -> long\nThe sum.");
        // it dies (exit code 3) on a text with CRASH, is started again, gets the open documents again and answers
        all.clear();
        const std::string uri2 = si::lsp::FileUri((dir / "b.okay").u8string());
        c.Open(uri2, "CRASH oops\n");
        bool restarted = false;
        CHECK(PumpUntil(c, all, 15000, [&] {
            for (const auto& e : all) if (e.kind == si::LanguageServerClient::Event::StateChanged && e.text.find("starting it again") != std::string::npos) restarted = true;
            return restarted && LastDiagnostics(all, uri2) != nullptr;
        }));
        CHECK(restarted && c.GetState() == si::LanguageServerClient::State::Ready);
        CHECK(fs::exists(fakeDir / "crashed", ec));
        bool sawA = false;   // a.okay was sent again to the new server: its diagnostics came again
        for (const auto& e : all) sawA = sawA || (e.kind == si::LanguageServerClient::Event::Diagnostics && e.uri == uri);
        CHECK(sawA);
        // shutdown is quick and leaves nothing running
        const auto t0 = std::chrono::steady_clock::now();
        c.Stop();
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(took < 3.0 && c.GetState() == si::LanguageServerClient::State::Stopped);
        CHECK(c.Request("textDocument/hover", uri, 0, 0) == 0);   // nothing is taken after Stop
    }
    {   // one that dies every time: after its restarts it is Failed, with a plain reason, and takes no more work
        si::LanguageServerClient c;
        si::LanguageServerClient::Options o;
        o.program = okaycli::SelfPath();
        o.arguments = {"--fake-lsp", (dir / "fake").u8string()};
        o.maxRestarts = 1;
        std::vector<si::LanguageServerClient::Event> all;
        CHECK(c.Start(o));
        c.Open(si::lsp::FileUri((dir / "c.okay").u8string()), "ALWAYS_CRASH\n");
        CHECK(PumpUntil(c, all, 15000, [&] { return c.GetState() == si::LanguageServerClient::State::Failed; }));
        CHECK(c.Why().find("2 times in a row") != std::string::npos);
        CHECK(c.Request("textDocument/hover", "file:///c.okay", 0, 0) == 0);
    }
    {   // a program that is not there: Failed at once, saying so
        si::LanguageServerClient c;
        si::LanguageServerClient::Options o;
        o.program = (dir / "no" / "okayscript").u8string();
        std::vector<si::LanguageServerClient::Event> all;
        CHECK(c.Start(o));
        CHECK(PumpUntil(c, all, 5000, [&] { return c.GetState() == si::LanguageServerClient::State::Failed; }));
        CHECK(c.Why().find("could not be started") != std::string::npos);
    }

    // ---- the real compiler, when the test is given one ----------------------------------------------------------------------
    const char* real = std::getenv("OKAY_TEST_OKAYSCRIPT");
    if (real && *real) {
        TEST_STEP("the real okayscript: the starters compile, and its language server answers");
        const fs::path work = dir / "real";
        WriteFile(work / "Hello.okay", program);
        WriteFile(work / "Greeter.okay", module);
        okaycli::RunResult r = okaycli::Run({real, "check", (work / "Hello.okay").u8string()}, work.u8string(), true);
        CHECK(r.started && r.exitCode == 0);
        if (r.exitCode != 0) std::cerr << r.out << r.err;
        r = okaycli::Run({real, "run", (work / "Hello.okay").u8string()}, work.u8string(), true);
        CHECK(r.started && r.exitCode == 0 && r.out.find("Hello from Hello!") != std::string::npos);
        std::vector<std::string> args = si::CompilerArguments(K::Module, si::CompilerAction::Check, (work / "Greeter.okay").u8string());
        args.insert(args.begin(), real);
        r = okaycli::Run(args, work.u8string(), true);
        CHECK(r.started && r.exitCode == 0);
        if (r.exitCode != 0) std::cerr << r.out << r.err;
        WriteFile(work / "UseIt.okay", "module UseIt\nimport Greeter\n\nfunction main() {\n    print(Greeter.Add(2, 3))\n}\n");
        r = okaycli::Run({real, "run", (work / "UseIt.okay").u8string()}, work.u8string(), true);
        CHECK(r.started && r.exitCode == 0 && r.out.find('5') != std::string::npos);

        si::LanguageServerClient c;
        si::LanguageServerClient::Options o;
        o.program = real;
        o.workDir = work.u8string();
        std::vector<si::LanguageServerClient::Event> all;
        CHECK(c.Start(o));
        const std::string text = "module m\nimport okay.math\n\nfunction F() -> long {\n    return nothing_here\n}\n\nfunction G() -> double {\n"
                                 "    return math.Sqrt(2.0)\n}\n\nfunction main() {\n    print(G())\n}\n";
        const std::string uri = si::lsp::FileUri((work / "m.okay").u8string());
        c.Open(uri, text);
        CHECK(PumpUntil(c, all, 20000, [&] { return LastDiagnostics(all, uri) != nullptr; }));
        if (const auto* e = LastDiagnostics(all, uri)) {
            const std::vector<si::Diagnostic> ds = si::lsp::DiagnosticsFrom(e->value, text);
            CHECK(ds.size() == 1);
            if (!ds.empty()) {
                std::cout << "  real diagnostic: " << ds[0].line << ":" << ds[0].col << " " << ds[0].message << "\n";
                CHECK(ds[0].line == 5 && ds[0].col == 12 && ds[0].severity == 0 && ds[0].message.rfind("OS", 0) == 0);
            }
        }
        // fixed: no errors, and (the program now has no mistakes) hover answers
        all.clear();
        std::string fixedText = text;
        fixedText.replace(fixedText.find("nothing_here"), 12, "1");
        c.Change(uri, fixedText);
        CHECK(PumpUntil(c, all, 20000, [&] { return LastDiagnostics(all, uri) != nullptr; }));
        if (const auto* e = LastDiagnostics(all, uri)) CHECK(si::lsp::DiagnosticsFrom(e->value, fixedText).empty());
        // completion after `math.S` on line 9, and hover on the call of G in main (line 13); the server has no hover for the
        // standard library's functions yet (math.Sqrt gives null), so the program's own function is asked
        const std::string l9 = si::lsp::LineOf(fixedText, 8), l13 = si::lsp::LineOf(fixedText, 12);
        const int at = (int)l9.find("Sqrt") + 1;
        const int cid = c.Request("textDocument/completion", uri, 8, si::lsp::Utf16Units(l9, at));
        const int hid = c.Request("textDocument/hover", uri, 12, si::lsp::Utf16Units(l13, (int)l13.find("G()")));
        CHECK(PumpUntil(c, all, 20000, [&] { return ResponseTo(all, cid) && ResponseTo(all, hid); }));
        if (const auto* e = ResponseTo(all, cid)) {
            bool sqrt = false;
            for (const auto& it : si::lsp::CompletionsFrom(e->value)) sqrt = sqrt || it.label == "Sqrt";
            CHECK(sqrt);
        }
        if (const auto* e = ResponseTo(all, hid)) {
            const std::string h = si::lsp::HoverTextFrom(e->value);
            std::cout << "  real hover: " << h << "\n";
            CHECK(h == "function G() -> double");
        }
        // a module file (no main): the server checks it as a program and says OS2014 "nothing to run"; read as a module file,
        // that one is dropped, so a good module shows no errors
        all.clear();
        const std::string muri = si::lsp::FileUri((work / "Greeter.okay").u8string());
        c.Open(muri, module);
        CHECK(PumpUntil(c, all, 20000, [&] { return LastDiagnostics(all, muri) != nullptr; }));
        if (const auto* e = LastDiagnostics(all, muri)) {
            const std::vector<si::Diagnostic> asProgram = si::lsp::DiagnosticsFrom(e->value, module);
            CHECK(asProgram.size() == 1 && asProgram[0].message.rfind("OS2014", 0) == 0);
            CHECK(si::lsp::DiagnosticsFrom(e->value, module, true).empty());
        }
        const auto t0 = std::chrono::steady_clock::now();
        c.Stop();
        CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 3.0);
    } else {
        std::cout << "  (OKAY_TEST_OKAYSCRIPT not set: the real okayscript was not tried)\n";
    }

    fs::remove_all(dir, ec);
    TEST_MAIN_RESULT();
}
