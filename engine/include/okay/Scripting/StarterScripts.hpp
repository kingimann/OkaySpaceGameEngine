#pragma once
#include <string>

namespace okay {

/// The script a new, empty script file starts with, (OkayScript for every language name): the two
/// functions every script wants, empty, with a line saying when each runs. It lives here (not in the editor)
/// so a test can load it into the real script engine.
///
/// OkayScript has no class or base type: the file's fields and functions ARE the
/// component, and the engine calls on_start and on_update by name.
inline const char* StarterScriptSource(const std::string& lang) {
    // Lua (our own interpreter, okay::lua): a chunk returning a table; its fields are the Inspector settings and the
    // engine calls the OkayEngine API hooks on_start and on_update(dt) (docs/scripting/okay_api.md).
    if (lang == "lua")
        return "local Script = {\n"
               "    speed = 1,   -- settings show in the Inspector\n"
               "}\n"
               "\n"
               "-- Runs once, before the first frame.\n"
               "function Script:on_start()\n"
               "end\n"
               "\n"
               "-- Runs every frame; dt is the time since the last frame.\n"
               "-- The engine is in Okay: Okay.Transform.move_by(Vector3(self.speed * dt, 0, 0))\n"
               "function Script:on_update(dt)\n"
               "end\n"
               "\n"
               "return Script\n";
    // JavaScript (our own engine, okay::js): the exported class's fields are the Inspector settings and the engine
    // calls the OkayEngine API hooks onStart and onUpdate(dt) (docs/scripting/okay_api.md).
    if (lang == "javascript")
        return "export default class Script {\n"
               "    speed = 1;   // settings show in the Inspector\n"
               "\n"
               "    // Runs once, before the first frame.\n"
               "    onStart() {\n"
               "    }\n"
               "\n"
               "    // Runs every frame; dt is the time since the last frame.\n"
               "    // The engine is in Okay: Okay.Transform.moveBy(new Vector3(this.speed * dt, 0, 0));\n"
               "    onUpdate(dt) {\n"
               "    }\n"
               "}\n";
    // C# (our own interpreter on the typed pipeline, language "csharp"): a class derived from Script (the
    // OkayEngine API, docs/scripting/okay_api.md); its public fields are the Inspector settings and the engine
    // calls its hooks (OnStart, OnUpdate) by name.
    if (lang == "csharp" || lang == "cs")
        return "using Okay;\n"
               "\n"
               "public class NewScript : Script\n"
               "{\n"
               "    // setting tip=\"How fast it moves\" unit=\"m/s\"\n"
               "    public float speed = 1f;   // settings show in the Inspector\n"
               "\n"
               "    // Runs once, before the first frame.\n"
               "    void OnStart()\n"
               "    {\n"
               "    }\n"
               "\n"
               "    // Runs every frame; dt is the seconds since the last frame.\n"
               "    void OnUpdate(float dt)\n"
               "    {\n"
               "    }\n"
               "}\n";
    // OkayScript: the OkayEngine hooks (docs/scripting/okay_api.md).
    return "// Runs once, before the first frame.\n"
           "function on_start()\n"
           "{\n"
           "}\n"
           "\n"
           "// Runs every frame; dt is the seconds since the last frame.\n"
           "function on_update(dt)\n"
           "{\n"
           "}\n";
}

} // namespace okay
