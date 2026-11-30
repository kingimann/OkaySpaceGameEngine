#pragma once
#include "okay/Scripting/NextScriptVM.hpp"
#include <string>
#include <vector>

namespace okay {

/// C# game scripts on our own interpreter (language "csharp", files ".cs"; "cs" is an alias).
///
/// The typed OkayScript pipeline (engine/src/Script: lexer, parser, checker, interpreter) reading C#, written from the
/// C# language specification (ECMA-334) in our own words; no .NET, Mono, Roslyn or any other runtime or compiler code.
/// A script is `public class Name : Script` (Okay.Script) whose hooks the engine calls (OnStart, OnUpdate(float dt),
/// OnOverlapBegin(GameObject other)...) and whose public fields are Inspector settings (a `// setting ...` line above
/// one describes it). The engine is reached through the OkayEngine script API, `Okay.<Area>.<Function>(...)`
/// (docs/scripting/okay_api.md), the same API every script language uses. The language has classes, inheritance,
/// interfaces, structs, generics, delegates and events, exceptions and the rest of docs/scripting/csharp.md; anything
/// else is an error with line and column that says "C# feature X isn't supported yet".
class CSharpScriptVM : public NextScriptVM {
public:
    static constexpr const char* kLanguage = "csharp";
    CSharpScriptVM();

    /// One Inspector setting of a script: a public field of its script class (or a private one with a setting line).
    struct Setting {
        std::string name, type, defaultText;   ///< defaultText as the Inspector writes values: 5, 2.5, true, "text", new Vector3(1, 2, 3)
        std::string header, tooltip;           ///< the setting line's group="..." and tip="..."
        std::string unit, label;               ///< its unit="..." and label="..."
        bool hasRange = false;
        float rangeMin = 0.0f, rangeMax = 1.0f; ///< its range=min..max
    };
    /// The settings of `source`, in order (empty when it doesn't compile).
    static std::vector<Setting> Settings(const std::string& source);
    /// The C# keywords the Script Editor colours (ECMA-334 6.4.4, the ones scripts use or are told about).
    static const std::vector<std::string>& Keywords();
    /// Every name completion offers for C#: keywords, the OkayEngine API's areas and functions, the hooks.
    static std::vector<std::string> CompletionNames();
    /// A one-line description of `name` for hover and completion details, or "".
    static std::string CompletionDoc(const std::string& name);
    /// The members completion offers after `Type.` (an API area such as Okay.Transform, a value type, Vector3), or nothing.
    static std::vector<std::string> CompletionMembers(const std::string& typeName);
};

} // namespace okay
