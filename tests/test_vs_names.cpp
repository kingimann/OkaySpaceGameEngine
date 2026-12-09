// Friendly names: every node in a finished group has a title and pins that
// follow docs/visual_scripting_naming.md, the old title is still a search
// keyword, and the file token still builds a node. Groups land one at a time.
#include "test_framework.hpp"
#include "VisualScriptModel.hpp"
#include "okay/VisualScript/NodeAliases.hpp"
#include "okay/VisualScript/NodeGraph.hpp"
#include <Okay.hpp>
#include <cstring>
#include <string>

using namespace okay::editor::vsed;

namespace {
const int kGatedNameCategories[] = {CAT_EVENT, CAT_FLOW};   // add the next group here when its rows land

bool Gated(int cat) {
    for (int c : kGatedNameCategories) if (c == cat) return true;
    return false;
}
} // namespace

int main() {
    RUN_SUITE("vs_names");
    auto sink = okay::Log::sink;
    okay::Log::sink = [](okay::Log::Level, const std::string&) {};

    // The rules themselves, including the examples on the naming page.
    CHECK(LintVsTitle("Wait Seconds", VsNameKind::Action).empty());
    CHECK(LintVsTitle("Is Touching", VsNameKind::Question).empty());
    CHECK(LintVsTitle("Move Towards", VsNameKind::Action).empty());
    CHECK(LintVsTitle("Get Position", VsNameKind::Reading).empty());
    CHECK(LintVsTitle("On Every Frame", VsNameKind::Event).empty());
    CHECK(!LintVsTitle("Delay (s)", VsNameKind::Action).empty());
    CHECK(!LintVsTitle("OverlapTest", VsNameKind::Question).empty());
    CHECK(!LintVsTitle("MoveTowardsVec3", VsNameKind::Action).empty());
    CHECK(!LintVsTitle("On Var Changed", VsNameKind::Event).empty());
    CHECK(!LintVsTitle("Add (+)", VsNameKind::Calculation).empty());
    CHECK(LintVsPin("Seconds").empty());
    CHECK(LintVsPin("Previous").empty());
    CHECK(LintVsPin("").empty());
    CHECK(!LintVsPin("Old").empty());
    CHECK(!LintVsPin("dt").empty());

    CHECK(okay::vs::CanonicalNodeType("OnStart") == "OnStart");
    CHECK(okay::vs::CanonicalNodeType("NoSuchNode") == "NoSuchNode");

    int gated = 0;
    for (const VsDef& d : Registry()) {
        if (!Gated(d.cat)) continue;
        ++gated;
        const VsName* n = FindVsName(d.type);
        CHECK(n != nullptr);
        if (!n) { std::printf("  missing friendly name: %s\n", d.type); continue; }
        if (d.cat == CAT_EVENT) CHECK(n->kind == VsNameKind::Event);
        else CHECK(n->kind == VsNameKind::Action || n->kind == VsNameKind::Calculation);
        CHECK(std::strcmp(d.title, n->title) == 0);
        const std::string titleWhy = LintVsTitle(d.title, n->kind);
        CHECK(titleWhy.empty());
        if (!titleWhy.empty()) std::printf("  %s title \"%s\": %s\n", d.type, d.title, titleWhy.c_str());
        CHECK(n->oldTitle && n->oldTitle[0]);
        const std::string keys = VsSearchKeywords(d.type);
        CHECK(keys.find(n->oldTitle) != std::string::npos);
        for (const char* p : d.dataIn) {
            const std::string why = LintVsPin(p);
            CHECK(why.empty());
            if (!why.empty()) std::printf("  %s pin \"%s\": %s\n", d.type, p ? p : "", why.c_str());
        }
        for (const char* p : d.dataOut) {
            const std::string why = LintVsPin(p);
            CHECK(why.empty());
            if (!why.empty()) std::printf("  %s pin \"%s\": %s\n", d.type, p ? p : "", why.c_str());
        }
        for (const char* p : d.execOut) {
            const std::string why = LintVsPin(p);
            CHECK(why.empty());
            if (!why.empty()) std::printf("  %s flow pin \"%s\": %s\n", d.type, p ? p : "", why.c_str());
        }
        std::string err;
        CHECK(okay::vs::MakeNode(d.type, {}, &err) != nullptr);
        if (!err.empty() && err.find("unknown") != std::string::npos)
            std::printf("  %s did not load: %s\n", d.type, err.c_str());
    }
    int named = 0;
    for (const VsDef& d : Registry()) if (Gated(d.cat) && FindVsName(d.type)) ++named;
    CHECK(named == gated);
    std::printf("  named in finished groups: %d\n", gated);
    CHECK(std::string(FindVsName("OnCollision")->title) == "On Collision Start");
    CHECK(std::string(FindVsName("OnFixedUpdate")->title) == "On Physics Update");
    CHECK(VsSearchKeywords("OnCollision").find("On Bump") != std::string::npos);
    CHECK(VsSearchKeywords("OnFixedUpdate").find("On Steady Tick") != std::string::npos);
    CHECK(VsSearchKeywords("Delay").find("Delay") != std::string::npos);

    // Every row already in the table follows the rules, gated or not.
    for (const VsName& n : kVsNames) {
        const std::string why = LintVsTitle(n.title, n.kind);
        CHECK(why.empty());
        if (!why.empty()) std::printf("  table %s \"%s\": %s\n", n.type, n.title, why.c_str());
    }
    // Pin and flow-exit labels live in the engine's block table (OkayBuilder Stage 2): in the finished groups every one there
    // follows the pin rules too, shown in the editor or not. (The other groups still have short labels such as "B"; they are
    // renamed group by group, like the titles.)
    for (const okay::vs::BlockInfo& b : okay::vs::BlockTable()) {
        if (!Gated(b.cat)) continue;
        for (const okay::vs::BlockPin& p : b.ins) {
            const std::string why = LintVsPin(p.label.c_str());
            CHECK(why.empty());
            if (!why.empty()) std::printf("  block table %s pin \"%s\": %s\n", b.type.c_str(), p.label.c_str(), why.c_str());
        }
        for (const okay::vs::BlockPin& p : b.outs) {
            const std::string why = LintVsPin(p.label.c_str());
            CHECK(why.empty());
            if (!why.empty()) std::printf("  block table %s pin \"%s\": %s\n", b.type.c_str(), p.label.c_str(), why.c_str());
        }
    }

    // Generated bindings and text-script builtins use the same rules. The raw
    // identifier stays searchable (it is not the title).
    int apiNamed = 0, fnNamed = 0;
    for (const VsDef& d : Registry()) {
        const bool fn = d.type && std::strncmp(d.type, "Fn.", 3) == 0;
        const okay::vs::VsApiEntry* api = okay::vs::VsApiFind(d.type);
        const VsName* named = FindVsName(d.type);
        if (!fn && !api && !named) continue;
        VsNameKind kind = VsNameKind::Calculation;
        if (named) kind = named->kind;
        else if (d.title && std::strncmp(d.title, "On ", 3) == 0) kind = VsNameKind::Event;
        else if (d.title && (std::strncmp(d.title, "Is ", 3) == 0 || std::strncmp(d.title, "Has ", 4) == 0)) kind = VsNameKind::Question;
        else if (d.title && std::strncmp(d.title, "Get ", 4) == 0) kind = VsNameKind::Reading;
        else if (d.execIn) kind = VsNameKind::Action;
        const std::string why = LintVsTitle(d.title, kind);
        CHECK(why.empty());
        if (!why.empty()) std::printf("  %s title \"%s\": %s\n", d.type, d.title ? d.title : "", why.c_str());
        auto checkPins = [&](const std::vector<const char*>& pins) {
            for (const char* p : pins) {
                const std::string pinWhy = LintVsPin(p);
                CHECK(pinWhy.empty());
                if (!pinWhy.empty()) std::printf("  %s pin \"%s\": %s\n", d.type, p ? p : "", pinWhy.c_str());
            }
        };
        checkPins(d.dataIn);
        checkPins(d.dataOut);
        checkPins(d.execOut);
        const std::string keys = VsNodeSearchText(d.type);
        if (api) {
            CHECK(keys.find(api->title) != std::string::npos);
            CHECK(keys.find(api->member) != std::string::npos);
            ++apiNamed;
        }
        if (fn) {
            CHECK(keys.find(d.type + 3) != std::string::npos);
            ++fnNamed;
        }
        if (named && named->oldTitle && named->oldTitle[0])
            CHECK(keys.find(named->oldTitle) != std::string::npos);
    }
    CHECK(apiNamed > 50);
    CHECK(fnNamed > 100);
    std::printf("  friendly generated names: %d bindings, %d text-script builtins\n", apiNamed, fnNamed);

    okay::Log::sink = sink;
    TEST_MAIN_RESULT();
}
