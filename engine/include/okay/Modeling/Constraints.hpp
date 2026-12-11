#pragma once
// Constraints kept true over a model's parts: a small solver over part placements (a move, and for parts that may be
// resized a size factor per axis), not over vertices. Each part is its box in the model's space; a constraint is a
// relation between boxes: a distance or a gap, one on top of another, centred, symmetric about a plane, aligned edges,
// equal sizes, a ratio (proportion), a height above the floor, or a real-world range. Solved by damped least squares
// (Levenberg-Marquardt, a general method) with a small pull toward where the parts stand, so the answer moves them as
// little as the constraints allow. What cannot be met is reported per constraint, with how far off it is, and the number
// of free directions left (moves no constraint holds).
//
// Used by recipes ("constraints" in a recipe, solved every time it is worked out, so a changed parameter keeps them true)
// and by model.constrain on a model's part objects.
// Written from the general Levenberg-Marquardt method (Levenberg 1944, Marquardt 1963) with a forward-difference
// Jacobian, and plain box geometry. Our own code and names; no other project's code.
#include "okay/Core/Json.hpp"
#include "okay/Math/Vec3.hpp"
#include <string>
#include <vector>

namespace okay::modeling::constraints {

/// One part as the solver sees it.
struct Item {
    std::string id;
    Vec3 lo, hi;              ///< its box now, in the model's space
    bool fixed = false;       ///< never moved (the floor, a part a person placed by hand)
    bool resizable = false;   ///< may be resized (a size factor per axis about its middle), else only moved
};

enum class Kind { Distance, Gap, OnTop, Centred, Symmetric, Aligned, Equal, Ratio, Height, Range };
const char* KindWord(Kind k);   ///< "distance", "gap", "on_top", "centred", "symmetric", "aligned", "equal", "ratio", "height", "range"

/// One constraint. `a` and `b` are part ids; `axis` 0 X, 1 Y, 2 Z, -1 = the kind's default.
///   distance  a's and b's middles `value` apart along `axis` (b minus a), or in straight line when axis is -1
///   gap       the empty space between a and b along `axis` (default x) is `value` (b after a)
///   on_top    a's bottom sits on b's top (plus `value`), and a's middle is inside b's box across
///   centred   a's middle on b's middle along `axis` (-1: x and z)
///   symmetric a and b mirror each other across the plane `axis` (default x) = `value`: their middles mirror and they
///             are level on the other two axes
///   aligned   a's `side` (min, max or centre) on b's along `axis` (default y, side min: they stand on one level)
///   equal     a's size along `axis` (-1: all three) equals b's
///   ratio     a's size along `axis` is `value` times b's (b's own axis `axisB`, -1 = the same)
///   height    a's bottom is `value` above the floor (y = 0)
///   range     a's `measure` stays within [lo, hi]: width, height, depth (sizes), x, y, z (its middle), bottom, top
struct Constraint {
    Kind kind = Kind::Distance;
    std::string a, b;
    int axis = -1, axisB = -1;
    double value = 0, lo = 0, hi = 0;
    std::string side = "min";      ///< aligned
    std::string measure;           ///< range
    std::string label;             ///< optional, echoed in reports
};

/// One constraint's state after solving.
struct Unmet {
    int index = -1;               ///< in the list given
    std::string kind, a, b, label;
    double off = 0;               ///< how far from met, in units (or the size ratio's units for ratio)
    std::string text;             ///< plain words: what was wanted and what it is
};

/// How one part was placed: moved by `move`, resized by `scale` about its middle (1, 1, 1 when not resizable).
struct Placement {
    std::string id;
    Vec3 move{0, 0, 0}, scale{1, 1, 1};
    Vec3 lo, hi;                  ///< its box after
};

struct Report {
    bool ok = false;              ///< every constraint is met to the tolerance
    std::string error;            ///< a malformed constraint (an unknown part, a bad axis); empty otherwise
    int errorIndex = -1;
    std::vector<Placement> placed;   ///< one per item, in order
    std::vector<Unmet> unmet;        ///< the constraints not met (empty when ok)
    double worst = 0;                ///< the largest distance from met over all constraints
    int freeDirections = 0;          ///< moves and resizes no constraint holds (0 = fully held)
    int rounds = 0;
    json::Value Json() const;        ///< {ok, worst, freeDirections, rounds, moved: [{id, move, scale}], unmet: [{index, kind, a, b, off, text}], error}
};

struct Options {
    double tolerance = 1e-4;   ///< a constraint is met when it is off by at most this much (units)
    int maxRounds = 100;
    /// A part that is only ever a constraint's `b` (the reference: the table a lamp sits on) stays where it is; only parts
    /// named as some constraint's `a` move. Off: every part that is not fixed may move.
    bool holdReferences = true;
};

/// Solve: place the items so every constraint holds, moving them as little as it can (a part that is never a constraint's
/// `a` stays put, Options::holdReferences). Never throws. Items are not
/// changed; the answer says where each goes.
Report Solve(const std::vector<Item>& items, const std::vector<Constraint>& list, const Options& opt = Options());

/// Read constraints from JSON: [{"kind": "on_top", "a": "cushion", "b": "seat"}, {"kind": "range", "a": "seat",
/// "measure": "y", "min": 0.4, "max": 0.5}, ...]. "axis" is "x", "y" or "z"; "value", "min", "max", "side", "measure",
/// "label" as above (min and max are lo and hi). False with `why` (and the entry's number in `where`) when malformed.
bool Read(const json::Value& list, std::vector<Constraint>& out, std::string& why, int* where = nullptr);
/// One constraint as JSON (as Read takes it).
json::Value ToJson(const Constraint& c);

} // namespace okay::modeling::constraints
