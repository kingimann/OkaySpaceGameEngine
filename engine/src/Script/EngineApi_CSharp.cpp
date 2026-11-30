// The binding table C# scripts use (EngineApi::CSharp): the shared typed table (EngineApi::Get) at the same indexes,
// which holds the OkayEngine script API (`Okay.<Area>` types, docs/scripting/okay_api.md), plus the members of C#'s
// own values - string, int, float, bool, char - and Math (EngineApi_CSharpText.cpp). Every entry calls real engine
// code or works on the value itself.
#include "EngineApiInternal.hpp"

namespace okay::script {

namespace engine_api { void BindCSharpValueTypes(EngineApi& api); }   // EngineApi_CSharpText.cpp

namespace {

EngineApi BuildCSharp() {
    EngineApi api = EngineApi::Get();   // a copy: the same types at the same indexes
    // C# sees the engine only through the OkayEngine API (Okay and Okay.<Area>), with GameObject as a plain object
    // reference and Vector3 as a value. The typed table's other types (the older component and static types) keep
    // their indexes but get a name no script can write, so a C# script can't reach them; the old names a script might
    // still use are refused by the shared removed-name table with what to use instead.
    for (std::size_t i = 0; i < api.types.size(); ++i) {
        ApiType& t = api.types[i];
        const bool okay = t.name == "Okay" || t.name.rfind("Okay.", 0) == 0;
        if (okay || (int)i == api.vector3) continue;
        if ((int)i == api.gameObject) {   // an object reference: what it is and does is asked through Okay.Objects
            t.props.clear();
            t.methods.clear();
            t.staticProps.clear();
            t.staticMethods.clear();
            t.doc = "An object in the scene (a reference; use Okay.Objects, Okay.Transform ... with it).";
            continue;
        }
        t.name = "#" + t.name;
    }
    engine_api::BindCSharpValueTypes(api);   // string, int, float, bool, char and Math members
    return api;
}

} // namespace

const EngineApi& EngineApi::CSharp() {
    static const EngineApi api = BuildCSharp();
    return api;
}

} // namespace okay::script
