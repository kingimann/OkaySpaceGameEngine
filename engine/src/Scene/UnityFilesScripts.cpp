// Unity project import, scripts: script parts (MonoBehaviour documents) and the values saved on them, and the parts of
// a Unity class that no converter takes. Today both only leave a line in the report.
//
// Written from: the observable layout of Unity's text files (a MonoBehaviour document's `m_Script` reference to the
// C# file of its class). No Unity code or tool was used.

#include "UnityFilesInternal.hpp"

#include <filesystem>
#include <string>

namespace fs = std::filesystem;

namespace okay::unityfiles::detail {

bool ConvertOtherScript(Ctx& c, GameObject& /*go*/, const Document& d, const std::string& /*scriptClass*/) {
    const std::string g = d.body["m_Script"]["guid"].Str();
    const std::string p = (c.index && !g.empty()) ? c.index->PathOf(g) : std::string();
    c.report.Note("C# script components, which use Unity's script API" +
                  (p.empty() ? std::string() : ": " + fs::path(p).filename().string()));
    return false;
}

bool ConvertOtherPart(Ctx& c, GameObject& /*go*/, const Document& d) {
    c.report.Note(d.className + " components");
    return false;
}

}  // namespace okay::unityfiles::detail
