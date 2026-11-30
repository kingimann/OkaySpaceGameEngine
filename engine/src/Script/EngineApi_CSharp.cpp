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
    engine_api::BindCSharpValueTypes(api);   // string, int, float, bool, char and Math members
    return api;
}

} // namespace

const EngineApi& EngineApi::CSharp() {
    static const EngineApi api = BuildCSharp();
    return api;
}

} // namespace okay::script
