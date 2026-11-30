#include "okay/Scripting/ScriptVM.hpp"
#include "okay/Scripting/OkayScriptVM.hpp"
#include "okay/Scripting/NextScriptVM.hpp"
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "okay/Lua/LuaScriptVM.hpp"
#include "okay/JavaScript/JavaScriptVM.hpp"
#include <cctype>

namespace okay {

std::vector<std::string> AvailableScriptLanguages() {
    return {
        "okayscript",
        "lua",          // our own Lua 5.4 interpreter (okay::lua), not the removed third-party one
        "javascript",   // our own JavaScript engine (okay::js, ECMA-262)
        "csharp",       // our own C# interpreter (the typed pipeline reading ECMA-334 C#), not .NET or Mono
    };
}

std::unique_ptr<IScriptVM> CreateScriptVM(const std::string& language) {
    if (language == "okayscript" || language.empty())
        return std::make_unique<OkayScriptVM>();
    if (language == NextScriptVM::kLanguage) return std::make_unique<NextScriptVM>();
    if (language == LuaScriptVM::kLanguage) return std::make_unique<LuaScriptVM>();
    if (language == JavaScriptVM::kLanguage || language == "js") return std::make_unique<JavaScriptVM>();
    if (language == CSharpScriptVM::kLanguage || language == "cs") return std::make_unique<CSharpScriptVM>();
    return nullptr;
}

std::string RemovedScriptLanguageMessage(const std::string& /*language*/) {
    // "csharp" / "cs" named the removed Mono backend; since 2026-11-30 they run on our own C# interpreter.
    return {};
}

const char* ScriptLanguageForExtension(const std::string& ext) {
    std::string e;
    for (char c : ext) e += (char)std::tolower((unsigned char)c);
    if (!e.empty() && e[0] != '.') e = "." + e;
    if (e == ".lua") return LuaScriptVM::kLanguage;
    if (e == ".js" || e == ".mjs") return JavaScriptVM::kLanguage;
    if (e == ".cs") return CSharpScriptVM::kLanguage;
    return "okayscript";
}

} // namespace okay
