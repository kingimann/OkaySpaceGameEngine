#pragma once
// The engine registry: ONE machine-readable description of what the engine and the editor can do, built from the live
// tables (never typed twice), so a program (the AI assistant, an MCP client, a rule-based map generator, a test) can
// look things up instead of reading the source code:
//   about          units, axes, how objects and colours are written
//   commands       every automation command with its JSON Schema, result shape, errors and flags (Automation.hpp)
//   editorActions  every menu item of the editor as a command (op.<id>), name and summary
//   components     every component type with its properties (type, range, unit, options, default) and methods
//                  (PropertyRegistry and the script bindings: what the Inspector and the scene files use)
//   scriptApi      the Okay API every script language shares (scripts/okay_api.json, as bound in this build)
//   kinds          the ready-made shapes, lights and empty object that can be placed, with measured sizes
//   environment    the scene's sky, fog and base light settings with their ranges and defaults
//   assetKinds     the kinds of file a project holds and their extensions
//   materials      what a material file holds and the physics material presets
// The same document is: the `registry.get` command (one section, or one entry by name), the checked-in snapshot
// scripts/okay_registry.json (written and checked by tests/test_engine_registry.cpp: a command or component that
// exists in code but not in the snapshot fails the test), and the source of the AI assistant's system prompt
// (EngineRegistrySummary). Project-specific things (which prefabs and textures a project has) are asked at run time
// (object.kinds, asset.list, world.objects), not stored here. No <thread> or <mutex> (CLAUDE.md rule 21a).
#include "okay/Automation/Automation.hpp"

#include <string>
#include <vector>

namespace okay::automation {

inline constexpr int kEngineRegistryVersion = 1;

/// The section names, in document order.
const std::vector<std::string>& EngineRegistrySections();
/// One section ("" when there is no such section: a Null value).
json::Value EngineRegistrySection(const Registry& commands, const std::string& section);
/// The whole document: {registry: 1, sections: [...], about: {...}, commands: [...], ...}.
json::Value EngineRegistryJson(const Registry& commands);
/// What the registry lists by name, per section: {"commands": ["anim.list", ...], "components": [...], ...}. The test
/// compares this with the checked-in snapshot.
json::Value EngineRegistryNames(const json::Value& document);
/// Names that are in `live` but not in `stored` (both documents), as "section: name" lines. Empty = the stored
/// snapshot covers everything the code has.
std::vector<std::string> EngineRegistryMissing(const json::Value& live, const json::Value& stored);
/// A short text for a language model: the units and axes, the kinds with their sizes, the building commands and the
/// build - check - look - fix loop, and where to look up the rest. Built from the registry, so it never lists a
/// command or a shape that does not exist. About 2,500 characters.
std::string EngineRegistrySummary(const Registry& commands);

} // namespace okay::automation
