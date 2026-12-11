#pragma once
// Shared by the Modeling lane's automation tests (test_automation_modeling.cpp, test_automation_highpoly.cpp): the
// editor with no window driving the one command table, the test's own JSON, and the measures every check uses.
// Include after test_framework.hpp.
#include "AutomationEditor.hpp"
#include "okay/Automation/Automation.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Modeling/Measure.hpp"
#include "okay/Modeling/ModelOps.hpp"
#include "okay/Render/Mesh.hpp"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

namespace modeltest {

// The test's own JSON: a typo in a test is a failed check, not a silent empty object.
inline okay::json::Value J(const std::string& text) {
    okay::json::Value parsed;
    std::string error;
    const bool read = okay::json::Parse(text, parsed, &error);
    CHECK(read);
    if (!read) std::printf("  the test's JSON does not parse (%s): %s\n", error.c_str(), text.c_str());
    return parsed;
}
inline float Volume(const okay::Mesh& m) { return okay::modeling::MeasureMesh(m).volume; }
inline okay::Vec3 SizeOf(const okay::Mesh& m) { okay::Vec3 lo, hi; m.Bounds(lo, hi); return hi - lo; }
inline bool Closed(const okay::Mesh& m) { const auto t = m.Topology(); return t.boundaryEdges == 0 && t.nonManifoldEdges == 0; }
inline okay::modeling::ModelOpResult Op(okay::Mesh& m, const char* id, okay::modeling::ModelOpArgs args = okay::modeling::ModelOpArgs(),
                                        okay::modeling::ModelOpSelection sel = okay::modeling::ModelOpSelection()) {
    const okay::modeling::ModelOpResult r = okay::modeling::RunModelOp(m, id, args, sel);
    if (!r.ok) std::cout << "  (" << id << ": " << r.message << ")\n";
    return r;
}
inline const char* ShotDir() { const char* d = std::getenv("OKAY_SHOT_DIR"); return d && *d ? d : nullptr; }

// The editor with no window, and the one command table every caller uses. A refusal is printed, so a failing check
// shows why; refusals the test expects are printed too, which is harmless.
struct Driver {
    okay::editor::EditorState ed;
    oked::automation::EditorHost host{ed, "headless"};
    okay::automation::Result Run(const std::string& command, const std::string& json = "{}") {
        const okay::json::Value args = J(json);
        okay::automation::Result answer = okay::automation::Commands().Run(host, command, args);
        if (!answer.ok) std::printf("  (%s refused: %s %s)\n", command.c_str(), answer.error.code.c_str(), answer.error.message.c_str());
        return answer;
    }
    okay::Mesh* MeshOf(const std::string& name) {
        okay::GameObject* g = ed.scene().Find(name);
        auto* mr = g ? g->GetComponent<okay::MeshRenderer>() : nullptr;
        return mr ? &mr->mesh : nullptr;
    }
};

} // namespace modeltest
