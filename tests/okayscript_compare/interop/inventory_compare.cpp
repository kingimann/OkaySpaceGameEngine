// The inventory rules (engine/include/okay/Inventory/InventoryLogic.hpp: the C++ that okay::Inventory and
// okay::InventoryOps run) against their OkayScript port (okayscript/engine/gameplay/inventory.okay, compiled with
// `okayscript build --emit obj` and linked here). Both run on the same random bags: plain slots whose items and
// instance data are small numbers, with random item definitions (stack size, weight, a definition or none, display
// name order) and random instance data (none, a unique id, durability, custom values, a NaN durability that equals
// nothing). Every operation is checked for the same result, the same bags afterwards (slot for slot), and the same
// events (how often NotifyChanged and NotifyFull fired, and what NotifyFull said). Inputs include full bags, weight
// limits, overflowing stacks near INT_MAX, zero and negative counts and amounts, bad slot numbers and moves inside one
// bag. With OKAY_INTEROP_TIMING=1 it also times both sides (to standard error). Our own code.
#include "c_abi.hpp"
#include "okay/Inventory/InventoryLogic.hpp"

#include "compare_util.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

namespace il = okay::invlogic;

// ---- The C side (laid out as inventory.okay's structs) -------------------------------------------------------------
struct OkSlot {
    int32_t item, count, data;
};
struct OkInvState {
    OkSlot* slots;
    int64_t size, room;
    int32_t capacity, maxStack;
    float weightLimit, wornWeight;
    int32_t enforceWeight, changed, fullEvents, lastFullItem, lastFullCount, overflow;
};
struct OkTables {
    int32_t* itemMaxStack;
    float* itemWeight;
    uint8_t* itemHasDef;
    int32_t* nameRank;
    int64_t items;
    uint8_t* dataPlain;
    uint8_t* dataUnique;
    uint8_t* dataStacks;
    int64_t datas;
};
struct OkResult {
    int32_t status, moved, reason, broke;
};
struct OkStack {
    int32_t item, count;
};

extern "C" {
OKAY_C int32_t okay_inv_count(OkInvState* inv, int32_t item);
OKAY_C float okay_inv_total_weight(OkInvState* inv, OkTables* t);
OKAY_C int32_t okay_inv_weight_fit(OkInvState* inv, OkTables* t, int32_t item, int32_t n);
OKAY_C int32_t okay_inv_can_add(OkInvState* inv, OkTables* t, int32_t item, int32_t n);
OKAY_C int32_t okay_inv_add_partial(OkInvState* inv, OkTables* t, int32_t item, int32_t n);
OKAY_C bool okay_inv_add(OkInvState* inv, OkTables* t, int32_t item, int32_t n);
OKAY_C bool okay_inv_remove(OkInvState* inv, int32_t item, int32_t n);
OKAY_C bool okay_inv_exchange(OkInvState* inv, OkTables* t, OkStack* take, int64_t nTake, OkStack* give, int64_t nGive);
OKAY_C OkResult okay_inv_move(OkInvState* src, int32_t si, OkInvState* dst, int32_t di, int32_t amount, int32_t dstSlots,
                              OkTables* t);
OKAY_C OkResult okay_inv_split(OkInvState* inv, int32_t i, int32_t amount, int32_t slots, OkTables* t);
OKAY_C OkResult okay_inv_quick_move(OkInvState* inv, int32_t from, int32_t hotbar, int32_t slots, OkTables* t);
OKAY_C OkResult okay_inv_transfer(OkInvState* from, int32_t i, OkInvState* to, OkTables* t);
OKAY_C int32_t okay_inv_transfer_all(OkInvState* from, OkInvState* to, OkTables* t);
OKAY_C int32_t okay_inv_transfer_matching(OkInvState* from, OkInvState* to, OkTables* t);
OKAY_C bool okay_inv_sort_by_name(OkInvState* inv, OkTables* t);
OKAY_C OkResult okay_inv_drop(OkInvState* inv, int32_t i, int32_t n);
OKAY_C OkResult okay_inv_craft(OkInvState* inv, OkTables* t, OkStack* take, int64_t nTake, OkStack* give, int64_t nGive);
OKAY_C OkResult okay_inv_wear(bool validSlot, bool empty, int32_t count, float* durability, float amount);
OKAY_C OkResult okay_inv_repair(bool validSlot, bool empty, int32_t count, float* durability, float amount, float cap);
OKAY_C int32_t okay_inv_stack_limit(int32_t own, int32_t container);
}

namespace {

// ---- The C++ side: a plain inventory with the members the shared rules ask for ---------------------------------
struct Facts {
    std::vector<int32_t> maxStack, rank;
    std::vector<float> weight;
    std::vector<uint8_t> hasDef, plain, unique, stacks;
};
Facts g;   // the facts of the case being run

struct PSlot {
    int item = 0;
    int count = 0;
    int data = 0;
};
struct PInv {
    using Slot = PSlot;
    std::vector<PSlot> slots;
    int capacity = 20, maxStack = 0;
    float weightLimit = 0.0f, wornWeight = 0.0f;
    bool enforceWeight = false;
    int changed = 0, fullEvents = 0, lastFullItem = 0, lastFullCount = 0;

    // As okay::Inventory has them, on numbers: the same data number means equal instance data.
    static bool Empty(const PSlot& s) { return s.item == 0 || s.count <= 0; }
    static bool Stackable(const PSlot& a, const PSlot& b) { return a.item == b.item && a.data == b.data && g.stacks[a.data]; }
    static bool Unique(const PSlot& s) { return g.unique[s.data] != 0; }
    static bool PlainData(const PSlot& s) { return g.plain[s.data] != 0; }
    static bool NoItem(int item) { return item == 0; }
    static void Fill(PSlot& s, int item, int n) { s.item = item; s.count = n; s.data = 0; }
    bool ItemWeight(int item, float& out) const {
        if (!g.hasDef[item]) return false;
        out = g.weight[item];
        return true;
    }
    long long StackCap(int item) const { return il::StackCapOf(il::StackLimit(g.hasDef[item] ? g.maxStack[item] : 0, maxStack)); }
    void NotifyChanged() { ++changed; }
    void NotifyFull(int item, int n) { ++fullEvents; lastFullItem = item; lastFullCount = n; }
};

// The OkayScript side's copy of a bag: its own slot buffer with room to grow.
struct OkBag {
    std::vector<OkSlot> buf;
    OkInvState st{};
    explicit OkBag(const PInv& p, size_t extra = 8192) : buf(p.slots.size() + extra) {
        for (size_t i = 0; i < p.slots.size(); ++i) buf[i] = OkSlot{p.slots[i].item, p.slots[i].count, p.slots[i].data};
        st.slots = buf.data();
        st.size = int64_t(p.slots.size());
        st.room = int64_t(buf.size());
        st.capacity = p.capacity;
        st.maxStack = p.maxStack;
        st.weightLimit = p.weightLimit;
        st.wornWeight = p.wornWeight;
        st.enforceWeight = p.enforceWeight ? 1 : 0;
    }
    OkBag(const OkBag&) = delete;   // st.slots points into buf
    OkBag& operator=(const OkBag&) = delete;
};
struct OkFacts {
    OkTables t{};
    explicit OkFacts(Facts& f) {
        t.itemMaxStack = f.maxStack.data();
        t.itemWeight = f.weight.data();
        t.itemHasDef = f.hasDef.data();
        t.nameRank = f.rank.data();
        t.items = int64_t(f.maxStack.size());
        t.dataPlain = f.plain.data();
        t.dataUnique = f.unique.data();
        t.dataStacks = f.stacks.data();
        t.datas = int64_t(f.plain.size());
    }
};

// ---- Random inputs ----------------------------------------------------------------------------------------------
InputRandom rnd(0x1A2B3C4D5E6F7788ULL);

int Pick(std::initializer_list<int> v) { return *(v.begin() + rnd.Below(uint32_t(v.size()))); }
float PickF(std::initializer_list<float> v) { return *(v.begin() + rnd.Below(uint32_t(v.size()))); }

void MakeFacts() {
    const int items = 2 + int(rnd.Below(7));   // item 0 is "no item"
    g = Facts{};
    for (int i = 0; i < items; ++i) {
        g.maxStack.push_back(Pick({0, 0, 1, 5, 10, 16, 64, 999, -3}));
        g.weight.push_back(PickF({0.0f, 0.5f, 1.0f, 2.5f, 10.0f, 0.1f, 0.3f, -1.0f}));
        g.hasDef.push_back(i == 0 ? 0 : (rnd.Below(8) != 0));
        g.rank.push_back(int(rnd.Below(4)));
    }
    // data 0: none (plain, stacks). Others: a unique id, durability, custom values, a NaN durability.
    g.plain.push_back(1); g.unique.push_back(0); g.stacks.push_back(1);
    const int datas = 1 + int(rnd.Below(4));
    for (int d = 1; d < datas; ++d) {
        switch (rnd.Below(4)) {
        case 0: g.plain.push_back(0); g.unique.push_back(1); g.stacks.push_back(0); break;   // uid
        case 1: g.plain.push_back(0); g.unique.push_back(0); g.stacks.push_back(1); break;   // durability / values
        case 2: g.plain.push_back(0); g.unique.push_back(0); g.stacks.push_back(0); break;   // NaN durability
        default: g.plain.push_back(0); g.unique.push_back(1); g.stacks.push_back(0); break;
        }
    }
}
int RandItem() { return int(rnd.Below(uint32_t(g.maxStack.size()))); }
int RandData() { return rnd.Below(3) == 0 ? int(rnd.Below(uint32_t(g.plain.size()))) : 0; }
int RandCount() {
    switch (rnd.Below(10)) {
    case 0: return 0;
    case 1: return -int(rnd.Below(5)) - 1;
    case 2: return 2147483647 - int(rnd.Below(40));
    case 3: return 1;
    default: return 1 + int(rnd.Below(80));
    }
}
PInv MakeBag() {
    PInv p;
    const int n = int(rnd.Below(14));
    for (int i = 0; i < n; ++i) {
        PSlot s;
        if (rnd.Below(5) != 0) { s.item = RandItem(); s.count = RandCount(); s.data = RandData(); }
        p.slots.push_back(s);
    }
    p.capacity = Pick({0, 1, 2, 4, 6, 8, 10, 12, 16, 20, -1});
    p.maxStack = Pick({0, 0, 5, 16, 99, -2});
    p.enforceWeight = rnd.Below(3) == 0;
    p.weightLimit = PickF({0.0f, 5.0f, 50.0f, 500.0f, 12.5f, -1.0f});
    p.wornWeight = PickF({0.0f, 0.0f, 1.5f, -0.0f, 3.0f});
    return p;
}
int RandIndex(int size) {
    switch (rnd.Below(10)) {
    case 0: return -1 - int(rnd.Below(3));
    case 1: return size + int(rnd.Below(4));
    case 2: return int(rnd.Below(5000));
    default: return size > 0 ? int(rnd.Below(uint32_t(size))) : 0;
    }
}
int RandAmount() { return Pick({0, 0, 0, 1, 2, 3, 5, 10, 50, -1, 2147483647}); }

// ---- Comparing ------------------------------------------------------------------------------------------------------
int shown = 0;
void Show(const char* what, int i, const char* detail) {
    if (shown++ < 10) std::printf("  %s #%d: %s\n", what, i, detail);
}
bool SameBag(const PInv& p, const OkBag& o, const char* what, int i) {
    char msg[160];
    if (o.st.overflow) { Show(what, i, "the OkayScript bag ran out of buffer room"); return false; }
    if (int64_t(p.slots.size()) != o.st.size) {
        std::snprintf(msg, sizeof msg, "size C++ %zu, OkayScript %lld", p.slots.size(), (long long)o.st.size);
        Show(what, i, msg);
        return false;
    }
    for (size_t k = 0; k < p.slots.size(); ++k) {
        const PSlot& a = p.slots[k];
        const OkSlot& b = o.buf[k];
        if (a.item != b.item || a.count != b.count || a.data != b.data) {
            std::snprintf(msg, sizeof msg, "slot %zu: C++ {%d,%d,%d}, OkayScript {%d,%d,%d}", k, a.item, a.count, a.data,
                          b.item, b.count, b.data);
            Show(what, i, msg);
            return false;
        }
    }
    if (p.changed != o.st.changed || p.fullEvents != o.st.fullEvents || p.lastFullItem != o.st.lastFullItem ||
        p.lastFullCount != o.st.lastFullCount) {
        std::snprintf(msg, sizeof msg, "events C++ %d/%d/%d/%d, OkayScript %d/%d/%d/%d", p.changed, p.fullEvents,
                      p.lastFullItem, p.lastFullCount, o.st.changed, o.st.fullEvents, o.st.lastFullItem,
                      o.st.lastFullCount);
        Show(what, i, msg);
        return false;
    }
    return true;
}
bool SameResult(const il::Result& a, const OkResult& b, const char* what, int i) {
    if (a.status == b.status && a.moved == b.moved && a.reason == b.reason && a.broke == b.broke) return true;
    char msg[160];
    std::snprintf(msg, sizeof msg, "result C++ %d/%d/%s, OkayScript %d/%d/%s", a.status, a.moved, il::ReasonText(a.reason),
                  b.status, b.moved, il::ReasonText(b.reason));
    Show(what, i, msg);
    return false;
}
bool SameInt(long long a, long long b, const char* what, int i) {
    if (a == b) return true;
    char msg[96];
    std::snprintf(msg, sizeof msg, "C++ %lld, OkayScript %lld", a, b);
    Show(what, i, msg);
    return false;
}

constexpr int kOps = 15;
const char* const kOpNames[kOps] = {"count",   "total_weight", "weight_fit", "can_add",  "add_partial",
                                    "add",     "remove",       "exchange",   "move",     "split",
                                    "quick_move", "transfer",  "transfer_all", "sort_by_name", "drop_craft"};
int compared[kOps], differ[kOps];

// One random operation on fresh copies of a case; true when both sides agree.
bool RunCase(int op, int i) {
    MakeFacts();
    PInv a = MakeBag(), b = MakeBag();
    // SortByName splits every packed stack by its stack size before it checks the room, on both sides: a stack of two
    // billion with a stack size of 1 would make two billion slots. Its counts stay below 5000 here.
    if (op == 13)
        for (PSlot& sl : a.slots) if (sl.count > 5000) sl.count = 5000;
    OkFacts of(g);
    OkBag oa(a), ob(b);
    const char* name = kOpNames[op];
    const int item = RandItem();
    const int n = RandCount() / (rnd.Below(2) ? 1 : 1000);
    bool ok = true;
    switch (op) {
    case 0: ok = SameInt(il::Count(a, item), okay_inv_count(&oa.st, item), name, i); break;
    case 1: ok = SameBits(il::TotalWeight(a), okay_inv_total_weight(&oa.st, &of.t), name, i); break;
    case 2:
        if (i % 2 == 0) {   // the limit right at the edge: k more items, give or take the 1e-4 allowance
            float each = 0.0f;
            a.ItemWeight(item, each);
            a.enforceWeight = true;
            a.weightLimit = il::TotalWeight(a) + each * float(rnd.Below(6)) +
                            PickF({-2e-4f, -1e-4f, -5e-5f, 0.0f, 5e-5f, 1e-4f, 1.5e-4f, 1e-5f});
            oa.st.enforceWeight = 1;
            oa.st.weightLimit = a.weightLimit;
        }
        ok = SameInt(il::WeightFit(a, item, n), okay_inv_weight_fit(&oa.st, &of.t, item, n), name, i);
        break;
    case 3: ok = SameInt(il::CanAdd(a, item, n), okay_inv_can_add(&oa.st, &of.t, item, n), name, i); break;
    case 4: ok = SameInt(il::AddPartial(a, item, n), okay_inv_add_partial(&oa.st, &of.t, item, n), name, i); break;
    case 5: ok = SameInt(il::Add(a, item, n), okay_inv_add(&oa.st, &of.t, item, n), name, i); break;
    case 6: ok = SameInt(il::Remove(a, item, n), okay_inv_remove(&oa.st, item, n), name, i); break;
    case 7: case 14: {
        struct St { int item, count; };
        std::vector<St> take, give;
        std::vector<OkStack> otake, ogive;
        const int nt = int(rnd.Below(4)), ng = int(rnd.Below(3));
        for (int k = 0; k < nt; ++k) { St s{RandItem(), RandAmount()}; take.push_back(s); otake.push_back({s.item, s.count}); }
        for (int k = 0; k < ng; ++k) { St s{RandItem(), RandAmount() % 200}; give.push_back(s); ogive.push_back({s.item, s.count}); }
        if (op == 7) {
            ok = SameInt(il::Exchange(a, take, give),
                         okay_inv_exchange(&oa.st, &of.t, otake.data(), nt, ogive.data(), ng), name, i);
        } else if (rnd.Below(2)) {
            ok = SameResult(il::Craft(&a, take, give), okay_inv_craft(&oa.st, &of.t, otake.data(), nt, ogive.data(), ng),
                            name, i);
        } else {
            const int at = RandIndex(int(a.slots.size())), count = RandAmount();
            ok = SameResult(il::Drop(&a, at, count), okay_inv_drop(&oa.st, at, count), name, i);
        }
        break;
    }
    case 8: {
        const bool same = rnd.Below(3) == 0;
        const int si = RandIndex(int(a.slots.size()));
        const int di = RandIndex(int((same ? a : b).slots.size()));
        const int amount = RandAmount(), dstSlots = Pick({0, 0, 4, 8, 20, -1, 5000});
        if (same) ok = SameResult(il::Move(&a, si, &a, di, amount, dstSlots), okay_inv_move(&oa.st, si, &oa.st, di, amount, dstSlots, &of.t), name, i);
        else ok = SameResult(il::Move(&a, si, &b, di, amount, dstSlots), okay_inv_move(&oa.st, si, &ob.st, di, amount, dstSlots, &of.t), name, i);
        break;
    }
    case 9: {
        const int at = RandIndex(int(a.slots.size())), amount = RandAmount(), slots = Pick({0, 0, 4, 8, 20, -1});
        ok = SameResult(il::Split(&a, at, amount, slots), okay_inv_split(&oa.st, at, amount, slots, &of.t), name, i);
        break;
    }
    case 10: {
        const int from = RandIndex(int(a.slots.size())), hotbar = Pick({0, 1, 3, 4, 8, -2}), slots = Pick({0, 8, 12, 20, 5000});
        ok = SameResult(il::QuickMove(&a, from, hotbar, slots), okay_inv_quick_move(&oa.st, from, hotbar, slots, &of.t), name, i);
        break;
    }
    case 11: {
        const int at = RandIndex(int(a.slots.size()));
        if (rnd.Below(10) == 0) ok = SameResult(il::Transfer(&a, at, &a), okay_inv_transfer(&oa.st, at, &oa.st, &of.t), name, i);
        else ok = SameResult(il::Transfer(&a, at, &b), okay_inv_transfer(&oa.st, at, &ob.st, &of.t), name, i);
        break;
    }
    case 12: {
        const bool matching = rnd.Below(2) != 0;
        int x, y;
        if (matching) {
            x = il::TransferMatching(&a, &b, [&](int k) { return il::Transfer(&a, k, &b); });
            y = okay_inv_transfer_matching(&oa.st, &ob.st, &of.t);
        } else {
            x = il::TransferAll(&a, &b, [&](int k) { return il::Transfer(&a, k, &b); });
            y = okay_inv_transfer_all(&oa.st, &ob.st, &of.t);
        }
        ok = SameInt(x, y, name, i);
        break;
    }
    case 13:
        ok = SameInt(il::SortByName(&a, [](int x, int y) { return g.rank[x] < g.rank[y]; }),
                     okay_inv_sort_by_name(&oa.st, &of.t), name, i);
        break;
    }
    ok = SameBag(a, oa, name, i) && ok;
    ok = SameBag(b, ob, name, i) && ok;
    return ok;
}

// Wear and Repair on one slot's facts.
int DurabilityCases(int count) {
    int bad = 0;
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    for (int i = 0; i < count; ++i) {
        const bool valid = rnd.Below(8) != 0, empty = rnd.Below(8) == 0;
        const int cnt = Pick({1, 1, 1, 2, 0, -1});
        const float dur = PickF({-1.0f, 0.0f, 0.5f, 10.0f, 99.5f, 100.0f, 250.0f, nan, inf, -0.0f, 1e-30f});
        const float amount = PickF({0.0f, 0.25f, 1.0f, 5.0f, 50.0f, 1000.0f, -1.0f, nan, inf, -0.0f});
        const float cap = PickF({0.0f, 100.0f, 50.0f, 1e9f, -5.0f, nan});
        float d1 = dur, d2 = dur;
        const bool repair = rnd.Below(2) != 0;
        const il::Result r = repair ? il::Repair(valid, empty, cnt, d1, amount, cap) : il::Wear(valid, empty, cnt, d1, amount);
        const OkResult o = repair ? okay_inv_repair(valid, empty, cnt, &d2, amount, cap)
                                  : okay_inv_wear(valid, empty, cnt, &d2, amount);
        bool ok = SameResult(r, o, "durability", i);
        ok = SameFloat(d1, d2, "durability value", i, true) && ok;
        if (!ok) ++bad;
    }
    return bad;
}

}  // namespace

int main() {
    constexpr int kPerOp = 4000;
    for (int op = 0; op < kOps; ++op) {
        for (int i = 0; i < kPerOp; ++i) {
            ++compared[op];
            if (!RunCase(op, i)) ++differ[op];
        }
        ReportCount(kOpNames[op], compared[op], differ[op]);
    }
    ReportCount("wear_repair", 20000, DurabilityCases(20000));
    int limitBad = 0;
    for (int own = -3; own <= 12; ++own)
        for (int box = -3; box <= 12; ++box)
            if (il::StackLimit(own, box) != okay_inv_stack_limit(own, box)) ++limitBad;
    ReportCount("stack_limit", 256, limitBad);

    if (TimingWanted()) {
        // The same 2000 move cases on both sides (a fresh copy of the bags each time on both sides).
        std::vector<PInv> as, bs;
        std::vector<Facts> fs;
        std::vector<int> si, di, am;
        for (int i = 0; i < 2000; ++i) {
            MakeFacts();
            fs.push_back(g);
            as.push_back(MakeBag());
            bs.push_back(MakeBag());
            for (PSlot& sl : bs.back().slots) if (sl.count > 5000) sl.count = 5000;   // (sorted below)
            si.push_back(RandIndex(int(as.back().slots.size())));
            di.push_back(RandIndex(int(bs.back().slots.size())) % 64);
            am.push_back(RandAmount());
        }
        volatile int sink = 0;
        const double cpp = BestSeconds([&] {
            for (size_t i = 0; i < as.size(); ++i) {
                g = fs[i];
                PInv a = as[i], b = bs[i];
                sink = sink + il::Move(&a, si[i], &b, di[i], am[i], 0).moved + il::QuickMove(&a, 0, 4, 0).moved +
                       il::SortByName(&b, [](int x, int y) { return g.rank[x] < g.rank[y]; });
            }
        });
        const double oks = BestSeconds([&] {
            for (size_t i = 0; i < as.size(); ++i) {
                g = fs[i];
                OkFacts of(g);
                OkBag a(as[i], 128), b(bs[i], 128);
                sink = sink + okay_inv_move(&a.st, si[i], &b.st, di[i], am[i], 0, &of.t).moved +
                       okay_inv_quick_move(&a.st, 0, 4, 0, &of.t).moved + okay_inv_sort_by_name(&b.st, &of.t);
            }
        });
        TimingLine("move+quick+sort", cpp, oks, double(as.size()), "case");
    }
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
