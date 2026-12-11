// The engine registry (okay/Automation/EngineRegistry.hpp) and its checked-in snapshot scripts/okay_registry.json.
//   test_engine_registry            checks: every command, editor action, component, script API entry, shape, setting and
//                                   asset kind the code has is in the snapshot (a missing one fails and is named), the
//                                   document has every section, and the short text for a language model names only
//                                   commands that exist.
//   test_engine_registry --write    writes the snapshot from this build's live tables (run it after adding a command, a
//                                   component, an API entry or a shape; OKAY_UPDATE_GOLDEN=1 does the same).
// The command table is the one okay mcp serves: the engine's commands, the editor's (ops included) and the okay command
// line's. A name that is in the snapshot but no longer in code is reported as a note, not a failure, so a build with a
// part switched off still passes; --write drops it.
#include "test_framework.hpp"

#include "AutomationEditor.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Automation/EngineRegistry.hpp"
#include "okay/Core/Game.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/Log.hpp"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace okaycli {
void AddAutomationCommands(okay::automation::Registry& r);   // tools/okay-cli/AutomationCli.cpp
}

using namespace okay;
using okay::json::Value;

int main(int argc, char** argv) {
    Log::console = false;
    Game::Reset();
    oked::automation::RegisterEditorCommands();
    automation::AddProvider("cli", &okaycli::AddAutomationCommands);
    const automation::Registry& commands = automation::Commands();
    const Value live = automation::EngineRegistryJson(commands);
    const std::string path = OKAY_REGISTRY_FILE;

    bool write = false;
    for (int i = 1; i < argc; ++i) if (std::strcmp(argv[i], "--write") == 0) write = true;
    if (const char* up = std::getenv("OKAY_UPDATE_GOLDEN")) if (*up && *up != '0') write = true;
    if (write) {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << json::Write(live, 1) << "\n";
        if (!f) { std::cerr << "could not write " << path << "\n"; return 1; }
        std::cout << "wrote " << path << "\n";
        return 0;
    }

    RUN_SUITE("The engine registry: every section is there and holds what the code has");
    for (const std::string& s : automation::EngineRegistrySections()) CHECK(live.Get(s) != nullptr && !live.Get(s)->IsNull());
    const Value names = automation::EngineRegistryNames(live);
    auto count = [&](const char* section) { const Value* v = names.Get(section); return v ? v->array.size() : (std::size_t)0; };
    CHECK(count("commands") >= 120 && count("editorActions") >= 100 && count("components") >= 60 && count("scriptApi") >= 300 && count("kinds") >= 45);
    CHECK(count("environment") >= 15 && count("assetKinds") >= 15);
    // A command's entry is its full description; a component's has its properties with their types.
    bool sawPlace = false, sawLight = false, sawTree = false;
    for (const Value& c : live.Get("commands")->array)
        if (c.Get("name")->string == "world.place") sawPlace = c.Get("inputSchema") && c.Get("inputSchema")->Get("properties")->Get("items") && c.Get("summary")->string.size() > 20;
    for (const Value& c : live.Get("components")->array)
        if (c.Get("name")->string == "Light") {
            for (const Value& p : c.Get("properties")->array) sawLight |= p.Get("name")->string == "intensity" && p.Get("type") != nullptr;
        }
    for (const Value& k : live.Get("kinds")->array)
        if (k.Get("name")->string == "mesh:Tree") sawTree = k.Get("size") && k.Get("size")->array.size() == 3 && k.Get("size")->array[1].number > 1.0;
    CHECK(sawPlace && sawLight && sawTree);
    // The document reads back as the same JSON (it is what gets written to the snapshot).
    Value again;
    CHECK(json::Parse(json::Write(live, 1), again) && json::Write(again) == json::Write(live));

    RUN_SUITE("The text for a language model names only commands that exist");
    const std::string summary = automation::EngineRegistrySummary(commands);
    CHECK(summary.size() > 800 && summary.size() < 8000);
    if (summary.size() >= 8000) std::cout << "  summary is " << summary.size() << " characters\n";
    CHECK(summary.find("1 unit = 1 metre") != std::string::npos && summary.find("mesh:Tree") != std::string::npos && summary.find("world_place") != std::string::npos);
    for (const char* tool : {"world_place", "world_objects", "world_check", "world_fix", "world_ground", "view_set", "viewport_screenshot", "registry_get",
                             "scene_environment", "terrain_stroke", "object_kinds", "script_run", "scene_hierarchy", "world_terrain", "world_water", "world_road",
                             "world_street", "world_building", "world_build", "world_lighting"}) {
        if (summary.find(tool) == std::string::npos) continue;
        std::string name = tool;
        name[name.find('_')] = '.';
        CHECK(commands.Find(name) != nullptr);
    }

    RUN_SUITE("The checked-in snapshot scripts/okay_registry.json covers everything the code has");
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    Value stored;
    std::string why;
    const bool parsed = in.good() && json::Parse(text.str(), stored, &why);
    if (!parsed) std::cerr << "  " << path << " is missing or not JSON (" << why << "): run test_engine_registry --write\n";
    CHECK(parsed);
    if (parsed) {
        CHECK(stored.Get("registry") && stored.Get("registry")->number == automation::kEngineRegistryVersion);
        const std::vector<std::string> missing = automation::EngineRegistryMissing(live, stored);
        for (std::size_t i = 0; i < missing.size() && i < 40; ++i) std::cerr << "  in code but not in scripts/okay_registry.json: " << missing[i] << "\n";
        if (!missing.empty()) std::cerr << "  " << missing.size() << " missing: run test_engine_registry --write and commit the file\n";
        CHECK(missing.empty());
        const std::vector<std::string> gone = automation::EngineRegistryMissing(stored, live);
        if (!gone.empty()) std::cout << "  note: " << gone.size() << " names are in the snapshot but not in this build (first: " << gone.front() << ")\n";
    }
    TEST_MAIN_RESULT();
}
