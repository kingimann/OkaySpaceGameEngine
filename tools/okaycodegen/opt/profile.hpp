#pragma once

// Profile-guided optimization (docs/scripting/okayscript_systems_design.md section P; `okayscript build
// --profile-generate` and `--profile-use`). A training run of an instrumented program counts how many times each block
// of each function ran; a later build reads those counts and uses them where a guess was used before:
//   - the inliner (opt/inline.cpp) reads how hot each call site is (ProfileWeights) and scales a callee's counts into
//     the copy it makes;
//   - block positioning (layoutByProfile) puts the hot successor of each branch right after it, so the hot path falls
//     through and the branch is not taken (where the profile clearly favours it over the order the passes left);
//   - procedure positioning (the same) puts functions that call each other often next to each other and functions
//     that never ran after all the others;
//   - the register allocator (ir/ir.cpp assignRegs) weighs each use of a value by its block's count instead of a guess
//     from the loop depth.
// Where the counters go: one per block of each function, in the IR the front end made, before any optimization. The
// same program built again gives the same IR, so the counts belong to the same blocks; each function's line in the
// profile carries a hash of that IR (irHash) and its block count, and a function whose IR changed since the training
// run (a stale profile) is left without counts, which is the same as building without a profile. A call's count is its
// block's; an edge's is worked out from the blocks' counts (a successor with one predecessor gets its own count
// exactly, the other edge the rest).
//
// Written from: K. Pettis and R. C. Hansen, "Profile Guided Code Positioning", PLDI 1990 (procedure positioning by
// merging the heaviest call-graph edges, basic block positioning by chains joined along the heaviest edges, and the
// split of blocks that never ran); T. Ball and J. R. Larus, "Optimally Profiling and Tracing Programs" (1994) for the
// idea of deriving edge counts from fewer counters; the usual profile-feedback scheme of an instrumented build, a
// training run and a second build. Our own code and our own file format (below); nothing is taken from another
// compiler's implementation or profile format.
//
// The profile file is what the instrumented program writes at its end: the bytes of its global kProfileGlobal. A text
// head, then the counters as little-endian 64-bit numbers starting at an 8-aligned offset:
//   okayprof 1 <offset, 10 digits> <counter count> <function count>\n
//   f <IR hash, 16 hex digits> <block count> <function name>\n     (one per function, in counter order)
//   (zero bytes up to the offset) (the counters)
#include "ir/ir.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace okaycodegen {
namespace opt {

constexpr const char* kProfileGlobal = "__okay_profile";

// A hash of a function's IR (its blocks, instructions, names and parameters; not the source positions), the one the
// optimizer uses to see a round change nothing (opt/opt.cpp).
std::uint64_t irHash(const Function& f);

// What instrumentModule added: the global's size and where the counters start in it.
struct Instrumented {
    std::size_t counters = 0;
    std::size_t functions = 0;
    std::size_t offset = 0;  // of the first counter in the global
    std::size_t bytes = 0;   // the global's size: what the program writes
};
// Adds a counter to the start of every block of every function the optimizer understands, and the global
// kProfileGlobal holding the head and the counters. Call it on the IR the front end made, before optimizeModule.
// The counters are plain loads and stores (no atomic operations): with threads a few counts can be lost, which only
// makes the profile a little less exact.
Instrumented instrumentModule(Module& m);

struct ProfileFunction {
    std::string name;
    std::uint64_t hash = 0;
    std::vector<std::int64_t> counts;  // one per block, in block order
};
struct Profile {
    std::vector<ProfileFunction> funcs;
};
// Reads a profile file's bytes; false with `error` set when they are not one.
bool parseProfile(const std::vector<unsigned char>& bytes, Profile& p, std::string& error);

struct ProfileMatch {
    int matched = 0;  // functions that got counts
    int stale = 0;    // in the profile, but their IR changed: left without counts
    int missing = 0;  // not in the profile (new functions)
    std::vector<std::string> staleNames;
};
// Gives each function whose name, IR hash and block count match the profile its counts (Block::count, and
// Function::profiled). Call it at the same point instrumentModule was called (after the front end, before
// optimizeModule), with the same build options.
ProfileMatch applyProfile(Module& m, const Profile& p);

// The inliner's view of a profile (opt/inline.cpp): how hot a call site is.
enum class Heat { Unknown, Cold, Warm, Hot };
struct ProfileWeights {
    explicit ProfileWeights(const Module& m);
    // Cold: the block never ran in the training run. Hot: the block is among the hottest of the program (the blocks
    // that together make 99% of all counted block runs). Unknown when the caller has no profile.
    Heat callSite(const Function& caller, const Block& b) const;
    std::int64_t hotCount = 0;  // the smallest count that is Hot
};
// The count of a callee block's copy at one call site: its count scaled by the call's share of the callee's runs.
std::int64_t scaledCount(std::int64_t calleeBlock, std::int64_t calleeEntry, std::int64_t site);

// After optimizeModule, in a build with a profile: fills in the counts of blocks the passes made, positions the blocks
// of each profiled function, and (orderFunctions: an executable, where nothing outside sees the order) the functions.
void layoutByProfile(Module& m, bool orderFunctions);

// The top of each loop (a block a later block jumps back to) starts at a multiple of `bytes`, so a short loop body
// sits in as few fetch blocks as it can. In a function with a profile only loops whose top runs at least
// `minTrips` times per call of the function; without one, every loop. Call it last, after every pass that moves
// blocks; x86-64 only (padding on AArch64 would be executed instructions for nothing measured).
void alignLoops(Module& m, int bytes, int minTrips);

}  // namespace opt
}  // namespace okaycodegen
