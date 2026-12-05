// OkayRenderer's engine programs: the embedded copies, or OKAY_SHADER_DIR's (okay/Render/OkayRenderer/EngineShaders.hpp).
#include "okay/Render/OkayRenderer/EngineShaders.hpp"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace okay {
namespace okr {

bool EngineShaderSource(const std::string& name, std::string& source, std::string* path) {
    if (path) path->clear();
    if (const char* dir = std::getenv("OKAY_SHADER_DIR")) {
        if (*dir) {
            const std::string p = std::string(dir) + "/" + name + ".okayshader";
            std::ifstream f(p, std::ios::binary);
            if (f) {
                std::ostringstream ss;
                ss << f.rdbuf();
                source = ss.str();
                if (path) *path = p;
                return true;
            }
        }
    }
    const char* e = EmbeddedEngineShader(name.c_str());
    if (!e) return false;
    source = e;
    return true;
}

} // namespace okr
} // namespace okay
