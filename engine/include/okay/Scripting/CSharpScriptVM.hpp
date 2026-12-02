#pragma once
#include "okay/Scripting/NextScriptVM.hpp"
#include <string>
#include <vector>

namespace okay {

/// C# game scripts on our own interpreter (language "csharp", files ".cs"; "cs" is an alias).
///
/// The typed OkayScript pipeline (engine/src/Script: lexer, parser, checker, interpreter) reading C#,
/// written from the C# language specification (ECMA-334) in our own words; no .NET, Mono, Roslyn or
/// any other runtime or compiler code. A script is `public class Name : MonoBehaviour` (or Behaviour):
/// `using` lines, namespaces, public and [SerializeField] private fields (Inspector settings, with
/// [Header] / [Range] / [Tooltip]), properties, methods, Start / Update / FixedUpdate / LateUpdate /
/// OnTriggerEnter(Collider other) and the other events, List<T>, Dictionary<K, V>, foreach, switch,
/// lambdas, $"..." text, and coroutines (IEnumerator, yield return new WaitForSeconds(...),
/// StartCoroutine). The engine API is the shared binding table (docs/engine_api.md) plus a few C# names
/// (Random, KeyCode, Collider, GameObject.SetActive). Anything else is an error with line and column
/// that says "C# feature X isn't supported yet". See docs/scripting/csharp.md.
class CSharpScriptVM : public NextScriptVM {
public:
    static constexpr const char* kLanguage = "csharp";
    CSharpScriptVM();

    /// One Inspector setting of a script: a public (or [SerializeField]) field of its MonoBehaviour class.
    struct Setting {
        std::string name, type, defaultText;   ///< defaultText as the Inspector writes values: 5, 2.5, true, "text", new Vector3(1, 2, 3)
        std::string header, tooltip;           ///< [Header("...")], [Tooltip("...")]
        bool hasRange = false;
        float rangeMin = 0.0f, rangeMax = 1.0f; ///< [Range(min, max)]
    };
    /// The settings of `source`, in order (empty when it doesn't compile).
    static std::vector<Setting> Settings(const std::string& source);
    /// The C# keywords the Script Editor colours (ECMA-334 6.4.4, the ones scripts use or are told about).
    static const std::vector<std::string>& Keywords();
    /// Every name completion offers for C#: keywords, engine types and members, lifecycle and event
    /// methods, coroutine names, the KeyCode names.
    static std::vector<std::string> CompletionNames();
    /// A one-line description of `name` for hover and completion details, or "".
    static std::string CompletionDoc(const std::string& name);
    /// The members completion offers after `Type.` (a static type, KeyCode, or Vector3), or nothing.
    static std::vector<std::string> CompletionMembers(const std::string& typeName);
    /// The engine's key name for KeyCode.<name> ("Space" -> "space", "LeftShift" -> "lshift"), or "".
    static std::string KeyName(const std::string& keyCode);
    /// Every KeyCode name scripts can use.
    static const std::vector<std::string>& KeyCodes();
};

} // namespace okay
