#pragma once
// Old file tokens that still load. The title people see can change without a
// line here, because the token in the .okayvs file stays put. Add a line only
// when a token itself is retired (two nodes merged, or a token that was the
// only name). See docs/visual_scripting_naming.md.
//
// The OkayEngine script API (docs/scripting/okay_api.md, 2026-11-30) retired the other engine's names: an "Fn.<name>"
// node whose builtin was one of them now loads as the API function that replaced it ("Fn.Debug.Log" ->
// "Fn.Okay.log"), from the same removed-name table every language uses (OkayApiRemovedNames). Maths that had a
// second, other-engine name ("Fn.Mathf.Sin") loads as OkayScript's own builtin ("Fn.sin").
#include <string>

namespace okay::vs {

/// The token a saved node type loads as today.
std::string CanonicalNodeType(const std::string& type);

} // namespace okay::vs
