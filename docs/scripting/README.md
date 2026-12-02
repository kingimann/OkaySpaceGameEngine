# scripting/: Scripting

> **What this is:** the list of pages in `docs/scripting/`, one line each. Scripting: Visual Script (the main way to
> script), OkayScript (our own text language, also a standalone library and command line in `okayscript/`), and our own
> Lua and JavaScript as alternatives (rule 24c). The generated node lists stay at the top of docs/ (see the start page).
>
> **Status:** index, made 2026-11-20 when the docs were sorted into folders. Back to the [start page](../README.md).
> C# through the .NET runtime (rule 24c) is not on main: there is no hosting code and no CMake option for it in the
> tree; a scene naming `csharp` or `cs` loads and says the language is no longer supported (`RemovedScriptLanguageMessage`).
> The "C#" in these pages means OkayScript's C#-style syntax, which is our own.
>
> **Last checked:** 2026-11-29 (page list, `AvailableScriptLanguages()`: okayscript, lua, javascript; no C# option in CMake).

- [One table of engine functions](script_api_registry.md): The shared table every script language reads (OkayScript, the C#-style typed language, visual-script nodes); how to add a function once.
- [OkayScript language guide](okayscript.md): The complete OkayScript reference, beginner and advanced: the language, errors, the debugger, hot reload, autocomplete, the command line.
- [OkayScript](scripting.md): The OkayScript language guide and its function reference, in one page, and notes on the standalone `okayscript/` library and CLI.
- [Lua scripts (okay::lua)](lua.md): Our own Lua 5.4 interpreter for `.lua` scripts: what it supports, how scripts bind to the engine, and what each file was written from.
- [JavaScript scripts (okay::js)](javascript.md): Our own JavaScript engine (ECMA-262) for `.js` scripts: what it supports and does not, the sandbox and budget, how scripts bind to the engine, and what each file was written from.
- [C# scripts (our own interpreter)](csharp.md): Real C# game scripts (`.cs`, a MonoBehaviour class) on the typed pipeline, written from ECMA-334: what works, what is not supported yet (each an error with line and column), coroutines, the Script Editor support, and what each file was written from.
- [OkayScript bytecode machine](okayscript_vm.md): Design note for the compiler and stack machine that run OkayScript.
- [OkayScript bytecode files and the instruction set](okayscript_bytecode.md): The instruction set, the `.okbc` file format, the verifier and the run limits (VM1 and VM2); `okayscript --compile`.
- [Visual Script clarity](visual_script_clarity.md): How visual-script nodes explain themselves, and the audit behind it.
- [OkayVS — the visual scripting text format](visual_scripting.md): A visual script is a graph of **nodes** wired by **execution** links (control flow) and **data** links (values).
- [okay.js](okayjs.md): Design note for our own browser library (`web/okayjs/`): maths, scene graph, WebGL renderer, input and game loop with the engine's script API, so one game script runs in the engine and in a web page.
- [Script bindings](script_bindings.md): Design and gap audit of the generated binding layer that gives scripts the engine's classes.
