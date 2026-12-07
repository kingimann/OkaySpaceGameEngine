// The physics core's dynamic AABB tree (engine/src/Physics/Core/DynamicTree.cpp and the Query / RayCast templates of
// DynamicTree.hpp, okay::phys::DynamicTree) against its OkayScript port (okayscript/engine/physics/dynamic_tree.okay,
// through dynamic_tree_c.okay, compiled with `okayscript build --emit obj` and linked here). Both sides get the same
// random sequences of calls on 300 trees (margins 0 to 1, displacement scales 0 to 3): adds of boxes (scattered,
// clustered, flat, zero-sized, huge, copies of a leaf's box and boxes inside one, so costs and gains tie), removes (of
// live leaves, and of ids that are free, inner nodes, -1 or past the end, which the C++ ignores), and moves (small ones
// that stay in the fat box, big ones that re-insert, in every direction). After every call the answer, the leaf and
// node counts, the root and the height must be the same; every 8 calls also the area ratio's bits, Validate, every live
// leaf's fat box bits and user value, and the leaves a box query and a ray cast visit, in order, with the same clip
// distances (the callbacks keep, shorten or stop the search). With OKAY_INTEROP_TIMING=1 it also times both sides. Our
// own code.
#include "c_abi.hpp"

#include "../../../engine/src/Physics/Core/DynamicTree.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <vector>

using okay::phys::Aabb;
using okay::phys::DynamicTree;
using okay::phys::V3;

extern "C" {
OKAY_C uint64_t okay_phys_tree_create(float margin, float displacementScale);
OKAY_C void okay_phys_tree_destroy(uint64_t h);
OKAY_C int32_t okay_phys_tree_add(uint64_t h, Aabb tight, uint64_t user);
OKAY_C void okay_phys_tree_remove(uint64_t h, int32_t proxy);
OKAY_C bool okay_phys_tree_move(uint64_t h, int32_t proxy, Aabb tight, V3 displacement);
OKAY_C void okay_phys_tree_fat(uint64_t h, int32_t proxy, Aabb* out);
OKAY_C uint64_t okay_phys_tree_user(uint64_t h, int32_t proxy);
OKAY_C int32_t okay_phys_tree_leaf_count(uint64_t h);
OKAY_C int32_t okay_phys_tree_node_count(uint64_t h);
OKAY_C int32_t okay_phys_tree_root(uint64_t h);
OKAY_C int32_t okay_phys_tree_height(uint64_t h);
OKAY_C float okay_phys_tree_area_ratio(uint64_t h);
OKAY_C bool okay_phys_tree_validate(uint64_t h);
OKAY_C void okay_phys_tree_query(uint64_t h, Aabb box, OKAY_C bool (*visit)(void*, int32_t), void* ctx);
OKAY_C void okay_phys_tree_ray_cast(uint64_t h, V3 o, V3 d, float maxT, V3 grow,
                                    OKAY_C float (*hit)(void*, int32_t, float), void* ctx);
}

namespace {

static_assert(sizeof(Aabb) == 24 && sizeof(V3) == 12, "pmath.okay's Aabb and Vec3 have these layouts");

// What a query or a ray cast saw, and how its callback answers: stop after `stopAfter` leaves (0: never); a ray's clip
// distance is kept, or (mode 1) shortened to 0.7 of it on leaves with an odd id, or (mode 2) cut to -1 on the 5th leaf.
struct Visits {
    std::vector<int32_t> ids;
    std::vector<uint32_t> clips;
    uint32_t stopAfter = 0;
    int mode = 0;
    bool Visit(int32_t p) {
        ids.push_back(p);
        return !(stopAfter != 0 && ids.size() >= stopAfter);
    }
    float Hit(int32_t p, float maxT) {
        ids.push_back(p);
        clips.push_back(Bits(maxT));
        if (mode == 1 && (p & 1)) return maxT * 0.7f;
        if (mode == 2 && ids.size() == 5) return -1.0f;
        return maxT;
    }
};
OKAY_C bool VisitC(void* ctx, int32_t p) { return static_cast<Visits*>(ctx)->Visit(p); }
OKAY_C float HitC(void* ctx, int32_t p, float maxT) { return static_cast<Visits*>(ctx)->Hit(p, maxT); }

bool SameBox(const Aabb& a, const Aabb& b, const char* name, int i) {
    return SameVec3(a.lo, b.lo, name, i) & SameVec3(a.hi, b.hi, name, i);
}

V3 RandV(InputRandom& r, float lo, float hi) { return V3{RandIn(r, lo, hi), RandIn(r, lo, hi), RandIn(r, lo, hi)}; }

Aabb RandomLeafBox(InputRandom& r, const V3& clusterAt) {
    V3 c;
    switch (r.Below(5)) {
    case 0: c = clusterAt + RandV(r, -2.0f, 2.0f); break;
    case 1: c = RandV(r, -500.0f, 500.0f); break;
    default: c = RandV(r, -50.0f, 50.0f);
    }
    V3 h;
    switch (r.Below(8)) {
    case 0: h = V3{0, 0, 0}; break;                                       // a point
    case 1: h = V3{RandIn(r, 0, 5), 0.0f, RandIn(r, 0, 5)}; break;        // flat
    case 2: h = RandV(r, 20.0f, 200.0f); break;                           // huge
    default: h = RandV(r, 0.01f, 3.0f);
    }
    return Aabb{c - h, c + h};
}

int CompareTrees() {
    int bad = 0, steps = 0, queries = 0, rays = 0, leavesSeen = 0, reinserted = 0, boxesSeen = 0;
    for (int t = 0; t < 300; ++t) {
        InputRandom r(0x7ee5eedULL + uint64_t(t) * 7919u);
        DynamicTree c;
        switch (t % 3) {
        case 0: c.margin = 0.0f; c.displacementScale = 0.0f; break;
        case 1: c.margin = 0.1f; c.displacementScale = 2.0f; break;
        default: c.margin = RandIn(r, 0.0f, 1.0f); c.displacementScale = RandIn(r, 0.0f, 3.0f);
        }
        const uint64_t o = okay_phys_tree_create(c.margin, c.displacementScale);
        std::vector<int32_t> live;
        std::vector<Aabb> tight;   // per proxy id
        const V3 cluster = RandV(r, -40.0f, 40.0f);
        const int ops = 100 + int(r.Below(400));
        for (int s = 0; s < ops; ++s, ++steps) {
            const uint32_t pick = r.Below(10);
            if (live.empty() || pick < 4) {
                Aabb b = RandomLeafBox(r, cluster);
                if (!live.empty() && r.Below(4) == 0) {   // a copy of a leaf's box, or one inside it: equal costs and gains
                    b = tight[(size_t)live[r.Below(uint32_t(live.size()))]];
                    if (r.Below(2)) { const V3 in = (b.hi - b.lo) * RandIn(r, 0.0f, 0.4f); b.lo += in; b.hi -= in; }
                }
                const uint64_t user = r.Next();
                const int pc = c.Create(b, user);
                const int po = okay_phys_tree_add(o, b, user);
                if (!SameIntShown(pc, po, "add", steps)) ++bad;
                if ((size_t)pc >= tight.size()) tight.resize((size_t)pc + 1);
                tight[(size_t)pc] = b;
                live.push_back(pc);
            } else if (pick < 6) {
                int32_t p;
                const uint32_t how = r.Below(8);
                if (how == 0) p = -1;
                else if (how == 1) p = c.NodeCount() + 5;
                else if (how == 2) p = int32_t(r.Below(uint32_t(tight.size() + 3)));   // maybe free or inner
                else {
                    const size_t k = r.Below(uint32_t(live.size()));
                    p = live[k];
                }
                c.Destroy(p);
                okay_phys_tree_remove(o, p);
                for (size_t k = 0; k < live.size(); ++k)
                    if (live[k] == p) { live.erase(live.begin() + long(k)); break; }
            } else {
                const int32_t p = live[r.Below(uint32_t(live.size()))];
                const float reach = r.Below(3) == 0 ? 0.05f : (r.Below(2) ? 1.0f : 30.0f);
                const V3 d = RandV(r, -reach, reach);
                Aabb b = tight[(size_t)p];
                b.lo += d;
                b.hi += d;
                if (r.Below(6) == 0) { b.hi += RandV(r, 0.0f, 2.0f); }   // it grew too
                tight[(size_t)p] = b;
                const bool mc = c.Move(p, b, d);
                const bool mo = okay_phys_tree_move(o, p, b, d);
                if (!SameIntShown(mc, mo, "move", steps)) ++bad;
                reinserted += mc;
            }
            bool ok = SameIntShown(c.LeafCount(), okay_phys_tree_leaf_count(o), "leaf count", steps);
            ok = SameIntShown(c.NodeCount(), okay_phys_tree_node_count(o), "node count", steps) && ok;
            ok = SameIntShown(c.Root(), okay_phys_tree_root(o), "root", steps) && ok;
            ok = SameIntShown(c.Height(), okay_phys_tree_height(o), "height", steps) && ok;
            if (!ok) ++bad;
            if (s % 8 != 7) continue;
            ok = SameBits(c.AreaRatio(), okay_phys_tree_area_ratio(o), "area ratio", steps);
            ok = SameIntShown(c.Validate(), okay_phys_tree_validate(o), "validate", steps) && ok;
            if (!c.Validate()) { std::printf("  the C++ tree is broken at step %d\n", steps); ok = false; }
            for (int32_t p : live) {
                Aabb fo;
                okay_phys_tree_fat(o, p, &fo);
                ok = SameBox(c.FatAabb(p), fo, "fat box", steps) && ok;
                ok = SameIntShown((long long)c.User(p), (long long)okay_phys_tree_user(o, p), "user", steps) && ok;
                ++boxesSeen;
            }
            for (int q = 0; q < 3; ++q, ++queries) {
                Aabb box = RandomLeafBox(r, cluster);
                if (q == 2) box = Aabb{V3{-1e9f, -1e9f, -1e9f}, V3{1e9f, 1e9f, 1e9f}};   // every leaf, in walk order
                Visits vc, vo;
                vc.stopAfter = vo.stopAfter = r.Below(3) == 0 ? 1 + r.Below(4) : 0;
                c.Query(box, [&](int p) { return vc.Visit(p); });
                okay_phys_tree_query(o, box, VisitC, &vo);
                leavesSeen += int(vc.ids.size());
                if (vc.ids != vo.ids) {
                    std::printf("  query #%d: C++ %zu leaves, OkayScript %zu (or another order)\n", queries,
                                vc.ids.size(), vo.ids.size());
                    ok = false;
                }
            }
            for (int q = 0; q < 3; ++q, ++rays) {
                const V3 from = RandV(r, -60.0f, 60.0f);
                V3 d = RandV(r, -1.0f, 1.0f);
                if (r.Below(4) == 0) d[(int)r.Below(3)] = 0.0f;   // along a plane: the zero-direction branch
                if (r.Below(8) == 0) d = V3{0, r.Below(2) ? -0.0f : 0.0f, 0};
                const float maxT = r.Below(5) == 0 ? 1e30f : RandIn(r, 0.0f, 200.0f);
                const V3 grow = r.Below(2) ? V3{} : RandV(r, 0.0f, 1.5f);
                Visits vc, vo;
                vc.mode = vo.mode = int(r.Below(3));
                c.RayCast(from, d, maxT, [&](int p, float mt) { return vc.Hit(p, mt); }, grow);
                okay_phys_tree_ray_cast(o, from, d, maxT, grow, HitC, &vo);
                if (vc.ids != vo.ids || vc.clips != vo.clips) {
                    std::printf("  ray #%d: C++ %zu leaves, OkayScript %zu (or other leaves or clips)\n", rays,
                                vc.ids.size(), vo.ids.size());
                    ok = false;
                }
            }
            if (!ok) ++bad;
        }
        okay_phys_tree_destroy(o);
    }
    ReportCount("tree calls", steps, bad);
    std::printf("queries: %d, leaves visited: %d; rays: %d; fat boxes compared: %d; moves that re-inserted: %d\n",
                queries, leavesSeen, rays, boxesSeen, reinserted);
    return bad;
}

void Timing() {
    if (!TimingWanted()) return;
    InputRandom r(42);
    const int n = 4000;
    std::vector<Aabb> boxes;
    std::vector<V3> moves;
    for (int i = 0; i < n; ++i) {   // a scene of bodies: 0.2 to 2 m across over 200 m
        const V3 c = RandV(r, -100.0f, 100.0f), h = RandV(r, 0.1f, 1.0f);
        boxes.push_back(Aabb{c - h, c + h});
    }
    for (int i = 0; i < 4 * n; ++i) moves.push_back(RandV(r, -0.6f, 0.6f));
    std::vector<Aabb> qs;
    for (int i = 0; i < 4 * n; ++i) {
        const V3 c = RandV(r, -100.0f, 100.0f), h = RandV(r, 0.5f, 4.0f);
        qs.push_back(Aabb{c - h, c + h});
    }
    long long sink = 0;
    DynamicTree ct;
    std::vector<Aabb> cb;
    const double ca = BestSeconds([&]() {
        ct = DynamicTree{};
        cb = boxes;
        for (int i = 0; i < n; ++i) ct.Create(cb[(size_t)i], (uint64_t)i);
        for (int i = 0; i < 4 * n; ++i) {
            const int p = i % n;
            cb[(size_t)p].lo += moves[(size_t)i];
            cb[(size_t)p].hi += moves[(size_t)i];
            ct.Move(p, cb[(size_t)p], moves[(size_t)i]);
        }
    });
    const double cq = BestSeconds([&]() {
        for (const Aabb& q : qs) ct.Query(q, [&](int p) { sink += p; return true; });
    });
    uint64_t ot = 0;
    std::vector<Aabb> ob;
    const double oa = BestSeconds([&]() {
        if (ot) okay_phys_tree_destroy(ot);
        ot = okay_phys_tree_create(0.1f, 2.0f);
        ob = boxes;
        for (int i = 0; i < n; ++i) okay_phys_tree_add(ot, ob[(size_t)i], (uint64_t)i);
        for (int i = 0; i < 4 * n; ++i) {
            const int p = i % n;
            ob[(size_t)p].lo += moves[(size_t)i];
            ob[(size_t)p].hi += moves[(size_t)i];
            okay_phys_tree_move(ot, p, ob[(size_t)p], moves[(size_t)i]);
        }
    });
    Visits v;
    const double oq = BestSeconds([&]() {
        for (const Aabb& q : qs) { v.ids.clear(); okay_phys_tree_query(ot, q, VisitC, &v); sink += (long long)v.ids.size(); }
    });
    okay_phys_tree_destroy(ot);
    TimingLine("tree: build 4,000 leaves and move them 16,000 times", ca, oa, 1.0, "run");
    TimingLine("tree: 16,000 box queries", cq, oq, double(qs.size()), "query");
    if (sink == 42) std::fprintf(stderr, "-\n");
}

} // namespace

int main() {
    CompareTrees();
    Timing();
    std::printf(DifferTotal() == 0 ? "identical\n" : "DIFFERENT\n");
    return 0;
}
