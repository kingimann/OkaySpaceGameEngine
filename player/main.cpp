// OkaySpace Player: the standalone runtime that runs a built game.
//
//   okay-player [scene.okayscene] [--game-dir DIR] ...   (--help lists them)
//
// With no argument it loads the game beside the executable. The game itself is started by okay::player::RunCommandLine
// (player/PlayerRun.cpp), which the mobile app calls through okay::player::Run with options instead of a command line.
// Android compiles this file with main renamed to okay_player_main (platform/android/CMakeLists.txt).
#include "PlayerRun.hpp"

#if defined(_WIN32)
// Prefer the dedicated GPU on hybrid-graphics laptops (NVIDIA Optimus / AMD switchable): exported by the program itself,
// so the drivers run the game on the discrete NVIDIA/AMD GPU instead of the slower integrated one.
extern "C" {
    __declspec(dllexport) unsigned long NvOptimusEnablement = 1;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

int main(int argc, char** argv) { return okay::player::RunCommandLine(argc, argv); }
