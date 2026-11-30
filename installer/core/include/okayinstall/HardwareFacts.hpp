#pragma once
// SystemFacts from okay::hw, the engine's hardware detection (engine/include/okay/Platform/Hardware.hpp). Only in the
// okayinstall_hw target, which compiles okay::hw's three source files on their own (they need nothing else from the
// engine), so the installer gets the same answers as the editor's System Information without linking the engine.
#include "okayinstall/Preflight.hpp"

namespace okayinstall {

/// The facts of this machine (no GPU probe: an installer does not need it and it takes time on Windows).
SystemFacts ProbeSystemFacts();

}  // namespace okayinstall
