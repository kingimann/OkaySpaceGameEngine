#pragma once
// Script Editor (ScriptIdeApp.hpp): the client of the OkayScript compiler's language server (`okayscript lsp`,
// okayscript/native/src/Lsp.cpp). Compiled OkayScript (programs and module files, ScriptIdeRunKinds.hpp) gets its errors, its
// completion list and its hover text from the compiler itself, so what the editor says is what `okayscript check` says.
//
// The server is one child program per Script Editor, started when the first compiled file is open, talked to over its standard
// input and output, started again when it dies (a few times), and asked to shut down when the editor closes. Everything that can
// wait (starting it, writing to it, reading from it) happens on a worker thread of its own, so the window never waits for it;
// the window hands it work (Open, Change, Request) and takes what came back (Take) once a frame.
//
// Written from the Language Server Protocol specification 3.17 (base protocol: "Content-Length" headers and JSON-RPC 2.0
// content; initialize / initialized / shutdown / exit; didOpen / didChange / didClose; publishDiagnostics; completion; hover;
// positions in UTF-16 code units) and RFC 8089 (file URIs). JSON is read and written with the engine's own okay::json; the child
// program is started by okay's one process starter (tools/okay-cli/Process.hpp: okaycli::Child, no shell). No LSP or JSON
// library, and no code from any other editor or client (rule 19a). No <thread> or <mutex> in this header (rule 21a).
#include "ScriptIde.hpp"            // Diagnostic
#include "okay/Core/Json.hpp"       // okay::json::Value (header only)

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace scriptide {

namespace lsp {
/// One message as it goes over the pipe: "Content-Length: <bytes>\r\n\r\n" and the JSON.
std::string Frame(const std::string& json);
/// Cuts the bytes a server writes into whole messages (its headers read, the JSON of each message handed out in order).
class FrameReader {
public:
    void Feed(std::string_view bytes);
    /// The next whole message's JSON; false when none is complete yet.
    bool Next(std::string& body);
    /// The stream cannot be read any more (a header with no Content-Length, a length over 64 MB).
    bool Broken() const { return broken_; }
private:
    std::string buf_;
    bool broken_ = false;
};
/// A file's URI: file:///abs/path with every byte but letters, digits and "/-._~:" written as %XX ("C:\a b" -> file:///C:/a%20b).
std::string FileUri(const std::string& path);
/// Line `line0` (0-based) of a text, without its line end ("" past the end).
std::string LineOf(const std::string& text, int line0);
/// UTF-16 code units of the first `bytes` bytes of a UTF-8 line (the protocol's columns), and the bytes of the first `units`.
int Utf16Units(const std::string& line, int bytes);
int BytesOfUtf16(const std::string& line, int units);
/// The diagnostics of a publishDiagnostics notification's params, for the text they were made for: 1-based lines, 1-based
/// byte columns, severity 0 error / 1 warning / 2 information and hint, the message with its code in front ("OS2001: unknown
/// name `x`"), source "okayscript". `moduleFile`: the text is a module file (no main, a library), so the server's OS2014
/// "nothing to run" (it checks every file as a program) is not a mistake and is left out.
std::vector<Diagnostic> DiagnosticsFrom(const okay::json::Value& params, const std::string& text, bool moduleFile = false);
/// One entry of a completion answer: its label, the short line beside it and what the list marks it as ('f' function, 'm'
/// method, 'v' variable or constant, 'p' field or property, 'T' type or module, 'k' keyword, 0 other).
struct Completion { std::string label, detail; char kind = 0; };
std::vector<Completion> CompletionsFrom(const okay::json::Value& result);
/// A hover answer's text as plain lines (Markdown code fences taken off); "" for none.
std::string HoverTextFrom(const okay::json::Value& result);
} // namespace lsp

/// The connection to one `okayscript lsp`. Made and used on the window's thread; its worker thread does the waiting.
class LanguageServerClient {
public:
    struct Options {
        std::string program;       ///< the compiler (FindOkayScriptCompiler)
        std::vector<std::string> arguments{"lsp"};
        std::string workDir;       ///< "" = this program's folder
        std::string fileKind = "program";   ///< initializationOptions.fileKind: a file without `module` is a program
        int maxRestarts = 3;       ///< started again at most this many times in a row after it dies (a long run resets it)
        int answerMs = 10000;      ///< how long `initialize` may take before the server counts as broken
    };
    /// Off: not started; Starting: started, waiting for its answer to `initialize`; Ready: answering; Failed: it could not be
    /// started or kept dying (Why says why); Stopped: Stop was called.
    enum class State { Off, Starting, Ready, Failed, Stopped };
    /// What came back: a file's diagnostics (`uri`, `value` = the notification's params), the answer to a Request (`id`,
    /// `value` = its result; null when it failed or the server died first), or a change of State (`text` says what happened).
    struct Event {
        enum Kind { Diagnostics, Response, StateChanged } kind = Response;
        std::string uri;
        int id = 0;
        okay::json::Value value;
        std::string text;
    };

    LanguageServerClient();
    ~LanguageServerClient();   ///< Stop
    LanguageServerClient(const LanguageServerClient&) = delete;
    LanguageServerClient& operator=(const LanguageServerClient&) = delete;

    /// Start the worker, which starts the server. False when the worker thread could not be made. Nothing waits here.
    bool Start(const Options& options);
    /// Ask the server to shut down (shutdown, then exit; ended for it after a second), and wait for the worker.
    void Stop();
    /// The same without waiting: the worker shuts the server down on its own; Finished says when it is done (a client whose
    /// compiler changed is put aside this way, so the window never waits for it).
    void RequestStop();
    bool Finished() const;
    State GetState() const;
    /// Why it is Failed (or what it last said about itself), in plain words.
    std::string Why() const;
    /// The program it runs ("" before Start).
    const std::string& Program() const;

    /// The documents it knows: opened with their whole text, changed with their whole text (each change a new version), closed.
    /// They are kept by the worker, so a server started again gets every open document again.
    void Open(const std::string& uri, const std::string& text);
    void Change(const std::string& uri, const std::string& text);
    void Close(const std::string& uri);
    /// A request at a place of a document ("textDocument/completion", "textDocument/hover"): its id (its answer comes back as a
    /// Response event with that id). `line0` is 0-based, `character` in UTF-16 units (lsp::Utf16Units).
    int Request(const std::string& method, const std::string& uri, int line0, int character);
    /// The events since the last call, in the order they came.
    std::vector<Event> Take();

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};

} // namespace scriptide
