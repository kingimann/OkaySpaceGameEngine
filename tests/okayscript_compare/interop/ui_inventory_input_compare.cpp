// The inventory screens' hit tests (engine/src/UI/InventoryInput.cpp: HotbarLayout's RowY, SlotXY, Pick, EquipXY and
// PickEquip; ChestLayout's SlotXY, Pick and HitButton; CraftingLayout's RowY and Pick) against their OkayScript port
// (okayscript/engine/ui/inventory_input.okay through inventory_input_c.okay, compiled with `okayscript build --emit obj`
// and linked here). The engine's .cpp is compiled here unchanged; its layout builders and mouse handlers (which read
// components, Input and InventoryOps) are not called, and the linker drops them (ui_inventory_input_compare.cxxflags:
// one section per function, --gc-sections), so nothing else of the engine is linked. That works with the GNU linker on
// ELF only, so this program is not in the windows-x64 run; the windows-x64 code runs through the stand-ins.
// Random layouts (hotbars of 1 to 12 slots docked top or bottom, backpacks of 0 to 6 rows, partly filled last rows,
// scrolled bags, equipment columns, chest and player grids with and without the player, scrolled windows, title-bar
// buttons, crafting rows) and random points (on slot edges, in gaps, far away): every position must be the same bits
// and every pick the same slot. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/UI/InventoryInput.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>

using namespace okay::InventoryInput;

namespace {
// inventory_input.okay's Hotbar, Chest and Crafting.
struct Hotbar {
    float scale, sz, gap, hx, hy, rowW;
    int32_t hotbar, total, rows;
    bool anchorTop;
    float bagScroll, maxScroll;
    int32_t equipN;
    float ex;
};
struct Chest {
    float chestOx, chestGy, playOx, playGy, cs, cg, ps, pg;
    int32_t cc, pc, chestN, playN;
    bool hasPlayer, scrolling;
    float viewY, viewH;
    ClickRect takeAll, stash, sort;
};
struct Crafting {
    float px, py, pw, ph, rowH;
    int32_t rows;
};
static_assert(sizeof(Hotbar) == 56 && sizeof(Chest) == 108 && sizeof(Crafting) == 24, "inventory_input.okay's layouts");
} // namespace

extern "C" {
OKAY_C float okay_ui_inv_row_y(const Hotbar* l, int32_t row);
OKAY_C void okay_ui_inv_slot_xy(const Hotbar* l, int32_t idx, float* x, float* y);
OKAY_C int32_t okay_ui_inv_pick(const Hotbar* l, float px, float py);
OKAY_C void okay_ui_inv_equip_xy(const Hotbar* l, int32_t i, float* x, float* y);
OKAY_C int32_t okay_ui_inv_pick_equip(const Hotbar* l, float px, float py);
OKAY_C void okay_ui_inv_chest_slot_xy(const Chest* l, int32_t side, int32_t i, float* x, float* y);
OKAY_C bool okay_ui_inv_chest_pick(const Chest* l, float px, float py, int32_t* side, int32_t* idx);
OKAY_C int32_t okay_ui_inv_hit_button(const Chest* l, float px, float py);
OKAY_C float okay_ui_inv_craft_row_y(const Crafting* l, int32_t i);
OKAY_C int32_t okay_ui_inv_craft_pick(const Crafting* l, float x, float y);
}

namespace {

InputRandom rnd(0x1A7E5C0FFEE0B0A7ULL);

long long g_picks = 0, g_hits = 0, g_near = 0, g_equipHits = 0, g_chestHits = 0, g_buttons = 0, g_rowsHit = 0;

int Hotbars(int n) {
    const int before = CountedBad();
    for (int r = 0; r < n; ++r) {
        HotbarLayout L;
        L.scale = RandPixel(rnd, 0.3f, 2.0f);
        L.sz = RandPixel(rnd, 12.0f, 80.0f);
        L.gap = rnd.Below(5) == 0 ? 0.0f : RandPixel(rnd, 0.0f, 10.0f);
        L.hx = RandPixel(rnd, -20.0f, 600.0f);
        L.hy = RandPixel(rnd, -20.0f, 700.0f);
        L.hotbar = RandInt(rnd, 1, 12);
        L.rows = RandInt(rnd, 0, 6);
        L.total = L.hotbar + (L.rows > 0 ? RandInt(rnd, (L.rows - 1) * L.hotbar + 1, L.rows * L.hotbar) : 0);
        L.rowW = float(L.hotbar) * L.sz;
        L.anchorTop = rnd.Below(2) == 0;
        L.bagScroll = rnd.Below(3) == 0 ? RandPixel(rnd, -300.0f, 300.0f) : 0.0f;
        L.maxScroll = 0.0f;
        L.equipN = rnd.Below(3) == 0 ? RandInt(rnd, 0, 6) : 0;
        L.ex = RandPixel(rnd, -100.0f, 600.0f);
        const Hotbar o{L.scale, L.sz, L.gap, L.hx, L.hy, L.rowW, L.hotbar, L.total, L.rows, L.anchorTop, L.bagScroll,
                       L.maxScroll, L.equipN, L.ex};
        for (int row = 0; row < L.rows + 1; ++row) CountedSameFloat(L.RowY(row), okay_ui_inv_row_y(&o, row), "row y", r);
        for (int i = 0; i < L.total; ++i) {
            float ax = 0, ay = 0, bx = 0, by = 0;
            L.SlotXY(i, ax, ay);
            okay_ui_inv_slot_xy(&o, i, &bx, &by);
            CountedSameFloat(ax, bx, "slot x", r);
            CountedSameFloat(ay, by, "slot y", r);
        }
        for (int i = 0; i < L.equipN; ++i) {
            float ax = 0, ay = 0, bx = 0, by = 0;
            L.EquipXY(i, ax, ay);
            okay_ui_inv_equip_xy(&o, i, &bx, &by);
            CountedSameFloat(ax, bx, "equip x", r);
            CountedSameFloat(ay, by, "equip y", r);
        }
        for (int p = 0; p < 30; ++p) {
            ++g_picks;
            float px = 0, py = 0;
            const uint32_t kind = rnd.Below(4);
            if (kind == 0) {   // on a slot's corner or edge
                const int idx = RandInt(rnd, 0, L.total - 1);
                L.SlotXY(idx, px, py);
                const float ox = float(RandInt(rnd, -1, 1)) * L.sz;
                const float oy = float(RandInt(rnd, -1, 1)) * L.sz;
                px += ox;
                py += oy;
            } else if (kind == 1 && L.equipN > 0) {
                L.EquipXY(RandInt(rnd, 0, L.equipN - 1), px, py);
                const float ox = RandPixel(rnd, -2.0f, L.sz + 2.0f);
                const float oy = RandPixel(rnd, -2.0f, L.sz + 2.0f);
                px += ox;
                py += oy;
            } else {
                px = RandPixel(rnd, -100.0f, 1400.0f);
                py = RandPixel(rnd, -300.0f, 1000.0f);
            }
            const int a = L.Pick(px, py);
            CountedSameInt(a, okay_ui_inv_pick(&o, px, py), "pick", r);
            if (a >= 0) {
                float sx = 0, sy = 0;
                L.SlotXY(a, sx, sy);
                if (px >= sx && px < sx + L.sz && py >= sy && py < sy + L.sz) ++g_hits;
                else ++g_near;
            }
            const int e = L.PickEquip(px, py);
            if (e >= 0) ++g_equipHits;
            CountedSameInt(e, okay_ui_inv_pick_equip(&o, px, py), "pick equip", r);
        }
    }
    return CountedBad() - before;
}

ClickRect RButton() {
    ClickRect b;
    b.x = RandPixel(rnd, 0.0f, 600.0f);
    b.y = RandPixel(rnd, 0.0f, 400.0f);
    b.w = rnd.Below(6) == 0 ? 0.0f : 62.0f;
    b.h = 16.0f;
    return b;
}

int Chests(int n) {
    const int before = CountedBad();
    int dummy = 0;
    for (int r = 0; r < n; ++r) {
        ChestLayout L;
        L.cs = RandPixel(rnd, 12.0f, 60.0f);
        L.cg = RandPixel(rnd, 0.0f, 8.0f);
        L.ps = rnd.Below(2) == 0 ? L.cs : RandPixel(rnd, 12.0f, 60.0f);
        L.pg = RandPixel(rnd, 0.0f, 8.0f);
        L.cc = RandInt(rnd, 1, 10);
        L.pc = RandInt(rnd, 1, 10);
        L.chestN = RandInt(rnd, 0, 60);
        L.playN = RandInt(rnd, 0, 40);
        L.chestOx = RandPixel(rnd, 0.0f, 300.0f);
        L.chestGy = RandPixel(rnd, -200.0f, 300.0f);
        L.playOx = RandPixel(rnd, 0.0f, 300.0f);
        L.playGy = L.chestGy + float(RandInt(rnd, 0, 8)) * (L.cs + L.cg) + 24.0f;
        L.player = rnd.Below(4) == 0 ? nullptr : reinterpret_cast<okay::Inventory*>(&dummy);   // only tested for null
        L.scrolling = rnd.Below(3) == 0;
        L.viewY = 40.0f;
        L.viewH = RandPixel(rnd, 80.0f, 600.0f);
        L.takeAll = RButton();
        L.stash = RButton();
        L.sort = RButton();
        const Chest o{L.chestOx, L.chestGy, L.playOx, L.playGy, L.cs, L.cg, L.ps, L.pg, L.cc, L.pc, L.chestN, L.playN,
                      L.player != nullptr, L.scrolling, L.viewY, L.viewH, L.takeAll, L.stash, L.sort};
        for (int side = 0; side < 2; ++side)
            for (int i = 0; i < L.Count(side); ++i) {
                float ax = 0, ay = 0, bx = 0, by = 0;
                L.SlotXY(side, i, ax, ay);
                okay_ui_inv_chest_slot_xy(&o, side, i, &bx, &by);
                CountedSameFloat(ax, bx, "chest slot x", r);
                CountedSameFloat(ay, by, "chest slot y", r);
            }
        for (int p = 0; p < 30; ++p) {
            ++g_picks;
            float px = 0, py = 0;
            const uint32_t kind = rnd.Below(3);
            if (kind == 0 && L.Count(0) + L.Count(1) > 0) {
                const int side = L.Count(1) > 0 && (L.Count(0) == 0 || rnd.Below(2) == 0) ? 1 : 0;
                L.SlotXY(side, RandInt(rnd, 0, L.Count(side) - 1), px, py);
                const float ox = float(RandInt(rnd, -1, 1)) * L.Size(side);
                const float oy = float(RandInt(rnd, -1, 1)) * L.Size(side);
                px += ox;
                py += oy;
            } else if (kind == 1) {
                const ClickRect& b = rnd.Below(3) == 0 ? L.takeAll : rnd.Below(2) == 0 ? L.stash : L.sort;
                const float ox = RandPixel(rnd, -2.0f, 64.0f);
                const float oy = RandPixel(rnd, -2.0f, 18.0f);
                px = b.x + ox;
                py = b.y + oy;
            } else {
                px = RandPixel(rnd, -50.0f, 900.0f);
                py = RandPixel(rnd, -300.0f, 900.0f);
            }
            int as = 7, ai = 7, bs = 7, bi = 7;
            const bool ha = L.Pick(px, py, as, ai);
            const bool hb = okay_ui_inv_chest_pick(&o, px, py, &bs, &bi);
            if (ha) ++g_chestHits;
            CountedSameInt(ha, hb, "chest pick", r);
            CountedSameInt(as, bs, "chest side", r);
            CountedSameInt(ai, bi, "chest index", r);
            const int ba = L.HitButton(px, py);
            if (ba >= 0) ++g_buttons;
            CountedSameInt(ba, okay_ui_inv_hit_button(&o, px, py), "button", r);
        }
    }
    return CountedBad() - before;
}

int Craftings(int n) {
    const int before = CountedBad();
    for (int r = 0; r < n; ++r) {
        CraftingLayout L;
        L.rows = RandInt(rnd, 0, 12);
        L.rowH = RandPixel(rnd, 10.0f, 60.0f);
        L.pw = RandPixel(rnd, 0.0f, 500.0f);
        L.ph = float(L.rows) * L.rowH + 8.0f;
        L.px = RandPixel(rnd, -50.0f, 800.0f);
        L.py = RandPixel(rnd, -50.0f, 500.0f);
        const Crafting o{L.px, L.py, L.pw, L.ph, L.rowH, L.rows};
        for (int i = 0; i < L.rows; ++i) CountedSameFloat(L.RowY(i), okay_ui_inv_craft_row_y(&o, i), "craft row y", r);
        for (int p = 0; p < 30; ++p) {
            ++g_picks;
            const float x = rnd.Below(3) == 0 ? L.px + float(RandInt(rnd, 2, 6)) : RandPixel(rnd, -60.0f, 1300.0f);
            float y = 0.0f;
            if (rnd.Below(2) == 0 && L.rows > 0) {
                const int row = RandInt(rnd, 0, L.rows - 1);
                const int off = RandInt(rnd, -1, 1);
                y = L.RowY(row) + float(off) * L.rowH;
            } else {
                y = RandPixel(rnd, -60.0f, 1300.0f);
            }
            const int a = L.Pick(x, y);
            if (a >= 0) ++g_rowsHit;
            CountedSameInt(a, okay_ui_inv_craft_pick(&o, x, y), "craft pick", r);
        }
    }
    return CountedBad() - before;
}

} // namespace

int main() {
    const int h = Hotbars(20000);
    const int c = Chests(20000);
    const int k = Craftings(20000);
    std::printf("points picked: %lld (inside a hotbar slot: %lld, nearest: %lld, equipment: %lld, chest slots: %lld, "
                "buttons: %lld, recipe rows: %lld)\n",
                g_picks, g_hits, g_near, g_equipHits, g_chestHits, g_buttons, g_rowsHit);
    ReportCount("hotbar layouts", 20000, h);
    ReportCount("chest layouts", 20000, c);
    ReportCount("crafting layouts", 20000, k);
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
