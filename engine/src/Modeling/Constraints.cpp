// Constraints.cpp: the part-placement solver (Constraints.hpp). Damped least squares (Levenberg-Marquardt) over each
// free part's move and, for parts that may be resized, a size factor per axis (as a logarithm, so it stays above 0), with
// a forward-difference Jacobian and a small pull toward where the parts stand. Our own code from the general method.
#include "okay/Modeling/Constraints.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

namespace okay::modeling::constraints {

using json::Value;

const char* KindWord(Kind k) {
    switch (k) {
        case Kind::Distance:  return "distance";
        case Kind::Gap:       return "gap";
        case Kind::OnTop:     return "on_top";
        case Kind::Centred:   return "centred";
        case Kind::Symmetric: return "symmetric";
        case Kind::Aligned:   return "aligned";
        case Kind::Equal:     return "equal";
        case Kind::Ratio:     return "ratio";
        case Kind::Height:    return "height";
        default:              return "range";
    }
}

namespace {

std::string Key(const std::string& s) {
    std::string k;
    for (char c : s) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == ' ' || c == '-') c = '_';
        k += c;
    }
    return k;
}
bool KindOf(const std::string& w, Kind& out) {
    static const std::map<std::string, Kind> words = {
        {"distance", Kind::Distance}, {"gap", Kind::Gap}, {"on_top", Kind::OnTop}, {"ontop", Kind::OnTop}, {"on_top_of", Kind::OnTop},
        {"centred", Kind::Centred}, {"centered", Kind::Centred}, {"centred_on", Kind::Centred}, {"symmetric", Kind::Symmetric},
        {"aligned", Kind::Aligned}, {"align", Kind::Aligned}, {"equal", Kind::Equal}, {"equal_size", Kind::Equal}, {"ratio", Kind::Ratio},
        {"proportion", Kind::Ratio}, {"height", Kind::Height}, {"height_above_floor", Kind::Height}, {"range", Kind::Range}, {"within", Kind::Range}};
    const auto it = words.find(Key(w));
    if (it == words.end()) return false;
    out = it->second;
    return true;
}
const char* AxisWord(int a) { return a == 0 ? "x" : a == 1 ? "y" : a == 2 ? "z" : ""; }
std::string Num(double v) { char b[48]; std::snprintf(b, sizeof b, "%.4g", v); return b; }

// A box as the solver moves it.
struct Box { double c[3], h[3]; };
double Lo(const Box& b, int a) { return b.c[a] - b.h[a]; }
double Hi(const Box& b, int a) { return b.c[a] + b.h[a]; }
double SizeOf(const Box& b, int a) { return 2.0 * b.h[a]; }
bool MeasureOf(const std::string& m, int& axis, int& what) {   // what: 0 size, 1 middle, 2 bottom, 3 top
    const std::string k = Key(m);
    if (k == "width") { axis = 0; what = 0; return true; }
    if (k == "height") { axis = 1; what = 0; return true; }
    if (k == "depth") { axis = 2; what = 0; return true; }
    if (k == "x" || k == "y" || k == "z") { axis = k[0] - 'x'; what = 1; return true; }
    if (k == "bottom") { axis = 1; what = 2; return true; }
    if (k == "top") { axis = 1; what = 3; return true; }
    return false;
}
double Measure(const Box& b, int axis, int what) {
    switch (what) {
        case 0: return SizeOf(b, axis);
        case 1: return b.c[axis];
        case 2: return Lo(b, axis);
        default: return Hi(b, axis);
    }
}
double Hinge(double v, double lo, double hi) { return v < lo ? lo - v : (v > hi ? v - hi : 0.0); }

// The rows of one constraint (each is 0 when met).
void Rows(const Constraint& c, const Box& A, const Box* B, std::vector<double>& r) {
    switch (c.kind) {
        case Kind::Distance:
            if (c.axis >= 0) r.push_back(B->c[c.axis] - A.c[c.axis] - c.value);
            else {
                double d2 = 0;
                for (int k = 0; k < 3; ++k) d2 += (B->c[k] - A.c[k]) * (B->c[k] - A.c[k]);
                r.push_back(std::sqrt(d2) - c.value);
            }
            break;
        case Kind::Gap: { const int a = c.axis >= 0 ? c.axis : 0; r.push_back(Lo(*B, a) - Hi(A, a) - c.value); break; }
        case Kind::OnTop:
            r.push_back(Lo(A, 1) - Hi(*B, 1) - c.value);
            for (int a : {0, 2}) r.push_back(Hinge(A.c[a], Lo(*B, a), Hi(*B, a)));
            break;
        case Kind::Centred:
            if (c.axis >= 0) r.push_back(A.c[c.axis] - B->c[c.axis]);
            else { r.push_back(A.c[0] - B->c[0]); r.push_back(A.c[2] - B->c[2]); }
            break;
        case Kind::Symmetric: {
            const int a = c.axis >= 0 ? c.axis : 0;
            r.push_back(A.c[a] + B->c[a] - 2.0 * c.value);
            for (int k = 0; k < 3; ++k) if (k != a) r.push_back(A.c[k] - B->c[k]);
            break;
        }
        case Kind::Aligned: {
            const int a = c.axis >= 0 ? c.axis : 1;
            const std::string s = Key(c.side);
            if (s == "max" || s == "top") r.push_back(Hi(A, a) - Hi(*B, a));
            else if (s == "centre" || s == "center" || s == "middle") r.push_back(A.c[a] - B->c[a]);
            else r.push_back(Lo(A, a) - Lo(*B, a));
            break;
        }
        case Kind::Equal:
            if (c.axis >= 0) r.push_back(SizeOf(A, c.axis) - SizeOf(*B, c.axis));
            else for (int k = 0; k < 3; ++k) r.push_back(SizeOf(A, k) - SizeOf(*B, k));
            break;
        case Kind::Ratio: {
            const int a = c.axis >= 0 ? c.axis : 1, b = c.axisB >= 0 ? c.axisB : a;
            r.push_back(SizeOf(A, a) - c.value * SizeOf(*B, b));
            break;
        }
        case Kind::Height: r.push_back(Lo(A, 1) - c.value); break;
        case Kind::Range: {
            int axis = 1, what = 1;
            MeasureOf(c.measure, axis, what);
            r.push_back(Hinge(Measure(A, axis, what), c.lo, c.hi));
            break;
        }
    }
}

std::string Describe(const Constraint& c, const Box& A, const Box* B) {
    const std::string ab = "'" + c.a + "'" + (B ? " and '" + c.b + "'" : std::string());
    switch (c.kind) {
        case Kind::Distance: return ab + " should be " + Num(c.value) + " apart" + (c.axis >= 0 ? std::string(" along ") + AxisWord(c.axis) : "");
        case Kind::Gap: return ab + " should leave a gap of " + Num(c.value) + " along " + AxisWord(c.axis >= 0 ? c.axis : 0) + "; it is " + Num(Lo(*B, c.axis >= 0 ? c.axis : 0) - Hi(A, c.axis >= 0 ? c.axis : 0));
        case Kind::OnTop: return "'" + c.a + "' should sit on top of '" + c.b + "' (its bottom at " + Num(Hi(*B, 1) + c.value) + ", over it); its bottom is at " + Num(Lo(A, 1));
        case Kind::Centred: return "'" + c.a + "' should be centred on '" + c.b + "'";
        case Kind::Symmetric: return ab + " should mirror each other across " + AxisWord(c.axis >= 0 ? c.axis : 0) + " = " + Num(c.value);
        case Kind::Aligned: return ab + " should line up (" + c.side + " along " + AxisWord(c.axis >= 0 ? c.axis : 1) + ")";
        case Kind::Equal: return ab + " should be the same size";
        case Kind::Ratio: { const int a = c.axis >= 0 ? c.axis : 1, b = c.axisB >= 0 ? c.axisB : a; return "'" + c.a + "' should be " + Num(c.value) + " times '" + c.b + "' along " + AxisWord(a) + "; it is " + Num(SizeOf(*B, b) > 0 ? SizeOf(A, a) / SizeOf(*B, b) : 0) + " times"; }
        case Kind::Height: return "'" + c.a + "' should stand " + Num(c.value) + " above the floor; its bottom is at " + Num(Lo(A, 1));
        default: {
            int axis = 1, what = 1;
            MeasureOf(c.measure, axis, what);
            return "'" + c.a + "' " + c.measure + " should be from " + Num(c.lo) + " to " + Num(c.hi) + "; it is " + Num(Measure(A, axis, what));
        }
    }
}

// Solve the small dense system M x = v (M square) by Gaussian elimination with partial pivoting. False when singular.
bool SolveDense(std::vector<double> M, std::vector<double> v, int n, std::vector<double>& x) {
    for (int col = 0; col < n; ++col) {
        int piv = col;
        for (int r = col + 1; r < n; ++r) if (std::fabs(M[(std::size_t)r * n + col]) > std::fabs(M[(std::size_t)piv * n + col])) piv = r;
        if (std::fabs(M[(std::size_t)piv * n + col]) < 1e-300) return false;
        if (piv != col) { for (int k = 0; k < n; ++k) std::swap(M[(std::size_t)col * n + k], M[(std::size_t)piv * n + k]); std::swap(v[(std::size_t)col], v[(std::size_t)piv]); }
        for (int r = col + 1; r < n; ++r) {
            const double f = M[(std::size_t)r * n + col] / M[(std::size_t)col * n + col];
            if (f == 0) continue;
            for (int k = col; k < n; ++k) M[(std::size_t)r * n + k] -= f * M[(std::size_t)col * n + k];
            v[(std::size_t)r] -= f * v[(std::size_t)col];
        }
    }
    x.assign((std::size_t)n, 0.0);
    for (int r = n - 1; r >= 0; --r) {
        double s = v[(std::size_t)r];
        for (int k = r + 1; k < n; ++k) s -= M[(std::size_t)r * n + k] * x[(std::size_t)k];
        x[(std::size_t)r] = s / M[(std::size_t)r * n + r];
    }
    for (double d : x) if (!std::isfinite(d)) return false;
    return true;
}

// The rank of an m x n matrix (rows of J), by elimination with a relative tolerance.
int Rank(std::vector<double> J, int m, int n) {
    double big = 0;
    for (double d : J) big = std::max(big, std::fabs(d));
    const double tol = std::max(1e-12, big * 1e-7);
    int rank = 0;
    for (int col = 0; col < n && rank < m; ++col) {
        int piv = -1;
        double best = tol;
        for (int r = rank; r < m; ++r) if (std::fabs(J[(std::size_t)r * n + col]) > best) { best = std::fabs(J[(std::size_t)r * n + col]); piv = r; }
        if (piv < 0) continue;
        for (int k = 0; k < n; ++k) std::swap(J[(std::size_t)rank * n + k], J[(std::size_t)piv * n + k]);
        for (int r = rank + 1; r < m; ++r) {
            const double f = J[(std::size_t)r * n + col] / J[(std::size_t)rank * n + col];
            for (int k = col; k < n; ++k) J[(std::size_t)r * n + k] -= f * J[(std::size_t)rank * n + k];
        }
        ++rank;
    }
    return rank;
}

} // namespace

Report Solve(const std::vector<Item>& items, const std::vector<Constraint>& list, const Options& opt) {
    Report rep;
    std::map<std::string, int> index;
    for (std::size_t i = 0; i < items.size(); ++i) index.emplace(items[i].id, (int)i);
    // Check the list first: every part known, every axis and word in range.
    std::vector<std::pair<int, int>> who(list.size(), {-1, -1});
    for (std::size_t k = 0; k < list.size(); ++k) {
        const Constraint& c = list[k];
        auto bad = [&](const std::string& why) { rep.error = "constraint " + std::to_string(k) + " (" + KindWord(c.kind) + "): " + why; rep.errorIndex = (int)k; return rep; };
        const auto ia = index.find(c.a);
        if (ia == index.end()) return bad("there is no part '" + c.a + "'");
        who[k].first = ia->second;
        const bool needsB = c.kind != Kind::Height && c.kind != Kind::Range;
        if (needsB) {
            const auto ib = index.find(c.b);
            if (ib == index.end()) return bad("there is no part '" + c.b + "'");
            if (ib->second == ia->second) return bad("'a' and 'b' are the same part");
            who[k].second = ib->second;
        }
        if (c.axis < -1 || c.axis > 2 || c.axisB < -1 || c.axisB > 2) return bad("the axis is x, y or z");
        if (!std::isfinite(c.value) || !std::isfinite(c.lo) || !std::isfinite(c.hi)) return bad("its numbers must be numbers");
        if (c.kind == Kind::Range) {
            int axis = 0, what = 0;
            if (!MeasureOf(c.measure, axis, what)) return bad("'measure' is width, height, depth, x, y, z, bottom or top");
            if (c.lo > c.hi) return bad("its min is above its max");
        }
        if (c.kind == Kind::Ratio && !(c.value > 0)) return bad("a ratio is above 0");
    }
    // The variables: a move per free part (3), and a log size factor per axis for resizable ones (3).
    const int ni = (int)items.size();
    std::vector<int> moveVar((std::size_t)ni, -1), sizeVar((std::size_t)ni, -1);
    int n = 0;
    double size = 1e-6;
    std::vector<char> isA((std::size_t)ni, 0);
    for (std::size_t k = 0; k < list.size(); ++k) isA[(std::size_t)who[k].first] = 1;
    for (int i = 0; i < ni; ++i) {
        const Item& it = items[(std::size_t)i];
        for (int a = 0; a < 3; ++a) size = std::max(size, (double)((&it.hi.x)[a] - (&it.lo.x)[a]));
        if (it.fixed || (opt.holdReferences && !isA[(std::size_t)i])) continue;
        moveVar[(std::size_t)i] = n; n += 3;
        if (it.resizable) { sizeVar[(std::size_t)i] = n; n += 3; }
    }
    std::vector<Box> base((std::size_t)ni);
    for (int i = 0; i < ni; ++i)
        for (int a = 0; a < 3; ++a) {
            const double lo = (&items[(std::size_t)i].lo.x)[a], hi = (&items[(std::size_t)i].hi.x)[a];
            base[(std::size_t)i].c[a] = 0.5 * (lo + hi);
            base[(std::size_t)i].h[a] = 0.5 * std::max(0.0, hi - lo);
        }
    auto boxes = [&](const std::vector<double>& x) {
        std::vector<Box> b = base;
        for (int i = 0; i < ni; ++i) {
            if (moveVar[(std::size_t)i] >= 0) for (int a = 0; a < 3; ++a) b[(std::size_t)i].c[a] += x[(std::size_t)moveVar[(std::size_t)i] + a];
            if (sizeVar[(std::size_t)i] >= 0) for (int a = 0; a < 3; ++a) b[(std::size_t)i].h[a] *= std::exp(x[(std::size_t)sizeVar[(std::size_t)i] + a]);
        }
        return b;
    };
    // Rows of every constraint, and how many each has.
    std::vector<int> rowCount(list.size(), 0);
    auto residual = [&](const std::vector<double>& x, std::vector<double>& r) {
        r.clear();
        const std::vector<Box> b = boxes(x);
        for (std::size_t k = 0; k < list.size(); ++k) {
            const std::size_t before = r.size();
            Rows(list[k], b[(std::size_t)who[k].first], who[k].second >= 0 ? &b[(std::size_t)who[k].second] : nullptr, r);
            rowCount[k] = (int)(r.size() - before);
        }
    };
    // A pull toward the start, small against the constraints: moves in units, size factors scaled to the model's size.
    const double pull = 1e-4;
    std::vector<double> x((std::size_t)n, 0.0), r;
    auto cost = [&](const std::vector<double>& at) {
        residual(at, r);
        double f = 0;
        for (double v : r) f += v * v;
        for (int j = 0; j < n; ++j) f += pull * pull * at[(std::size_t)j] * at[(std::size_t)j];
        return f;
    };
    double f = cost(x);
    double lambda = 1e-3;
    const double goal = opt.tolerance * opt.tolerance * 1e-4;
    std::vector<double> J, r0;
    for (int round = 0; round < opt.maxRounds && n > 0; ++round) {
        rep.rounds = round + 1;
        residual(x, r0);
        const int m = (int)r0.size();
        double rr = 0;
        for (double v : r0) rr += v * v;
        if (rr <= goal) break;
        // Forward differences.
        J.assign((std::size_t)m * n, 0.0);
        std::vector<double> xs = x, rs;
        for (int j = 0; j < n; ++j) {
            const double h = 1e-7 * std::max(1.0, size) + 1e-9;
            xs[(std::size_t)j] = x[(std::size_t)j] + h;
            residual(xs, rs);
            for (int i = 0; i < m; ++i) J[(std::size_t)i * n + j] = (rs[(std::size_t)i] - r0[(std::size_t)i]) / h;
            xs[(std::size_t)j] = x[(std::size_t)j];
        }
        // Normal equations with the pull: (J'J + pull^2 I + lambda diag) dx = -(J'r + pull^2 x).
        std::vector<double> A((std::size_t)n * n, 0.0), g((std::size_t)n, 0.0);
        for (int i = 0; i < m; ++i)
            for (int a = 0; a < n; ++a) {
                const double ja = J[(std::size_t)i * n + a];
                if (ja == 0) continue;
                g[(std::size_t)a] += ja * r0[(std::size_t)i];
                for (int b2 = 0; b2 < n; ++b2) A[(std::size_t)a * n + b2] += ja * J[(std::size_t)i * n + b2];
            }
        for (int a = 0; a < n; ++a) { A[(std::size_t)a * n + a] += pull * pull; g[(std::size_t)a] += pull * pull * x[(std::size_t)a]; }
        bool better = false;
        for (int tries = 0; tries < 12; ++tries) {
            std::vector<double> M = A, dx;
            for (int a = 0; a < n; ++a) M[(std::size_t)a * n + a] += lambda * (A[(std::size_t)a * n + a] + 1e-12);
            std::vector<double> rhs((std::size_t)n);
            for (int a = 0; a < n; ++a) rhs[(std::size_t)a] = -g[(std::size_t)a];
            if (!SolveDense(M, rhs, n, dx)) { lambda *= 10; continue; }
            std::vector<double> xn = x;
            for (int a = 0; a < n; ++a) xn[(std::size_t)a] += dx[(std::size_t)a];
            const double fn = cost(xn);
            if (fn < f) { x = xn; f = fn; lambda = std::max(1e-12, lambda / 3); better = true; break; }
            lambda *= 4;
        }
        if (!better) break;
    }
    // The answer: where each part goes, and which constraints are met.
    const std::vector<Box> b = boxes(x);
    residual(x, r);
    for (int i = 0; i < ni; ++i) {
        Placement p;
        p.id = items[(std::size_t)i].id;
        for (int a = 0; a < 3; ++a) {
            (&p.move.x)[a] = (float)(b[(std::size_t)i].c[a] - base[(std::size_t)i].c[a]);
            (&p.scale.x)[a] = base[(std::size_t)i].h[a] > 0 ? (float)(b[(std::size_t)i].h[a] / base[(std::size_t)i].h[a]) : 1.0f;
            (&p.lo.x)[a] = (float)Lo(b[(std::size_t)i], a);
            (&p.hi.x)[a] = (float)Hi(b[(std::size_t)i], a);
        }
        rep.placed.push_back(p);
    }
    std::size_t row = 0;
    for (std::size_t k = 0; k < list.size(); ++k) {
        double off = 0;
        for (int q = 0; q < rowCount[k]; ++q) off += r[row + (std::size_t)q] * r[row + (std::size_t)q];
        row += (std::size_t)rowCount[k];
        off = std::sqrt(off);
        rep.worst = std::max(rep.worst, off);
        if (off > opt.tolerance) {
            Unmet u;
            u.index = (int)k; u.kind = KindWord(list[k].kind); u.a = list[k].a; u.b = list[k].b; u.label = list[k].label; u.off = off;
            u.text = Describe(list[k], b[(std::size_t)who[k].first], who[k].second >= 0 ? &b[(std::size_t)who[k].second] : nullptr) + " (off by " + Num(off) + ")";
            rep.unmet.push_back(u);
        }
    }
    // Free directions: variables minus the rank of the constraints' rows that hold something now.
    if (n > 0) {
        residual(x, r0);
        const int m = (int)r0.size();
        J.assign((std::size_t)m * n, 0.0);
        std::vector<double> xs = x, rs;
        for (int j = 0; j < n; ++j) {
            const double h = 1e-6 * std::max(1.0, size);
            xs[(std::size_t)j] = x[(std::size_t)j] + h;
            residual(xs, rs);
            std::vector<double> rm;
            xs[(std::size_t)j] = x[(std::size_t)j] - h;
            residual(xs, rm);
            for (int i = 0; i < m; ++i) J[(std::size_t)i * n + j] = (rs[(std::size_t)i] - rm[(std::size_t)i]) / (2 * h);
            xs[(std::size_t)j] = x[(std::size_t)j];
        }
        rep.freeDirections = n - Rank(J, m, n);
    }
    rep.ok = rep.unmet.empty();
    return rep;
}

Value Report::Json() const {
    auto v3 = [](const Vec3& v) { return Value::Arr().Push(Value::Num(std::round(v.x * 1e4) / 1e4)).Push(Value::Num(std::round(v.y * 1e4) / 1e4)).Push(Value::Num(std::round(v.z * 1e4) / 1e4)); };
    Value o = Value::Obj().Set("ok", Value::Boolean(ok));
    if (!error.empty()) return o.Set("error", Value::Str(error)).Set("index", Value::Num(errorIndex));
    o.Set("worst", Value::Num(std::round(worst * 1e6) / 1e6)).Set("freeDirections", Value::Num(freeDirections)).Set("rounds", Value::Num(rounds));
    Value moved = Value::Arr();
    for (const Placement& p : placed) {
        if (p.move.SqrMagnitude() < 1e-14f && std::fabs(p.scale.x - 1) < 1e-6f && std::fabs(p.scale.y - 1) < 1e-6f && std::fabs(p.scale.z - 1) < 1e-6f) continue;
        Value row = Value::Obj().Set("id", Value::Str(p.id)).Set("move", v3(p.move));
        if (std::fabs(p.scale.x - 1) > 1e-6f || std::fabs(p.scale.y - 1) > 1e-6f || std::fabs(p.scale.z - 1) > 1e-6f) row.Set("scale", v3(p.scale));
        moved.Push(std::move(row));
    }
    o.Set("moved", std::move(moved));
    Value un = Value::Arr();
    for (const Unmet& u : unmet) {
        Value row = Value::Obj().Set("index", Value::Num(u.index)).Set("kind", Value::Str(u.kind)).Set("a", Value::Str(u.a));
        if (!u.b.empty()) row.Set("b", Value::Str(u.b));
        if (!u.label.empty()) row.Set("label", Value::Str(u.label));
        row.Set("off", Value::Num(std::round(u.off * 1e6) / 1e6)).Set("text", Value::Str(u.text));
        un.Push(std::move(row));
    }
    o.Set("unmet", std::move(un));
    return o;
}

bool Read(const Value& list, std::vector<Constraint>& out, std::string& why, int* where) {
    out.clear();
    if (!list.IsArray()) { why = "constraints are a list of {kind, a, b, ...}"; return false; }
    if (list.array.size() > 256) { why = "at most 256 constraints"; return false; }
    for (std::size_t i = 0; i < list.array.size(); ++i) {
        if (where) *where = (int)i;
        const Value& o = list.array[i];
        if (!o.IsObject()) { why = "each constraint is an object such as {\"kind\": \"on_top\", \"a\": \"cushion\", \"b\": \"seat\"}"; return false; }
        Constraint c;
        const Value* k = o.Get("kind");
        if (!k || !k->IsString() || !KindOf(k->string, c.kind)) { why = "'kind' is one of distance, gap, on_top, centred, symmetric, aligned, equal, ratio, height, range"; return false; }
        auto word = [&](const char* key, std::string& to) { const Value* v = o.Get(key); if (v && v->IsString()) to = v->string; };
        auto num = [&](const char* key, double& to) {
            const Value* v = o.Get(key);
            if (!v) return true;
            if (!v->IsNumber() || !std::isfinite(v->number)) { why = std::string("'") + key + "' is a number"; return false; }
            to = v->number;
            return true;
        };
        auto axis = [&](const char* key, int& to) {
            const Value* v = o.Get(key);
            if (!v) return true;
            const std::string w = v->IsString() ? Key(v->string) : std::string();
            if (w == "x" || w == "y" || w == "z") { to = w[0] - 'x'; return true; }
            why = std::string("'") + key + "' is x, y or z";
            return false;
        };
        word("a", c.a); word("b", c.b); word("side", c.side); word("measure", c.measure); word("label", c.label);
        if (c.a.empty()) { why = "'a' names a part"; return false; }
        if (!num("value", c.value) || !num("min", c.lo) || !num("max", c.hi) || !axis("axis", c.axis) || !axis("axis_b", c.axisB)) return false;
        if (c.kind == Kind::Range && !o.Get("min")) c.lo = -1e30;
        if (c.kind == Kind::Range && !o.Get("max")) c.hi = 1e30;
        if (c.kind == Kind::Ratio && !o.Get("value")) { why = "a ratio needs its 'value' (a's size over b's)"; return false; }
        out.push_back(c);
    }
    if (where) *where = -1;
    return true;
}

Value ToJson(const Constraint& c) {
    Value o = Value::Obj().Set("kind", Value::Str(KindWord(c.kind))).Set("a", Value::Str(c.a));
    if (!c.b.empty()) o.Set("b", Value::Str(c.b));
    if (c.axis >= 0) o.Set("axis", Value::Str(AxisWord(c.axis)));
    if (c.axisB >= 0) o.Set("axis_b", Value::Str(AxisWord(c.axisB)));
    if (c.value != 0 || c.kind == Kind::Ratio) o.Set("value", Value::Num(c.value));
    if (c.kind == Kind::Range) {
        if (c.lo > -1e29) o.Set("min", Value::Num(c.lo));
        if (c.hi < 1e29) o.Set("max", Value::Num(c.hi));
        o.Set("measure", Value::Str(c.measure));
    }
    if (c.kind == Kind::Aligned) o.Set("side", Value::Str(c.side));
    if (!c.label.empty()) o.Set("label", Value::Str(c.label));
    return o;
}

} // namespace okay::modeling::constraints
