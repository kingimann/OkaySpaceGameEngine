#pragma once
// ---------------------------------------------------------------------------
// OkayRenderer's engine programs: the .okayshader files in assets/shaders/okr (lit, shadow, shadow_cutout, clear, ui,
// post, sky, particles; terrain and water are surfaces), built into the engine (engine/CMakeLists.txt embeds them),
// so every program has them without shipping the files. OKAY_SHADER_DIR names a folder whose copies are used instead:
// edit a copy there and the scene renderer rebuilds the program while it runs (hot reload, ShaderCache.hpp
// ShaderLibrary). docs/rendering/okay_renderer_shaders.md.
// ---------------------------------------------------------------------------
#include <string>

namespace okay {
namespace okr {

/// The embedded text of an engine program by its file name without ".okayshader" ("lit"); null for an unknown name.
const char* EmbeddedEngineShader(const char* name);

/// Where an engine program comes from: the file in OKAY_SHADER_DIR when that folder has it (then `path` is set and the
/// program can be hot reloaded), else the embedded copy (`path` empty). False for an unknown name.
bool EngineShaderSource(const std::string& name, std::string& source, std::string* path = nullptr);

} // namespace okr
} // namespace okay
