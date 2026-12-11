// Modeling recipes as data (okay/Modeling/Recipe.hpp): reading the part graph, working its expressions out, repeats,
// conditions, sub-recipes, seeded variation and per-part overrides. Our own code; see the header for what it was
// written from.
#include "okay/Modeling/Recipe.hpp"

#include "okay/Components/UIVars.hpp"
#include "okay/Core/Random.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Math/Bounds.hpp"
#include "okay/Math/Quat.hpp"
#include "okay/Modeling/Constraints.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace okay::modeling::recipe {

using json::Value;

std::string WordKey(const std::string& s) {
    std::string w = okay::str::LowerAscii(s);
    for (char& ch : w) if (ch == '_' || ch == '-') ch = ' ';
    while (!w.empty() && w.back() == ' ') w.pop_back();
    while (!w.empty() && w.front() == ' ') w.erase(w.begin());
    return w;
}

bool IdUnder(const std::string& id, const std::string& key) {
    return !key.empty() && (id == key || (id.size() > key.size() && id.compare(0, key.size(), key) == 0 && id[key.size()] == '/'));
}

namespace {

// The fields a part node may have. Number fields take expressions as plain strings; word fields are kept as given.
const std::set<std::string>& NumberKeys() {
    static const std::set<std::string> k = {"width", "height", "depth", "radius", "sides", "rings", "steps",
                                            // the surfaces from curves (Curve.hpp; model.shape loft, sweep, revolve, patch, skin)
                                            "twist", "from", "to", "nu", "nv", "match", "between", "per_bone"};
    return k;
}
// Curve fields of the surfaces from curves: lists (of lists) of numbers or expressions, and curve definitions whose
// number fields are numbers or expressions ({"kind": "arc", "radius": "r"}).
const std::set<std::string>& CurveKeys() {
    static const std::set<std::string> k = {"sections", "path", "profile", "scales", "bottom", "top", "left", "right", "joints", "bones"};
    return k;
}
const std::set<std::string>& WordKeys() {
    static const std::set<std::string> k = {"shape", "pivot", "color", "closed", "straight", "template", "start", "designs", "strength",
                                            "loop", "caps", "closed_profile", "both_sides", "names"};
    return k;
}
const std::set<std::string>& NodeKeys() {
    static const std::set<std::string> k = {"name", "about", "repeat", "if", "at", "rotation", "on", "use", "with", "size", "points", "ops",
                                            "smooth", "values", "seed"};
    return k;
}
std::string KnownNodeKeys() {
    std::set<std::string> all = NodeKeys();
    for (const auto& x : NumberKeys()) all.insert(x);
    for (const auto& x : WordKeys()) all.insert(x);
    for (const auto& x : CurveKeys()) all.insert(x);
    std::string s;
    for (const auto& x : all) s += (s.empty() ? "" : ", ") + x;
    return s;
}

/// A box round points (okay::Bounds), read as its two corners.
struct Box {
    Bounds b;
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
    bool set = false;
    void Add(const Vec3& p) { b.Encapsulate(p); set = true; lo = b.Min(); hi = b.Max(); }
    void Add(const Box& o) { if (o.set) { Add(o.lo); Add(o.hi); } }
};

/// The box of `lo..hi` turned by `rotation` (degrees) and moved to `at`.
Box Placed(const Vec3& lo, const Vec3& hi, const Vec3& at, const Vec3& rotation) {
    const Quat q = Quat::Euler(rotation).Normalized();
    Box b;
    for (int k = 0; k < 8; ++k) {
        const Vec3 c{(k & 1) ? hi.x : lo.x, (k & 2) ? hi.y : lo.y, (k & 4) ? hi.z : lo.z};
        b.Add(at + q * c);
    }
    return b;
}

uivars::Value NumV(float f) {
    uivars::Value v;
    v.found = v.isNumber = true;
    v.number = f;
    v.text = uivars::FormatNumber(f);
    return v;
}

std::string Idx(std::size_t i) { return "[" + std::to_string(i) + "]"; }

struct Scope {
    std::map<std::string, uivars::Value> names;   ///< parameters, vars, the repeat's variables
    std::map<std::string, Box> anchors;           ///< a node's name -> the box of what it made, in this scope's space
    Box all;                                      ///< everything this scope made
    std::vector<const Value*> recipes;            ///< the "recipes" maps in reach, innermost last
    std::vector<std::string> using_;              ///< the recipes being used, outermost first (a loop is refused)
    std::string prefix, group, path;              ///< ids start with prefix; nodes sit in group; problems start with path
};

class Expander {
public:
    Expander(const Options& o, Expansion& out) : opt_(o), out_(out) {}

    bool Fail(const std::string& path, const std::string& message) {
        if (out_.problem.message.empty()) out_.problem = Problem{path, message};
        return false;
    }

    // ---- expressions ----
    bool Lookup(const Scope& sc, const std::string& name, uivars::Value& v) const {
        auto it = sc.names.find(name);
        if (it != sc.names.end()) { v = it->second; return true; }
        const std::size_t dot = name.rfind('.');
        if (dot == std::string::npos) return false;
        auto a = sc.anchors.find(name.substr(0, dot));
        if (a == sc.anchors.end() || !a->second.set) return false;
        const Box& b = a->second;
        const std::string f = name.substr(dot + 1);
        const Vec3 mid = (b.lo + b.hi) * 0.5f, size = b.hi - b.lo;
        float x = 0;
        if (f == "top") x = b.hi.y; else if (f == "bottom") x = b.lo.y;
        else if (f == "left") x = b.lo.x; else if (f == "right") x = b.hi.x;
        else if (f == "back") x = b.lo.z; else if (f == "front") x = b.hi.z;
        else if (f == "x") x = mid.x; else if (f == "y") x = mid.y; else if (f == "z") x = mid.z;
        else if (f == "width") x = size.x; else if (f == "height") x = size.y; else if (f == "depth") x = size.z;
        else return false;
        v = NumV(x);
        return true;
    }
    uivars::CallFn Calls() {
        return [this](const std::string& name, const std::vector<float>& a, float& out, std::string& why) {
            if (name != "rand") return false;
            okay::Random r(okay::Random::HashSeed(std::to_string(opt_.seed) + "|" + randKey_ + "|" + std::to_string(randCount_++)));
            const float u = r.Value();
            if (a.empty()) out = u;
            else if (a.size() == 2) out = a[0] + (a[1] - a[0]) * u;
            else why = "rand() takes no values (0 to 1) or two: rand(lowest, highest)";
            return true;
        };
    }
    bool Expr(const Scope& sc, const std::string& text, const std::string& path, float& out) {
        std::string err;
        const auto look = [&](const std::string& n) { uivars::Value v; Lookup(sc, n, v); return v; };
        if (!uivars::EvaluateNumberWith(look, text, out, &err, Calls())) {
            std::string known;
            int shown = 0;
            for (const auto& kv : sc.names) if (shown++ < 24) known += (known.empty() ? "" : ", ") + kv.first;
            if (err.find("unknown name") != std::string::npos) err += " (known here: " + known + (sc.anchors.empty() ? "" : ", and the parts made so far as name.top, name.x, name.width ...") + ")";
            return Fail(path, "'" + text + "': " + err);
        }
        return true;
    }
    uivars::Value ExprValue(const Scope& sc, const std::string& text, const std::string& path, bool& ok) {
        std::string err;
        const auto look = [&](const std::string& n) { uivars::Value v; Lookup(sc, n, v); return v; };
        uivars::Value v = uivars::EvaluateValueWith(look, text, &err, Calls());
        ok = err.empty();
        if (!ok) Fail(path, "'" + text + "': " + err);
        return v;
    }
    /// A number field: a number, true/false, or an expression.
    bool Num(const Scope& sc, const Value* v, const std::string& path, float& out) {
        if (!v) return Fail(path, "a number is missing");
        if (v->IsNumber()) {
            if (!std::isfinite(v->number)) return Fail(path, "not a real number");
            out = (float)v->number;
            return true;
        }
        if (v->IsBool()) { out = v->boolean ? 1.0f : 0.0f; return true; }
        if (v->IsString()) return Expr(sc, v->string[0] == '=' ? v->string.substr(1) : v->string, path, out);
        return Fail(path, "a number or an expression such as \"width / 2\"");
    }
    bool Vec(const Scope& sc, const Value* v, const std::string& path, Vec3& out) {
        if (!v) return true;
        if (!v->IsArray() || v->array.size() != 3) return Fail(path, "[x, y, z]: three numbers or expressions");
        float f[3];
        for (int k = 0; k < 3; ++k) if (!Num(sc, &v->array[(std::size_t)k], path + Idx((std::size_t)k), f[k])) return false;
        out = Vec3{f[0], f[1], f[2]};
        return true;
    }
    /// Steps and template values: a string starting with '=' is an expression, everything else stays as it is.
    bool Eq(const Scope& sc, const Value& in, const std::string& path, Value& out) {
        if (in.IsString() && !in.string.empty() && in.string[0] == '=') {
            float f = 0;
            if (!Expr(sc, in.string.substr(1), path, f)) return false;
            out = Value::Num(f);
            return true;
        }
        if (in.IsArray()) {
            out = Value::Arr();
            for (std::size_t i = 0; i < in.array.size(); ++i) { Value x; if (!Eq(sc, in.array[i], path + Idx(i), x)) return false; out.Push(std::move(x)); }
            return true;
        }
        if (in.IsObject()) {
            out = Value::Obj();
            for (const auto& kv : in.object) { Value x; if (!Eq(sc, kv.second, path + "." + kv.first, x)) return false; out.Set(kv.first, std::move(x)); }
            return true;
        }
        out = in;
        return true;
    }
    /// A curve field: every number or expression in its lists worked out; in a curve definition the word fields (kind,
    /// plane, mirror) and true/false stay as they are.
    bool NumTree(const Scope& sc, const Value& in, const std::string& path, Value& out) {
        if (in.IsArray()) {
            out = Value::Arr();
            for (std::size_t i = 0; i < in.array.size(); ++i) { Value x; if (!NumTree(sc, in.array[i], path + Idx(i), x)) return false; out.Push(std::move(x)); }
            return true;
        }
        if (in.IsObject()) {
            out = Value::Obj();
            for (const auto& kv : in.object) {
                Value x;
                if (kv.first == "kind" || kv.first == "plane" || kv.first == "mirror" || kv.second.IsBool()) x = kv.second;
                else if (!NumTree(sc, kv.second, path + "." + kv.first, x)) return false;
                out.Set(kv.first, std::move(x));
            }
            return true;
        }
        float f = 0;
        if (!Num(sc, &in, path, f)) return false;
        out = Value::Num(f);
        return true;
    }
    /// The recipe's "constraints" (Constraints.hpp), solved over its top-level parts after they are all placed: each
    /// part's `at` moves as little as the constraints allow. Numbers may be expressions over the parameters and vars. A
    /// constraint that cannot be met fails the recipe with what is off; the report goes to the expansion.
    bool Constrain(const Value& list, const Scope& sc) {
        if (!list.IsArray()) return Fail("constraints", "a list of constraints such as {\"kind\": \"on_top\", \"a\": \"lamp\", \"b\": \"table\"}");
        Value worked = Value::Arr();
        for (std::size_t i = 0; i < list.array.size(); ++i) {
            const Value& c = list.array[i];
            if (!c.IsObject()) return Fail("constraints" + Idx(i), "a constraint is an object: {kind, a, b, ...}");
            Value one = Value::Obj();
            for (const auto& kv : c.object) {
                if ((kv.first == "value" || kv.first == "min" || kv.first == "max") && kv.second.IsString()) {
                    float f = 0;
                    if (!Num(sc, &kv.second, "constraints" + Idx(i) + "." + kv.first, f)) return false;
                    one.Set(kv.first, Value::Num(f));
                } else one.Set(kv.first, kv.second);
            }
            worked.Push(std::move(one));
        }
        std::vector<constraints::Constraint> cs;
        std::string why;
        int where = -1;
        if (!constraints::Read(worked, cs, why, &where)) return Fail("constraints" + (where >= 0 ? Idx((std::size_t)where) : std::string()), why);
        std::vector<constraints::Item> items;
        std::vector<std::size_t> nodeOf;
        for (std::size_t i = 0; i < out_.nodes.size(); ++i) {
            const Node& n = out_.nodes[i];
            if (n.group || !n.parent.empty()) continue;   // the top-level parts
            const Box b = Placed(n.lo, n.hi, n.at, n.rotation);
            constraints::Item it;
            it.id = n.id; it.lo = b.lo; it.hi = b.hi;
            items.push_back(it);
            nodeOf.push_back(i);
        }
        const constraints::Report rep = constraints::Solve(items, cs);
        out_.constraints = rep.Json();
        if (!rep.error.empty()) return Fail("constraints" + Idx((std::size_t)std::max(0, rep.errorIndex)), rep.error + " (constraints work on the recipe's top-level parts by id)");
        if (!rep.ok) {
            std::string text;
            for (const auto& u : rep.unmet) text += (text.empty() ? "" : "; ") + u.text;
            return Fail("constraints" + Idx((std::size_t)rep.unmet.front().index), "they cannot all be met together: " + text);
        }
        for (std::size_t k = 0; k < items.size(); ++k) out_.nodes[nodeOf[k]].at += rep.placed[k].move;
        return true;
    }
    static bool Truthy(const uivars::Value& v) {
        if (!v.found) return false;
        if (v.isNumber) return v.number != 0.0f;
        const std::string t = okay::str::LowerAscii(v.text);
        return !(t.empty() || t == "0" || t == "false" || t == "no" || t == "off");
    }

    // ---- parameters ----
    /// Lay the given values (or defaults, varied by the seed) into the scope's names.
    bool Params(const Value& recipe, const Value& given, Scope& sc, const std::string& path, Value* used) {
        std::vector<Param> ps;
        Problem pr;
        if (!ReadParams(recipe, ps, &pr)) return Fail(sc.path + pr.path, pr.message);
        if (given.IsObject())
            for (const auto& kv : given.object) {
                bool known = false;
                for (const Param& p : ps) known |= p.id == kv.first;
                if (!known) {
                    std::string list;
                    for (const Param& p : ps) list += (list.empty() ? "" : ", ") + p.id;
                    return Fail(path + "." + kv.first, "the recipe has no parameter '" + kv.first + "'" + (list.empty() ? std::string(" (it has none)") : " (it has: " + list + ")"));
                }
            }
        for (const Param& p : ps) {
            const Value* g = given.Get(p.id);
            const std::string where = path + "." + p.id;
            uivars::Value v;
            if (p.kind == "choice") {
                std::string w = p.defWord;
                if (g) {
                    if (!g->IsString()) return Fail(where, "one of the words: " + Join(p.choices));
                    if (std::find(p.choices.begin(), p.choices.end(), g->string) == p.choices.end()) return Fail(where, "'" + g->string + "' is not one of " + Join(p.choices));
                    w = g->string;
                }
                v.found = true;
                v.text = w;
                if (used) used->Set(p.id, Value::Str(w));
            } else {
                double x = p.def;
                if (g) {
                    if (g->IsBool()) x = g->boolean ? 1 : 0;
                    else if (g->IsNumber() && std::isfinite(g->number)) x = g->number;
                    else return Fail(where, p.kind == "bool" ? "true or false" : "a number");
                    if (p.kind == "int" && x != std::floor(x)) return Fail(where, "a whole number");
                    if (p.kind == "bool" && x != 0 && x != 1) return Fail(where, "true or false");
                    if (p.ranged && (x < p.min - 1e-9 || x > p.max + 1e-9)) {
                        char buf[160];
                        std::snprintf(buf, sizeof buf, "%g is outside %g to %g", x, p.min, p.max);
                        return Fail(where, buf);
                    }
                } else if (opt_.vary && p.vary > 0 && (p.kind == "number" || p.kind == "int")) {
                    okay::Random r(okay::Random::HashSeed(std::to_string(opt_.seed) + "|" + sc.prefix + "param:" + p.id));
                    x += p.vary * (2.0 * (double)r.Value() - 1.0);
                    if (p.ranged) x = std::min(std::max(x, p.min), p.max);
                    if (p.kind == "int") x = std::round(x);
                }
                v = NumV((float)x);
                if (used) used->Set(p.id, p.kind == "bool" ? Value::Boolean(x != 0) : Value::Num(std::round(x * 1e6) / 1e6));
            }
            sc.names[p.id] = v;
        }
        return true;
    }
    static std::string Join(const std::vector<std::string>& w) { std::string s; for (const auto& x : w) s += (s.empty() ? "" : ", ") + x; return s; }

    // ---- repeats ----
    struct Combo { std::vector<std::pair<std::string, float>> vars; std::string suffix; };
    bool Repeats(const Scope& sc, const Value* r, const std::string& path, std::vector<Combo>& out) {
        out.assign(1, Combo{});
        if (!r || r->IsNull()) return true;
        std::vector<const Value*> levels;
        if (r->IsArray()) for (const Value& x : r->array) levels.push_back(&x); else levels.push_back(r);
        for (std::size_t li = 0; li < levels.size(); ++li) {
            const Value& lv = *levels[li];
            const std::string where = r->IsArray() ? path + Idx(li) : path;
            std::string as = "i";
            std::vector<float> vals;
            if (lv.IsObject()) {
                for (const auto& kv : lv.object)
                    if (kv.first != "count" && kv.first != "values" && kv.first != "as") return Fail(where + "." + kv.first, "a repeat has count (how many), values (a list) and as (the variable's name, default i)");
                if (const Value* a = lv.Get("as")) { if (!a->IsString() || a->string.empty()) return Fail(where + ".as", "a name"); as = a->string; }
                if (const Value* vs = lv.Get("values")) {
                    if (!vs->IsArray() || vs->array.empty() || vs->array.size() > 256) return Fail(where + ".values", "a list of 1 to 256 numbers");
                    for (std::size_t k = 0; k < vs->array.size(); ++k) { float f = 0; if (!Num(sc, &vs->array[k], where + ".values" + Idx(k), f)) return false; vals.push_back(f); }
                } else {
                    float n = 0;
                    if (!Num(sc, lv.Get("count"), where + ".count", n)) return false;
                    if (n < 0 || n > 256 || n != std::floor(n)) return Fail(where + ".count", "a whole number from 0 to 256 (it was " + uivars::FormatNumber(n) + ")");
                    for (int k = 0; k < (int)n; ++k) vals.push_back((float)k);
                }
            } else {
                float n = 0;
                if (!Num(sc, &lv, where, n)) return false;
                if (n < 0 || n > 256 || n != std::floor(n)) return Fail(where, "a whole number from 0 to 256 (it was " + uivars::FormatNumber(n) + ")");
                for (int k = 0; k < (int)n; ++k) vals.push_back((float)k);
            }
            std::vector<Combo> next;
            for (const Combo& c : out)
                for (std::size_t k = 0; k < vals.size(); ++k) {
                    Combo d = c;
                    d.vars.emplace_back(as, vals[k]);
                    d.suffix += "/" + std::to_string(k);
                    next.push_back(std::move(d));
                    if ((int)next.size() > opt_.maxParts) return Fail(where, "the repeat makes more than " + std::to_string(opt_.maxParts) + " copies");
                }
            out = std::move(next);
        }
        return true;
    }

    // ---- overrides ----
    const Value* OverrideFor(const std::string& id) const {
        if (!opt_.overrides.IsObject()) return nullptr;
        const Value* best = nullptr;
        std::size_t bestLen = 0;
        for (const auto& kv : opt_.overrides.object)
            if (IdUnder(id, kv.first) && kv.first.size() >= bestLen) { best = &kv.second; bestLen = kv.first.size(); }
        return best;
    }

    // ---- recipes ----
    bool FindRecipe(const Scope& sc, const std::string& name, Value& out) {
        for (auto it = sc.recipes.rbegin(); it != sc.recipes.rend(); ++it)
            if (const Value* r = (*it)->Get(name)) { out = *r; return true; }
        if (opt_.library && opt_.library(name, out)) return true;
        return FindBuiltin(name, out);
    }

    bool Recipe(const Value& recipe, const Value& given, Scope& sc, Value* used) {
        if (!recipe.IsObject()) return Fail(sc.path, "a recipe is an object: {\"params\": {...}, \"parts\": [...]}");
        for (const auto& kv : recipe.object) {
            static const std::set<std::string> top = {"name", "about", "kind", "params", "vars", "parts", "recipes", "seed", "constraints"};
            if (!top.count(kv.first)) return Fail(sc.path + kv.first, "a recipe has name, about, kind, params, vars, parts, recipes and constraints ('" + kv.first + "' is not one of them)");
        }
        if (const Value* rs = recipe.Get("recipes")) {
            if (!rs->IsObject()) return Fail(sc.path + "recipes", "an object of recipes by name");
            sc.recipes.push_back(rs);
        }
        if (!Params(recipe, given, sc, sc.path + "values", used)) return false;
        if (const Value* vars = recipe.Get("vars")) {
            if (!vars->IsObject()) return Fail(sc.path + "vars", "an object: {\"name\": number or expression}");
            randKey_ = sc.prefix + "vars";
            randCount_ = 0;
            for (const auto& kv : vars->object) {
                float f = 0;
                if (!Num(sc, &kv.second, sc.path + "vars." + kv.first, f)) return false;
                sc.names[kv.first] = NumV(f);
            }
        }
        const Value* parts = recipe.Get("parts");
        if (!parts || !parts->IsArray()) return Fail(sc.path + "parts", "a list of parts");
        for (std::size_t i = 0; i < parts->array.size(); ++i)
            if (!NodeAt(parts->array[i], sc, sc.path + "parts" + Idx(i))) return false;
        return true;
    }

    bool NodeAt(const Value& n, Scope& sc, const std::string& path) {
        if (!n.IsObject()) return Fail(path, "a part is an object: {\"name\": ..., \"shape\": ...}");
        for (const auto& kv : n.object)
            if (!NodeKeys().count(kv.first) && !NumberKeys().count(kv.first) && !WordKeys().count(kv.first) && !CurveKeys().count(kv.first))
                return Fail(path + "." + kv.first, "a part has no field '" + kv.first + "' (it may have: " + KnownNodeKeys() + ")");
        const Value* nm = n.Get("name");
        if (!nm || !nm->IsString() || nm->string.empty()) return Fail(path + ".name", "every part needs a name");
        const std::string& name = nm->string;
        if (name.find_first_of("/.#") != std::string::npos) return Fail(path + ".name", "a name may not have /, . or # in it");
        std::vector<Combo> combos;
        if (!Repeats(sc, n.Get("repeat"), path + ".repeat", combos)) return false;
        for (const Combo& c : combos) {
            std::map<std::string, uivars::Value> saved = sc.names;
            for (const auto& v : c.vars) sc.names[v.first] = NumV(v.second);
            const std::string id = sc.prefix + name + c.suffix;
            randKey_ = id;
            randCount_ = 0;
            bool keep = true;
            if (const Value* cond = n.Get("if")) {
                if (cond->IsBool()) keep = cond->boolean;
                else if (cond->IsNumber()) keep = cond->number != 0;
                else if (cond->IsString()) { bool ok = true; const uivars::Value v = ExprValue(sc, cond->string, path + ".if", ok); if (!ok) return false; keep = Truthy(v); }
                else return Fail(path + ".if", "a condition such as \"arms\" or \"legs > 3\"");
            }
            if (keep) {
                const Value* ov = OverrideFor(id);
                const Value* rm = ov ? ov->Get("remove") : nullptr;
                const Value* set = ov ? ov->Get("set") : nullptr;
                Value merged;
                if (set && set->IsObject()) {   // this one part's fields changed by hand (model.part.edit replace)
                    merged = n;
                    for (const auto& kv : set->object) {
                        if (kv.first == "name" || kv.first == "repeat" || kv.first == "if") continue;
                        if (kv.second.IsNull()) { auto& o = merged.object; o.erase(std::remove_if(o.begin(), o.end(), [&](const std::pair<std::string, Value>& x) { return x.first == kv.first; }), o.end()); }
                        else merged.Set(kv.first, kv.second);
                    }
                }
                const Value& use = (set && set->IsObject()) ? merged : n;
                if (!(rm && rm->IsBool() && rm->boolean))
                    if (!(use.Get("use") ? Use(use, name, id, sc, path) : Part(use, name, id, sc, path))) return false;
            }
            sc.names = std::move(saved);
        }
        return true;
    }

    bool NewId(const std::string& id, const std::string& path) {
        if (!ids_.insert(id).second) return Fail(path, "two parts would both be '" + id + "': give one another name, or a condition that leaves one out");
        if (++count_ > opt_.maxParts) return Fail(path, "the recipe makes more than " + std::to_string(opt_.maxParts) + " parts");
        return true;
    }

    /// Place a node's local box at `at`/`rotation`, after "on" (rest on another part's top, centred on it).
    bool Place(const Value& n, Scope& sc, const std::string& path, Node& node) {
        if (!Vec(sc, n.Get("at"), path + ".at", node.at) || !Vec(sc, n.Get("rotation"), path + ".rotation", node.rotation)) return false;
        if (const Value* on = n.Get("on")) {
            if (!on->IsString()) return Fail(path + ".on", "the name of a part made earlier");
            auto a = sc.anchors.find(on->string);
            if (a == sc.anchors.end() || !a->second.set) return Fail(path + ".on", "there is no part '" + on->string + "' made before this one");
            const Box self = Placed(node.lo, node.hi, Vec3{0, 0, 0}, node.rotation);
            const Box& b = a->second;
            node.at = node.at + Vec3{(b.lo.x + b.hi.x) * 0.5f, b.hi.y - self.lo.y, (b.lo.z + b.hi.z) * 0.5f};
        }
        return true;
    }

    bool Part(const Value& n, const std::string& name, const std::string& id, Scope& sc, const std::string& path) {
        if (!NewId(id, path)) return false;
        Node node;
        node.id = id;
        node.name = name;
        node.parent = sc.group;
        node.path = path;
        Value spec = Value::Obj();
        const bool isTemplate = n.Get("template") != nullptr;
        if (!isTemplate) {
            const Value* sh = n.Get("shape");
            spec.Set("shape", sh && sh->IsString() ? *sh : Value::Str("box"));
        }
        for (const auto& kv : n.object) {
            const std::string& k = kv.first;
            const std::string where = path + "." + k;
            if (NumberKeys().count(k)) { float f = 0; if (!Num(sc, &kv.second, where, f)) return false; spec.Set(k, Value::Num(f)); }
            else if (k == "size") {
                if (!kv.second.IsArray() || kv.second.array.size() != 3) return Fail(where, "[width, height, depth]");
                const char* keys[3] = {"width", "height", "depth"};
                for (std::size_t a = 0; a < 3; ++a) { float f = 0; if (!Num(sc, &kv.second.array[a], where + Idx(a), f)) return false; spec.Set(keys[a], Value::Num(f)); }
            } else if (k == "points") {
                if (!kv.second.IsArray()) return Fail(where, "a list of points");
                Value pts = Value::Arr();
                for (std::size_t r = 0; r < kv.second.array.size(); ++r) {
                    const Value& row = kv.second.array[r];
                    if (!row.IsArray()) return Fail(where + Idx(r), "a point: [a, b] or [x, y, z]");
                    Value out = Value::Arr();
                    for (std::size_t c = 0; c < row.array.size(); ++c) { float f = 0; if (!Num(sc, &row.array[c], where + Idx(r) + Idx(c), f)) return false; out.Push(Value::Num(f)); }
                    pts.Push(std::move(out));
                }
                spec.Set("points", std::move(pts));
            } else if (k == "smooth") {
                if (kv.second.IsBool()) spec.Set("smooth", kv.second);
                else { float f = 0; if (!Num(sc, &kv.second, where, f)) return false; spec.Set("smooth", Value::Num(f)); }
            } else if (k == "values") { Value v; if (!Eq(sc, kv.second, where, v)) return false; spec.Set("values", std::move(v)); }
            else if (k == "seed") { float f = 0; if (!Num(sc, &kv.second, where, f)) return false; spec.Set("seed", Value::Num(std::floor(f))); }
            else if (CurveKeys().count(k)) { Value v; if (!NumTree(sc, kv.second, where, v)) return false; spec.Set(k, std::move(v)); }
            else if (WordKeys().count(k) && k != "shape") spec.Set(k, kv.second);
        }
        // The ops steps are its features: each has an id (given, or op1, op2 ...), changed or left out by an override.
        const Value* ov = OverrideFor(id);
        const Value* fo = ov ? ov->Get("features") : nullptr;
        if (const Value* ops = n.Get("ops")) {
            if (!ops->IsArray()) return Fail(path + ".ops", "a list of model.apply steps: [{\"op\": ..., \"args\": {...}}]");
            Value steps = Value::Arr();
            for (std::size_t s = 0; s < ops->array.size(); ++s) {
                const Value& st = ops->array[s];
                const std::string where = path + ".ops" + Idx(s);
                if (!st.IsObject()) return Fail(where, "a step: {\"op\": ..., \"args\": {...}}");
                std::string fid = "op" + std::to_string(s + 1);
                if (const Value* fi = st.Get("id")) { if (!fi->IsString() || fi->string.empty()) return Fail(where + ".id", "a name for this feature"); fid = fi->string; }
                if (std::find(node.features.begin(), node.features.end(), fid) != node.features.end()) return Fail(where + ".id", "two features of one part are both '" + fid + "'");
                Value step;
                if (!Eq(sc, st, where, step)) return false;
                Value clean = Value::Obj();
                for (const auto& kv : step.object) if (kv.first != "id") clean.Set(kv.first, kv.second);
                if (const Value* f = fo ? fo->Get(fid) : nullptr) {
                    if (f->IsNull()) continue;   // removed
                    if (f->IsObject()) {
                        Value args = clean.Get("args") ? *clean.Get("args") : Value::Obj();
                        for (const auto& kv : f->object) args.Set(kv.first, kv.second);
                        clean.Set("args", std::move(args));
                    }
                }
                node.features.push_back(fid);
                steps.Push(std::move(clean));
            }
            if (!steps.array.empty()) spec.Set("ops", std::move(steps));
        }
        node.spec = std::move(spec);
        node.signature = json::Write(node.spec);
        // The mesh's box: from the builder, or worked out from the sizes when there is none.
        std::string err;
        if (opt_.build) {
            if (!opt_.build(node, node.lo, node.hi, err)) return Fail(path, err.empty() ? "the part could not be made" : err);
        } else {
            auto f = [&](const char* k, float d) { const Value* v = node.spec.Get(k); return v && v->IsNumber() ? (float)v->number : d; };
            const float r = f("radius", 0.5f);
            const bool round = node.spec.Get("radius") != nullptr;
            const Vec3 half{round ? r : f("width", 1) * 0.5f, f("height", round ? 2 * r : 1) * 0.5f, round ? r : f("depth", 1) * 0.5f};
            node.lo = half * -1.0f;
            node.hi = half;
            const Value* pv = node.spec.Get("pivot");
            if (pv && pv->IsString() && pv->string == "bottom") { node.lo.y = 0; node.hi.y = half.y * 2; }
        }
        if (!Place(n, sc, path, node)) return false;
        const Box b = Placed(node.lo, node.hi, node.at, node.rotation);
        sc.anchors[name].Add(b);
        sc.all.Add(b);
        out_.nodes.push_back(std::move(node));
        return true;
    }

    bool Use(const Value& n, const std::string& name, const std::string& id, Scope& sc, const std::string& path) {
        const Value* u = n.Get("use");
        if (!u->IsString() || u->string.empty()) return Fail(path + ".use", "the name of a recipe");
        for (const char* k : {"shape", "points", "ops", "size", "template", "values"})
            if (n.Get(k)) return Fail(path + "." + k, "a part that uses another recipe takes only name, use, with, repeat, if, at, rotation and on");
        const std::string rname = u->string;
        if (std::find(sc.using_.begin(), sc.using_.end(), rname) != sc.using_.end()) return Fail(path + ".use", "'" + rname + "' uses itself");
        if (sc.using_.size() >= 6) return Fail(path + ".use", "recipes may use one another at most 6 deep");
        Value sub;
        if (!FindRecipe(sc, rname, sub)) return Fail(path + ".use", "there is no recipe '" + rname + "' (in this recipe's \"recipes\", the project's or the built-in ones)");
        if (!NewId(id, path)) return false;
        // The values for the used recipe: words for its choices, numbers (or expressions here) for the rest.
        std::vector<Param> ps;
        Problem pr;
        if (!ReadParams(sub, ps, &pr)) return Fail(path + ".use(" + rname + ")." + pr.path, pr.message);
        Value given = Value::Obj();
        if (const Value* with = n.Get("with")) {
            if (!with->IsObject()) return Fail(path + ".with", "an object: {\"parameter\": value}");
            for (const auto& kv : with->object) {
                const Param* p = nullptr;
                for (const Param& x : ps) if (x.id == kv.first) p = &x;
                const std::string where = path + ".with." + kv.first;
                if (p && p->kind == "choice") {
                    if (kv.second.IsString() && std::find(p->choices.begin(), p->choices.end(), kv.second.string) != p->choices.end()) { given.Set(kv.first, kv.second); continue; }
                    if (!kv.second.IsString()) return Fail(where, "one of the words: " + Join(p->choices));
                    bool ok = true;
                    const uivars::Value v = ExprValue(sc, kv.second.string, where, ok);
                    if (!ok) return false;
                    given.Set(kv.first, Value::Str(v.text));
                } else if (p && p->kind == "bool" && kv.second.IsBool()) given.Set(kv.first, kv.second);
                else { float f = 0; if (!Num(sc, &kv.second, where, f)) return false; given.Set(kv.first, Value::Num(f)); }
            }
        }
        Node g;
        g.id = id;
        g.name = name;
        g.parent = sc.group;
        g.group = true;
        g.recipe = rname;
        g.path = path;
        if (!Vec(sc, n.Get("at"), path + ".at", g.at) || !Vec(sc, n.Get("rotation"), path + ".rotation", g.rotation)) return false;
        const std::size_t at = out_.nodes.size();
        out_.nodes.push_back(g);
        Scope inner;
        inner.recipes = sc.recipes;
        inner.using_ = sc.using_;
        inner.using_.push_back(rname);
        inner.prefix = id + "/";
        inner.group = id;
        inner.path = path + ".use(" + rname + ").";
        if (!Recipe(sub, given, inner, nullptr)) return false;
        Node& gn = out_.nodes[at];
        gn.lo = inner.all.lo;
        gn.hi = inner.all.hi;
        // "on" for a group: rest its whole box on the other part.
        if (const Value* on = n.Get("on")) {
            if (!on->IsString()) return Fail(path + ".on", "the name of a part made earlier");
            auto a = sc.anchors.find(on->string);
            if (a == sc.anchors.end() || !a->second.set) return Fail(path + ".on", "there is no part '" + on->string + "' made before this one");
            const Box self = Placed(gn.lo, gn.hi, Vec3{0, 0, 0}, gn.rotation);
            gn.at = gn.at + Vec3{(a->second.lo.x + a->second.hi.x) * 0.5f, a->second.hi.y - self.lo.y, (a->second.lo.z + a->second.hi.z) * 0.5f};
        }
        if (inner.all.set) {
            const Box b = Placed(gn.lo, gn.hi, gn.at, gn.rotation);
            sc.anchors[name].Add(b);
            sc.all.Add(b);
        }
        return true;
    }

private:
    const Options& opt_;
    Expansion& out_;
    std::set<std::string> ids_;
    int count_ = 0;
    std::string randKey_;
    int randCount_ = 0;
};

} // namespace

bool ReadParams(const Value& recipe, std::vector<Param>& out, Problem* problem) {
    out.clear();
    auto fail = [&](const std::string& path, const std::string& m) { if (problem) *problem = Problem{path, m}; return false; };
    const Value* ps = recipe.Get("params");
    if (!ps) return true;
    if (!ps->IsObject()) return fail("params", "an object: {\"name\": default or {default, min, max, type, choices, vary, about}}");
    for (const auto& kv : ps->object) {
        Param p;
        p.id = kv.first;
        const std::string where = "params." + kv.first;
        if (p.id.empty() || p.id.find_first_of(" ./#+-*%()!<>=&|,\"'") != std::string::npos || std::isdigit((unsigned char)p.id[0]))
            return fail(where, "a parameter's name is a word of letters, digits and _");
        const Value& d = kv.second;
        const Value* def = &d;
        if (d.IsObject()) {
            for (const auto& f : d.object) {
                static const std::set<std::string> keys = {"default", "min", "max", "type", "choices", "vary", "about"};
                if (!keys.count(f.first)) return fail(where + "." + f.first, "a parameter has default, min, max, type, choices, vary and about");
            }
            def = d.Get("default");
            if (const Value* a = d.Get("about")) if (a->IsString()) p.about = a->string;
            if (const Value* c = d.Get("choices")) {
                if (!c->IsArray() || c->array.empty()) return fail(where + ".choices", "a list of words");
                for (const Value& w : c->array) { if (!w.IsString()) return fail(where + ".choices", "a list of words"); p.choices.push_back(w.string); }
                p.kind = "choice";
            }
            if (const Value* t = d.Get("type")) {
                if (!t->IsString() || (t->string != "number" && t->string != "int" && t->string != "bool" && t->string != "choice")) return fail(where + ".type", "number, int, bool or choice");
                p.kind = t->string;
            }
            const Value* mn = d.Get("min");
            const Value* mx = d.Get("max");
            if (mn || mx) {
                if (!mn || !mx || !mn->IsNumber() || !mx->IsNumber() || mn->number > mx->number) return fail(where, "min and max are two numbers, min no larger than max");
                p.min = mn->number; p.max = mx->number; p.ranged = true;
            }
            if (const Value* v = d.Get("vary")) { if (!v->IsNumber() || v->number < 0) return fail(where + ".vary", "a number from 0"); p.vary = v->number; }
        }
        if (!def) return fail(where + ".default", "a default value");
        if (def->IsBool()) { if (p.kind == "number") p.kind = "bool"; p.def = def->boolean ? 1 : 0; }
        else if (def->IsNumber()) {
            p.def = def->number;
            if (p.kind == "int" && p.def != std::floor(p.def)) return fail(where + ".default", "a whole number");
        } else if (def->IsString()) {
            if (p.kind != "choice") {
                if (!d.IsObject()) return fail(where, "a word needs its choices: {\"default\": \"" + def->string + "\", \"choices\": [...]}");
                return fail(where + ".default", "a number (or give choices for a word)");
            }
            if (std::find(p.choices.begin(), p.choices.end(), def->string) == p.choices.end()) return fail(where + ".default", "'" + def->string + "' is not one of its choices");
            p.defWord = def->string;
        } else return fail(where + ".default", "a number, true/false or a word");
        if (p.kind == "choice" && p.defWord.empty()) return fail(where + ".default", "one of its choices");
        if (p.ranged && (p.def < p.min || p.def > p.max)) return fail(where + ".default", "inside min to max");
        out.push_back(std::move(p));
    }
    return true;
}

Expansion Expand(const Value& recipe, const Options& opt) {
    Expansion out;
    out.values = Value::Obj();
    if (const Value* n = recipe.Get("name")) if (n->IsString()) out.name = n->string;
    if (const Value* k = recipe.Get("kind")) if (k->IsString()) out.kind = k->string;
    if (const Value* a = recipe.Get("about")) if (a->IsString()) out.about = a->string;
    Expander ex(opt, out);
    Scope top;
    const Value given = opt.values.IsObject() ? opt.values : Value::Obj();
    out.ok = ex.Recipe(recipe, given, top, &out.values);
    if (out.ok) if (const Value* cs = recipe.Get("constraints")) out.ok = ex.Constrain(*cs, top);
    if (!out.ok) out.nodes.clear();
    return out;
}

Value Describe(const Value& recipe) {
    Value out = Value::Obj();
    for (const char* k : {"name", "about", "kind"}) if (const Value* v = recipe.Get(k)) if (v->IsString()) out.Set(k, *v);
    std::vector<Param> ps;
    Problem pr;
    Value params = Value::Arr();
    if (ReadParams(recipe, ps, &pr))
        for (const Param& p : ps) {
            Value row = Value::Obj().Set("id", Value::Str(p.id)).Set("kind", Value::Str(p.kind));
            if (p.kind == "choice") {
                Value w = Value::Arr();
                for (const auto& c : p.choices) w.Push(Value::Str(c));
                row.Set("default", Value::Str(p.defWord)).Set("choices", std::move(w));
            } else if (p.kind == "bool") row.Set("default", Value::Boolean(p.def != 0));
            else row.Set("default", Value::Num(p.def));
            if (p.ranged) row.Set("min", Value::Num(p.min)).Set("max", Value::Num(p.max));
            if (p.vary > 0) row.Set("vary", Value::Num(p.vary));
            if (!p.about.empty()) row.Set("about", Value::Str(p.about));
            params.Push(std::move(row));
        }
    else out.Set("problem", Value::Str(pr.Text()));
    out.Set("params", std::move(params));
    Value parts = Value::Arr(), uses = Value::Arr();
    if (const Value* ps2 = recipe.Get("parts"))
        for (const Value& n : ps2->array) {
            const Value* nm = n.Get("name");
            if (nm && nm->IsString()) parts.Push(*nm);
            if (const Value* u = n.Get("use")) if (u->IsString()) uses.Push(*u);
        }
    out.Set("parts", std::move(parts));
    if (!uses.array.empty()) out.Set("uses", std::move(uses));
    return out;
}

// ---- The built-in recipes ----------------------------------------------------------------------------------------------
//
// Sizes in metres from general knowledge of the things (a dining seat is about 0.45 m high, a table top about 0.75 m), typed
// here; "at" is the middle of a part's box from the model's foot (0, 0, 0 = the middle of the bottom), +y up, the front
// faces +z. All but the table set were model.build's parts lists; they gained parameters where a size is worth changing.
// Things a guided template makes (a chair, a table, a car ...) are not written here again: a recipe uses the template
// as a part ("template": "furniture"), as the table set does.

const std::vector<Builtin>& Builtins() {
    static const std::vector<Builtin> k = {
        {"table_set", "A dining set: a table and up to four chairs round it, two on each long side, each from the furniture template.", R"J({
 "name": "Table set", "kind": "table",
 "params": {"chairs": {"default": 4, "type": "int", "min": 0, "max": 4, "about": "how many chairs"},
  "length": {"default": 1.4, "min": 0.8, "max": 3.0, "vary": 0.1}, "width": {"default": 0.85, "min": 0.6, "max": 1.5, "vary": 0.05}},
 "parts": [
  {"name": "table", "template": "furniture", "start": "table", "values": {"width": "=length", "depth": "=width", "height": 0.75}},
  {"name": "chair", "repeat": "chairs", "template": "furniture", "start": "chair",
   "at": ["(i%2*2-1)*length/4", 0, "(floor(i/2)*2-1)*(width/2 + 0.12)"], "rotation": [0, "if(floor(i/2) == 1, 180, 0)", 0]}]})J"},
        {"table_lamp", "A table lamp: a round base, a stem and a shade.", R"J({
 "name": "Table lamp", "kind": "table_lamp",
 "params": {"height": {"default": 0.55, "min": 0.25, "max": 0.85, "vary": 0.05}, "shade_r": {"default": 0.16, "min": 0.06, "max": 0.3, "vary": 0.02}},
 "vars": {"stem_h": "height - 0.23"},
 "parts": [
  {"name": "Base", "shape": "cylinder", "radius": 0.09, "height": 0.03, "sides": 24, "at": [0, 0.015, 0], "color": "#3b3b3b"},
  {"name": "Stem", "shape": "cylinder", "radius": 0.012, "height": "stem_h", "sides": 12, "at": [0, "0.03 + stem_h/2", 0], "color": "#b08d57"},
  {"name": "Shade", "shape": "lathe", "points": [[0, 0], ["shade_r", 0], ["shade_r*0.625", 0.2], [0, 0.2]], "sides": 24, "at": [0, "height - 0.1", 0], "color": "#f2e6c8"}]})J"},
        {"floor_lamp", "A floor lamp: a base, a tall pole and a shade.", R"J({
 "name": "Floor lamp", "kind": "floor_lamp",
 "params": {"height": {"default": 1.79, "min": 1.3, "max": 2.0, "vary": 0.06}},
 "vars": {"pole_h": "height - 0.34"},
 "parts": [
  {"name": "Base", "shape": "cylinder", "radius": 0.16, "height": 0.04, "sides": 24, "at": [0, 0.02, 0], "color": "#2f2f2f"},
  {"name": "Pole", "shape": "cylinder", "radius": 0.015, "height": "pole_h", "sides": 12, "at": [0, "0.04 + pole_h/2", 0], "color": "#9a9a9a"},
  {"name": "Shade", "shape": "lathe", "points": [[0, 0], [0.24, 0], [0.15, 0.3], [0, 0.3]], "sides": 24, "at": [0, "height - 0.15", 0], "color": "#efe3c6"}]})J"},
        {"bench", "A bench: a seat, a back and four legs.", R"J({
 "name": "Bench", "kind": "bench",
 "params": {"length": {"default": 1.5, "min": 0.8, "max": 3.0, "vary": 0.1}, "seat_h": {"default": 0.45, "min": 0.35, "max": 0.55}},
 "parts": [
  {"name": "Seat", "shape": "box", "size": ["length", 0.05, 0.4], "at": [0, "seat_h", 0], "color": "#8b5a2b"},
  {"name": "Back", "shape": "box", "size": ["length", 0.4, 0.04], "at": [0, "seat_h + 0.225", -0.18], "color": "#8b5a2b"},
  {"name": "Leg", "repeat": 4, "shape": "box", "size": [0.06, "seat_h - 0.025", 0.06], "at": ["(i%2*2-1)*(length/2 - 0.1)", "(seat_h - 0.025)/2", "(floor(i/2)*2-1)*0.15"], "color": "#3a3a3a"}]})J"},
        {"stool", "A stool: a round seat on four legs.", R"J({
 "name": "Stool", "kind": "stool",
 "params": {"height": {"default": 0.7, "min": 0.4, "max": 0.85, "vary": 0.04}},
 "vars": {"leg_h": "height - 0.05"},
 "parts": [
  {"name": "Seat", "shape": "cylinder", "radius": 0.18, "height": 0.05, "sides": 24, "at": [0, "height - 0.025", 0], "color": "#a0703c"},
  {"name": "Leg", "repeat": 4, "shape": "cylinder", "radius": 0.02, "height": "leg_h", "sides": 10, "at": ["(i%2*2-1)*0.11", "leg_h/2", "(floor(i/2)*2-1)*0.11"], "color": "#6b4a2a"}]})J"},
        {"bottle", "A bottle turned on a lathe.", R"J({
 "name": "Bottle", "kind": "bottle",
 "params": {"height": {"default": 0.28, "min": 0.12, "max": 0.45, "vary": 0.03}, "radius": {"default": 0.035, "min": 0.02, "max": 0.07}},
 "parts": [
  {"name": "Bottle", "shape": "lathe", "points": [[0, 0], ["radius", 0], ["radius", "height*0.64"], [0.012, "height*0.86"], [0.012, "height"], [0, "height"]], "sides": 20, "at": [0, "height/2", 0], "color": "#2e6b3a"}]})J"},
        {"mug", "A mug: a round body and a handle.", R"J({
 "name": "Mug", "kind": "mug",
 "parts": [
  {"name": "Body", "shape": "cylinder", "radius": 0.045, "height": 0.10, "sides": 24, "at": [0, 0.05, 0], "color": "#e2e2e2"},
  {"name": "Handle", "shape": "pipe", "points": [[0.04, 0.08, 0], [0.072, 0.077, 0], [0.08, 0.05, 0], [0.072, 0.023, 0], [0.04, 0.02, 0]], "radius": 0.008, "sides": 8, "pivot": "bottom", "at": [0.06, 0.012, 0], "color": "#e2e2e2"}]})J"},
        {"vase", "A vase turned on a lathe.", R"J({
 "name": "Vase", "kind": "vase",
 "params": {"height": {"default": 0.3, "min": 0.15, "max": 0.7, "vary": 0.04}},
 "parts": [
  {"name": "Vase", "shape": "lathe", "points": [[0, 0], [0.06, 0], [0.09, "height*0.27"], [0.07, "height*0.67"], [0.05, "height*0.87"], [0.06, "height"], [0, "height"]], "sides": 24, "at": [0, "height/2", 0], "color": "#2f5d8a"}]})J"},
        {"traffic_cone", "A traffic cone on a square base.", R"J({
 "name": "Traffic cone", "kind": "traffic_cone",
 "parts": [
  {"name": "Base", "shape": "box", "size": [0.36, 0.03, 0.36], "at": [0, 0.015, 0], "color": "#d4520c"},
  {"name": "Cone", "shape": "cone", "radius": 0.14, "height": 0.45, "sides": 20, "at": [0, 0.255, 0], "color": "#ff6a13"}]})J"},
    };
    return k;
}

bool FindBuiltin(const std::string& name, Value& out) {
    const std::string w = WordKey(name);
    for (const Builtin& b : Builtins()) {
        if (WordKey(b.id) != w) continue;
        std::string err;
        return json::Parse(b.text, out, &err);
    }
    return false;
}

} // namespace okay::modeling::recipe
