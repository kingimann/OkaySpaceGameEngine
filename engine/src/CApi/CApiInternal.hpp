#pragma once
// Engine C interface (okay/CApi/okay.h): what its source files share. The last error, a string the caller frees, and Guard,
// which runs a call's body and turns any C++ exception into an error code, so none crosses into C (a C or Rust caller cannot
// unwind through it). Our own code. No <mutex>/<thread> (rule 21a): the interface is used from one thread.
#include "okay/CApi/okay.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>

namespace okay { class Scene; }
namespace okay::http { struct Result; }
namespace okay::automation { class Host; }
namespace okay::account { class AccountService; }
namespace okay::editor { class EditorState; }

namespace okay::capi {

/// What an okay_engine runs: its own scene with a plain Automation host (okay_engine_create), or an editor's state with the
/// editor's own host, undo history and saving (okay_editor_open, Editor.cpp). Engine.cpp drives either the same way.
struct SceneSource {
    virtual ~SceneSource() = default;
    virtual okay::Scene& scene() = 0;
    virtual okay::automation::Host& host() = 0;
    /// Replace the scene with a file; false with `err` (the scene is then empty, or, for the editor, as it was).
    virtual bool Load(const std::string& path, std::string& err) = 0;
    /// Replace the scene with an empty one.
    virtual void Empty(const std::string& name) = 0;
    /// True: steps run the game (Start, Update); false: the editor's scene is being edited, steps only read input and draw.
    virtual bool RunsGame() const = 0;
    /// The editor's state behind it (okay_editor_open), or null for a plain engine: the Scene view calls (okay_view_*) need it.
    virtual okay::editor::EditorState* editor() { return nullptr; }
};
/// What an engine runs (Engine.cpp); null for a null engine.
SceneSource* SourceOf(okay_engine* e);
/// The editor's commands in the command table (Editor.cpp; once). Every engine calls it, so a plain engine knows the editor's
/// command names too and answers "needs the editor" for them, the same in every run.
void RegisterEditorCommandsOnce();
/// An engine over `source` (desc as okay_engine_create takes it); null with the last error set when its window failed.
okay_engine* EngineOver(std::unique_ptr<SceneSource> source, const okay_engine_desc* desc);

/// The data folder a call names (`dataDir`), or with none the one the launcher and OkayConsole share, found from this program's
/// folder (okaylink::SharedDataFolder; Launcher.cpp).
std::filesystem::path DataFolder(const char* dataDir);
/// The account service for a data folder, on the launcher's account server (account_server.txt / account_apikey.txt there,
/// else the one built in) with the saved sign-in in `configDir` (empty = okay::account::DefaultConfigDir). Account.cpp.
std::unique_ptr<okay::account::AccountService> OpenAccountService(const std::filesystem::path& dataDir,
                                                                  const std::filesystem::path& configDir);

/// One request through a caller's okay_http_fn (okay_account_set_http, okay_updates_set_http): the reply the function set with
/// okay_http_reply_set, or "not reached" (error "no answer") when it set none. `headers` are "Name: value" lines joined by '\n'.
/// Account.cpp (include okay/Platform/NativeHttp.hpp to use the result).
okay::http::Result CallHttpFn(okay_http_fn fn, void* user, const std::string& method, const std::string& url, const std::string& headers,
                              const std::string& body);
/// Make a project called `name` in the folder `location` from the template titled `templateTitle` ("" = 3D Scene), as the
/// launcher's Create does, in this process (Editor.cpp). Its folder, or "" with `error` saying why (nothing is left behind).
std::string CreateProjectIn(const std::string& location, const std::string& name, const std::string& templateTitle, std::string& error);

/// The text okay_last_error returns.
std::string& LastError();
/// Set the last error and return `code` (for `return Fail(OKAY_ERR, "...")`).
int Fail(int code, const std::string& why);
/// A copy of `s` the caller frees with okay_string_free (malloc'd: okay_string_free is free()).
char* Dup(const std::string& s);

/// Run `body` (returning int); an exception becomes OKAY_ERR with its message as the last error.
template <class F>
int Guard(F&& body) {
    try {
        return body();
    } catch (const std::exception& ex) {
        return Fail(OKAY_ERR, std::string("internal error: ") + ex.what());
    } catch (...) {
        return Fail(OKAY_ERR, "internal error");
    }
}
/// The same for a call that returns a pointer (null on an exception).
template <class T, class F>
T* GuardPtr(F&& body) {
    try {
        return body();
    } catch (const std::exception& ex) {
        Fail(OKAY_ERR, std::string("internal error: ") + ex.what());
    } catch (...) {
        Fail(OKAY_ERR, "internal error");
    }
    return nullptr;
}

}  // namespace okay::capi
